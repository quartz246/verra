#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""worldsim - the SIMULATED physical world of the Verra picking cells (Linux side, Python 3 + numpy).

What is simulated (and is said to be simulated everywhere): the stock totes and the messy items in them,
the 3D camera above each cell's bin dock (a height map with sensor noise), and the physics verdict on a
suction grasp. The control software (vr_cell) is real and never reads item truth: it only gets camera
frames and "held"/"missed" answers. The rules are in world/PROTOCOL.md section "Physics".

Run:   python3 worldsim.py --port 9520 [--seed 1] [--hub 127.0.0.1:9510]
Library use (training data, tests): import worldsim; w = worldsim.World(seed); ...
"""
import argparse, json, math, os, socket, socketserver, struct, sys, threading, time
import numpy as np

# ------------------------------------------------------------------ geometry of a cell (cell frame, metres)
# Cell frame: origin at the arm base on the floor, z up (CONTRACT v1.1). The stock tote sits at the bin dock.
DOCK_Y = float(os.environ.get('VERRA_DOCK_Y', '-0.70'))   # CONTRACT v2.2: docks 0.70 m in front of the (scaled baby-) arm base
TOTE_CX, TOTE_CY = -0.375, DOCK_Y     # tote interior centre = the bin dock (v2.2: (-0.375,-0.70); v2.0 was -0.50)
TOTE_LX, TOTE_LY = 0.600, 0.402       # interior size
ZFLOOR = 0.320                        # tote inner floor height: the tote stays on its 0.30 m robot (CONTRACT v2.0a)
ZWALL = 0.520                         # top of the tote wall
RES = 0.003                           # camera pixel, metres
FW, FH = 200, 134                     # frame size, pixels (FW*RES = 0.600, FH*RES = 0.402)
X0, Y0 = TOTE_CX - FW * RES / 2, TOTE_CY - FH * RES / 2
ZMAX = 0.60                           # for colouring only

# order tote (taught program, cell.c): slot s at (TOTE_X + (s%3)*0.12, TOTE_Y + (s//3)*0.12)
ORDER_X, ORDER_Y, ORDER_Z = 0.375, DOCK_Y, 0.320   # order dock centre and order tote floor (CONTRACT v2.2)
ORDER_TOTE = [0.400, 0.300, 0.200]  # order tote interior (holds the 3 x 2 slot grid at 0.12 m pitch), metres

# suction cup and vacuum
CUP_R = 0.018                         # cup radius (cell.c CUP_R)
VAC_PA = 60e3                         # vacuum under the cup, Pa
G = 9.81
DYN = 1.6                             # dynamic factor on lift / swing accelerations
TIP_REACH = 0.010                     # free cup tip hangs this far below the tool point
TIP_STROKE = 0.015                    # bellows compress at most this far above the tool point
NOISE_SD = 0.0010                     # camera height noise, metres (1 sigma)
QUANT = 0.0005                        # camera quantisation, metres
DROP_STEEP = math.radians(62)         # surfaces steeper than this give no return (NaN) with p=0.6
DROP_RATE = 0.002                     # random dropouts elsewhere

# ------------------------------------------------------------------ object kinds
# A kind is a list of parts in the item frame (origin at the bottom centre of the resting pose, z up).
# part: (type, centre(x,y,z), size, rot) ; box size = full extents; cyl size = (radius_a, radius_b, length) axis local z;
# soft = box with a pillow/wrinkle top. mass per part, kg.
def _rx(a):
    c, s = math.cos(a), math.sin(a); return np.array([[1, 0, 0], [0, c, -s], [0, s, c]])
def _ry(a):
    c, s = math.cos(a), math.sin(a); return np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]])
def _rz(a):
    c, s = math.cos(a), math.sin(a); return np.array([[c, -s, 0], [s, c, 0], [0, 0, 1]])
I3 = np.eye(3)
LIE = _ry(math.pi / 2)                # cylinder axis along item x

def box(sx, sy, sz, m, x=0, y=0, z=None, **kw):
    return dict(t='box', c=np.array([x, y, sz / 2 if z is None else z]), s=np.array([sx, sy, sz]), R=I3, m=m, **kw)
def cyl(a, b, L, m, R=I3, x=0, y=0, z=0.0, **kw):
    return dict(t='cyl', c=np.array([x, y, z]), s=np.array([a, b, L]), R=R, m=m, **kw)
def soft(sx, sy, sz, m, pillow, wrinkle, **kw):
    return dict(t='soft', c=np.array([0, 0, sz / 2]), s=np.array([sx, sy, sz]), R=I3, m=m, pillow=pillow, wrinkle=wrinkle, **kw)

KINDS = {
  # ---- training kinds (8)
  'box_small':       dict(held=False, shape='box',   name='small carton',   n=(7, 11), pose='faces',
                          parts=lambda r: [box(0.100, 0.070, 0.050, 0.25)]),
  'box_large':       dict(held=False, shape='box',   name='large carton',   n=(3, 5),  pose='faces',
                          parts=lambda r: [box(0.200, 0.150, 0.100, 0.90)]),
  'box_lean':        dict(held=False, shape='box',   name='leaning carton', n=(4, 6),  pose='lean',
                          parts=lambda r: [box(0.160, 0.100, 0.120, 0.60)]),
  'bottle_standing': dict(held=False, shape='cyl',   name='jar, upright',   n=(5, 8),  pose='stand',
                          parts=lambda r: [cyl(0.035, 0.035, 0.150, 0.55, z=0.075),
                                           cyl(0.022, 0.022, 0.025, 0.05, z=0.1625)]),
  'bottle_lying':    dict(held=False, shape='cyl',   name='bottle, lying',  n=(4, 7),  pose='flat',
                          parts=lambda r: [cyl(0.035, 0.035, 0.170, 0.55, R=LIE, z=0.035),
                                           cyl(0.014, 0.014, 0.030, 0.03, R=LIE, x=0.100, z=0.035)]),
  'can_standing':    dict(held=False, shape='cyl',   name='can, upright',   n=(6, 10), pose='stand',
                          parts=lambda r: [cyl(0.033, 0.033, 0.120, 0.40, z=0.060)]),
  'pouch_flat':      dict(held=False, shape='pouch', name='flat pouch',     n=(5, 8),  pose='flat', poro=0.92,
                          parts=lambda r: [soft(0.160, 0.120, 0.030, 0.20, pillow=0.008, wrinkle=0.0012)]),
  'blister_card':    dict(held=False, shape='card',  name='blister card',   n=(6, 10), pose='flat',
                          parts=lambda r: [box(0.150, 0.100, 0.012, 0.06)]),
  # ---- held-out kinds (4): never generated for training
  'tin_lying':       dict(held=True,  shape='cyl',   name='paint tin, on its side', n=(3, 5), pose='flat',
                          parts=lambda r: [cyl(0.055, 0.055, 0.160, 1.60, R=LIE, z=0.055)]),
  'polybag':         dict(held=True,  shape='pouch', name='crumpled polybag', n=(4, 7), pose='flat', poro=0.78,
                          parts=lambda r: [soft(0.200, 0.150, 0.050, 0.30, pillow=0.012, wrinkle=0.0022)]),
  'tube_flat':       dict(held=True,  shape='cyl',   name='flat tube',      n=(6, 9),  pose='flat',
                          parts=lambda r: [cyl(0.014, 0.030, 0.170, 0.12, R=LIE, z=0.014)]),
  'mallet':          dict(held=True,  shape='tool',  name='mallet',         n=(3, 5),  pose='flat',
                          parts=lambda r: [box(0.045, 0.110, 0.035, 0.55, x=-0.090),
                                           box(0.180, 0.032, 0.028, 0.12, x=0.022, z=0.014 + 0.0035)]),
}

def _coil(n, rr, tube, m):
    """a coil: n lying tube segments around a ring of radius rr"""
    seg = 2 * rr * math.tan(math.pi / n) + tube
    out = []
    for k in range(n):
        th = 2 * math.pi * k / n
        out.append(cyl(tube, tube, seg, m / n, R=_rz(th + math.pi / 2) @ LIE,
                       x=rr * math.cos(math.pi / n) * math.cos(th), y=rr * math.cos(math.pi / n) * math.sin(th), z=tube))
    return out

# ---- car_factory goods (8): line-side kitting. NONE is ever used for training (set 'car').
CAR_KINDS = {
  'bracket':        dict(held=True, set='car', shape='bracket', name='steel bracket', n=(5, 8), pose='flat',
                         parts=lambda r: [box(0.120, 0.060, 0.010, 0.20),
                                          box(0.008, 0.060, 0.045, 0.08, x=0.056, z=0.0325)]),
  'bolt_box':       dict(held=True, set='car', shape='box', name='bolt box', n=(5, 8), pose='faces',
                         parts=lambda r: [box(0.110, 0.070, 0.060, 0.90)]),
  'sensor_module':  dict(held=True, set='car', shape='box', name='sensor module', n=(7, 11), pose='flat',
                         parts=lambda r: [box(0.070, 0.050, 0.035, 0.10),
                                          cyl(0.009, 0.009, 0.030, 0.02, R=LIE, x=0.050, z=0.0175)]),
  'hose_coil':      dict(held=True, set='car', shape='coil', name='hose coil', n=(3, 4), pose='flat',
                         parts=lambda r: _coil(8, 0.065, 0.013, 0.50)),
  'brake_pad':      dict(held=True, set='car', shape='box', name='brake pad', n=(6, 10), pose='flat',
                         parts=lambda r: [box(0.130, 0.055, 0.006, 0.15),
                                          box(0.120, 0.050, 0.012, 0.20, z=0.012)]),
  'small_casting':  dict(held=True, set='car', shape='casting', name='small casting', n=(4, 6), pose='flat',
                         parts=lambda r: [box(0.090, 0.090, 0.050, 0.80),
                                          cyl(0.026, 0.026, 0.030, 0.15, z=0.065)]),
  'wiring_harness': dict(held=True, set='car', shape='pouch', name='wiring harness (bagged)', n=(4, 6), pose='flat', poro=0.85,
                         parts=lambda r: [soft(0.260, 0.070, 0.030, 0.25, pillow=0.012, wrinkle=0.0028)]),
  'shaft':          dict(held=True, set='car', shape='cyl', name='gear shaft', n=(4, 6), pose='flat',
                         parts=lambda r: [cyl(0.022, 0.022, 0.250, 0.95, R=LIE, z=0.022)]),
}
for _k, _v in KINDS.items(): _v.setdefault('set', 'heldout' if _v['held'] else 'train')
KINDS.update(CAR_KINDS)

# ---- NEW kinds for the adaptation series (Dec 13, phase 2): pickable by suction or fingers, but the built-in picker's
# assumptions fail on them (reasons in PROTOCOL.md). Never used for training. Appended last: no existing kind changes.
def _parts_bag(r):
    side = r.choice([-1, 1]); bu = side * r.uniform(0.35, 0.6); bv = r.uniform(-0.3, 0.3)
    body = soft(0.180, 0.130, 0.050, 0.25, pillow=0.010, wrinkle=0.0015)
    body['bulge'] = (bu, bv, 0.014, 0.35)
    load = box(0.060, 0.050, 0.018, 0.65, x=bu * 0.090, y=bv * 0.065, z=0.010)   # the loose parts, inside, under the bulge
    return [body, load]
def _ring(r):
    out = []
    for k in range(10):
        th = 2 * math.pi * k / 10; rr = 0.050
        b = box(0.034, 0.020, 0.025, 0.06, x=rr * math.cos(th), y=rr * math.sin(th))
        b['R'] = _rz(th + math.pi / 2); out.append(b)
    return out
def _tray(r):
    t = 0.006; L, W, H = 0.240, 0.160, 0.050
    return [box(L, W, 0.004, 0.20),
            box(L, t, H, 0.08, y=(W - t) / 2), box(L, t, H, 0.08, y=-(W - t) / 2),
            box(t, W - 2 * t, H, 0.07, x=(L - t) / 2), box(t, W - 2 * t, H, 0.07, x=-(L - t) / 2)]
NEW_KINDS = {
  'tray':        dict(held=True, set='new', shape='tray', name='shallow parts tray', n=(2, 4), pose='flat', parts=_tray),
  'flat_plate':  dict(held=True, set='new', shape='plate', name='steel blank (flat plate)', n=(2, 4), pose='flat',
                      parts=lambda r: [box(0.150, 0.090, 0.004, 0.42)]),
  'heavy_sack':  dict(held=True, set='new', shape='pouch', name='sack of grit', n=(3, 5), pose='flat', poro=0.92,
                      parts=lambda r: [soft(0.220, 0.150, 0.070, 1.60, pillow=0.022, wrinkle=0.0015)]),
  'parts_bag':   dict(held=True, set='new', shape='pouch', name='bag of loose parts', n=(4, 6), pose='flat', poro=0.92,
                      parts=_parts_bag),
  'spanner':     dict(held=True, set='new', shape='tool', name='open-end spanner', n=(4, 7), pose='flat',
                      parts=lambda r: [box(0.040, 0.030, 0.025, 0.85, x=-0.105), box(0.220, 0.025, 0.011, 0.15, x=0.025, z=0.0055)]),
  'ring_flange': dict(held=True, set='new', shape='ring', name='ring flange', n=(3, 5), pose='flat', parts=_ring),
  'lean_panel':  dict(held=True, set='new', shape='plate', name='sheet panel', n=(3, 4), pose='lean', lean_p=0.95,
                      parts=lambda r: [box(0.240, 0.170, 0.009, 1.00)]),
}
KINDS.update(NEW_KINDS)
KIND_NAMES = list(KINDS)
TRAIN_KINDS = [k for k in KIND_NAMES if KINDS[k]['set'] == 'train']
HELD_KINDS = [k for k in KIND_NAMES if KINDS[k]['set'] == 'heldout']
CAR_KIND_NAMES = list(CAR_KINDS)
NEW_KIND_NAMES = list(NEW_KINDS)
ECOM_KINDS = TRAIN_KINDS + HELD_KINDS
NSKU = 24                                      # VR_SKUS

# scenarios (CONTRACT v1.3): world/scenarios/<name>.json gives SKU -> kind; built-in fallback below
SCEN_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'scenarios')
def load_scenario(name):
    p = os.path.join(SCEN_DIR, name + '.json')
    if os.path.exists(p):
        with open(p) as f: sc = json.load(f)
    else:
        sc = dict(name='ecommerce', skus=[ECOM_KINDS[s % 12] for s in range(NSKU)])
    assert len(sc['skus']) == NSKU and all(k in KINDS for k in sc['skus']), 'bad scenario ' + name
    return sc
SCEN = load_scenario('ecommerce')
def sku_kind(sku): return SCEN['skus'][sku % NSKU]
def tote_sku(tote): return (tote - 1000) % NSKU
MISS_WORDS = {'floor': 'nothing under the cup', 'no_contact': 'the cup did not reach the item', 'crash': 'pushed into a taller item',
              'edge': 'cup across an edge, no seal', 'tilt': 'surface too steep for the cup', 'curvature': 'curved surface, no seal',
              'porous': 'porous film leaked', 'peel': 'too far from the centre of mass, peeled off', 'heavy': 'too heavy for the cup',
              'random': 'dropped (random loss)', 'too_wide': 'item wider than the fingers open', 'floor_crash': 'fingers hit the tote floor',
              'finger_collision': 'no room for a finger beside the item', 'closed_on_nothing': 'fingers closed on nothing',
              'two_items': 'fingers caught two items', 'palm_crash': 'gripper palm hit the item', 'slip': 'item slipped out of the fingers',
              'twist': 'item twisted out (gripped far from its centre of mass)', 'not_steel': 'the magnet only holds steel goods'}   # default tote -> SKU rule (PROTOCOL.md); brain may override


class Item:
    __slots__ = ('id', 'kind', 'parts', 'mass', 'com_local', 'poro', 'x', 'y', 'yaw', 'lean', 'R', 'c',
                 'fx', 'fy', 'h', 'phase')
    def __init__(s, iid, kind, rng):
        s.id, s.kind = iid, kind
        K = KINDS[kind]
        parts = K['parts'](rng)
        if K['pose'] == 'faces':                      # a carton may lie on any face
            p = parts[0]; dims = list(p['s']); f = rng.choice(3, p=[0.6, 0.25, 0.15])
            if f == 1: dims = [dims[0], dims[2], dims[1]]
            elif f == 2: dims = [dims[2], dims[1], dims[0]]
            parts = [box(dims[0], dims[1], dims[2], p['m'])]
        s.parts = parts
        s.mass = sum(p['m'] for p in parts)
        s.com_local = sum(p['m'] * p['c'] for p in parts) / s.mass
        s.poro = K.get('poro', 1.0)
        # resting footprint half extents and height (from part corners)
        pts = []
        for p in parts:
            e = p['s'] / 2 if p['t'] != 'cyl' else np.array([p['s'][0], p['s'][1], p['s'][2] / 2])
            for sx in (-1, 1):
                for sy in (-1, 1):
                    for sz in (-1, 1):
                        pts.append(p['c'] + p['R'] @ (e * np.array([sx, sy, sz])))
        pts = np.array(pts)
        s.fx = max(abs(pts[:, 0].min()), abs(pts[:, 0].max()))
        s.fy = max(abs(pts[:, 1].min()), abs(pts[:, 1].max()))
        s.h = pts[:, 2].max()
        s.phase = rng.uniform(0, 2 * math.pi, size=6)   # wrinkle phases
        s.lean = None
        s.R, s.c = I3, np.zeros(3)


# ------------------------------------------------------------------ ray casting (vertical rays from above)
ZTOP = 2.0
def _cast_part(p, Rw, cw, X, Y, item):
    """Vertical rays at (X,Y). Returns height (or -inf), face id."""
    Rt = Rw.T
    o = np.stack([X - cw[0], Y - cw[1], np.full_like(X, ZTOP - cw[2])], axis=0)
    o = Rt @ o                                   # 3 x N, local
    d = Rt @ np.array([0.0, 0.0, -1.0])          # local direction
    if p['t'] in ('box', 'soft'):
        e = (p['s'] / 2)[:, None]
        dd = np.where(np.abs(d) < 1e-12, 1e-12, d)[:, None]
        t1 = (-e - o) / dd; t2 = (e - o) / dd
        tlo = np.minimum(t1, t2); thi = np.maximum(t1, t2)
        tmin = tlo.max(axis=0); tmax = thi.min(axis=0)
        hit = (tmin <= tmax) & (tmax > 0)
        ax = tlo.argmax(axis=0)
        sign = np.where(np.take_along_axis(t1, ax[None], 0)[0] > np.take_along_axis(t2, ax[None], 0)[0], 1, 0)
        face = ax * 2 + sign                     # face id
        h = np.where(hit, ZTOP - tmin, -np.inf)
        if p['t'] == 'soft':
            q = o + d[:, None] * tmin[None]      # hit point, local
            u = q[0] / (p['s'][0] / 2); v = q[1] / (p['s'][1] / 2)
            ph = item.phase
            prof = -p['pillow'] * np.clip(u ** 4 + v ** 4, 0, 1) + p['wrinkle'] * (
                np.sin(23 * u + ph[0]) * np.sin(17 * v + ph[1]) + 0.7 * np.sin(41 * u + 31 * v + ph[2])
                + 0.5 * np.sin(57 * v - 13 * u + ph[3]))
            if 'bulge' in p:                     # (u, v, height, width) in part units: the bag's load has shifted there
                bu, bv, bh, bw = p['bulge']
                prof = prof + bh * np.exp(-((u - bu) ** 2 + (v - bv) ** 2) / (bw * bw))
            top = (face == 5)                    # +z face
            h = np.where(hit & top, h + prof, h)
            face = np.where(top, 5, face)
        return h, face
    # elliptic cylinder, axis local z
    a, b, L = p['s']; hz = L / 2
    ox, oy, oz = o[0] / a, o[1] / b, o[2]
    dx, dy, dz = d[0] / a, d[1] / b, d[2]
    A = dx * dx + dy * dy
    best = np.full(X.shape, np.inf); face = np.zeros(X.shape, dtype=np.int64)
    if A > 1e-14:
        B = 2 * (ox * dx + oy * dy); C = ox * ox + oy * oy - 1
        disc = B * B - 4 * A * C
        ok = disc >= 0
        sq = np.sqrt(np.where(ok, disc, 0))
        t = (-B - sq) / (2 * A)
        zz = oz + t * dz
        ok &= (np.abs(zz) <= hz) & (t > 0)
        best = np.where(ok, t, best)
    if abs(dz) > 1e-12:
        for sgn, fid in ((1, 2), (-1, 1)):
            t = (sgn * hz - oz) / dz
            xx, yy = ox + t * dx, oy + t * dy
            ok = (xx * xx + yy * yy <= 1) & (t > 0) & (t < best)
            best = np.where(ok, t, best); face = np.where(ok, fid, face)
    h = np.where(np.isfinite(best), ZTOP - best, -np.inf)
    return h, face


def cast(items, X, Y, skip=None):
    """Top surface over points X,Y: height, item index (-1 floor), part index, face id."""
    h = np.full(X.shape, ZFLOOR); idx = np.full(X.shape, -1); pid = np.zeros(X.shape, dtype=np.int64)
    fid = np.zeros(X.shape, dtype=np.int64)
    for k, it in enumerate(items):
        if skip is not None and k == skip: continue
        for j, p in enumerate(it.parts):
            Rw = it.R @ p['R']; cw = it.c + it.R @ p['c']
            if X.size > 400:                       # whole-frame casts: only the rays near this part (Dec 13, speed)
                sz = p['s']
                rr = (float(np.linalg.norm(sz / 2)) + 0.03) if p['t'] in ('box', 'soft') else float(math.hypot(max(sz[0], sz[1]), sz[2] / 2)) + 0.01
                sel = np.flatnonzero((np.abs(X - cw[0]) <= rr) & (np.abs(Y - cw[1]) <= rr))
                if sel.size == 0: continue
                hs, fs = _cast_part(p, Rw, cw, X[sel], Y[sel], it)
                hh = np.full(X.shape, -np.inf); ff = np.zeros(X.shape, dtype=np.int64); hh[sel] = hs; ff[sel] = fs
            else:
                hh, ff = _cast_part(p, Rw, cw, X, Y, it)
            up = hh > h
            h = np.where(up, hh, h); idx = np.where(up, k, idx); pid = np.where(up, j, pid); fid = np.where(up, ff, fid)
    return h, idx, pid, fid


# ------------------------------------------------------------------ packing a tote
def _support(items, X, Y):
    return cast(items, X, Y)[0]

def settle(it, below):
    """Rest item `it` (with x, y, yaw set) on the items `below` and the tote floor."""
    if it.lean is not None:
        return _settle_lean(it, below)
    gu, gv = np.meshgrid(np.linspace(-1, 1, 5), np.linspace(-1, 1, 5))
    lu, lv = gu.ravel() * it.fx, gv.ravel() * it.fy
    cz, sz = math.cos(it.yaw), math.sin(it.yaw)
    X = it.x + cz * lu - sz * lv; Y = it.y + sz * lu + cz * lv
    s = _support(below, X, Y)
    A = np.stack([np.ones_like(lu), lu, lv], 1)
    wt = np.ones_like(s)
    for _ in range(5):                            # rest on the upper envelope: refit on the contact set
        coef, *_ = np.linalg.lstsq(A * wt[:, None], s * wt, rcond=None)
        r = s - A @ coef; coef[0] += r.max(); r = s - A @ coef
        wt = (r > -0.006).astype(float) + 0.02
    gx, gy = coef[1], coef[2]
    lim = math.tan(math.radians(30))
    n = math.hypot(gx, gy)
    if n > lim: gx, gy = gx * lim / n, gy * lim / n
    z0 = (s - (gx * lu + gy * lv)).max()          # lift so no footprint point is under the support
    Ry = _rz(it.yaw)
    # the plane was fitted in yaw-rotated coordinates: express its gradient in world axes
    gwx = gx * cz - gy * sz; gwy = gx * sz + gy * cz
    nrm = np.array([-gwx, -gwy, 1.0]); nrm /= np.linalg.norm(nrm)
    ax = np.cross([0, 0, 1.0], nrm); sa = np.linalg.norm(ax)
    if sa > 1e-9:
        ax /= sa; ang = math.asin(min(1.0, sa))
        K = np.array([[0, -ax[2], ax[1]], [ax[2], 0, -ax[0]], [-ax[1], ax[0], 0]])
        Rt = np.eye(3) + math.sin(ang) * K + (1 - math.cos(ang)) * K @ K
    else:
        Rt = I3
    it.R = Rt @ Ry
    it.c = np.array([it.x, it.y, z0])

def _settle_lean(it, below):
    wall, ang = it.lean                           # wall 0:+x 1:-x 2:+y 3:-y ; lean angle
    yaw = {0: 0.0, 1: math.pi, 2: math.pi / 2, 3: -math.pi / 2}[wall]
    R = _rz(yaw) @ _ry(ang)                       # top tilts toward the wall
    p = it.parts[0]; e = p['s'] / 2
    corners = np.array([[sx * e[0], sy * e[1], sz * e[2]] for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)])
    corners = corners + p['c']
    wc = (R @ corners.T).T
    # place: wall-side extreme touches the wall, along-wall position = it.x or it.y
    if wall == 0: off_n = (TOTE_CX + TOTE_LX / 2 - 0.002) - wc[:, 0].max()
    elif wall == 1: off_n = (TOTE_CX - TOTE_LX / 2 + 0.002) - wc[:, 0].min()
    elif wall == 2: off_n = (TOTE_CY + TOTE_LY / 2 - 0.002) - wc[:, 1].max()
    else: off_n = (TOTE_CY - TOTE_LY / 2 + 0.002) - wc[:, 1].min()
    cx, cy = (off_n, it.y) if wall in (0, 1) else (it.x, off_n)
    low = wc[:, 2].argsort()[:4]
    X = cx + wc[low, 0]; Y = cy + wc[low, 1]
    s = _support(below, X, Y)
    z0 = (s - wc[low, 2]).max()
    it.R = R; it.c = np.array([cx, cy, z0])


class Tote:
    def __init__(self, tote, kind, rng, n=None):
        self.tote, self.kind = tote, kind
        K = KINDS[kind]
        if n is None: n = int(rng.integers(K['n'][0], K['n'][1] + 1))
        self.items = []
        self.next_id = tote * 100
        for _ in range(n):
            it = Item(self.next_id, kind, rng); self.next_id += 1
            self._place_new(it, rng)
        self.resettle()

    def _place_new(self, it, rng):
        K = KINDS[it.kind]
        it.yaw = float(rng.uniform(-math.pi, math.pi))
        if K['pose'] == 'lean' and rng.random() < K.get('lean_p', 0.7):
            it.lean = (int(rng.integers(0, 4)), float(rng.uniform(math.radians(22), math.radians(55))))
        # keep the rotated footprint inside the tote
        cz, sz = abs(math.cos(it.yaw)), abs(math.sin(it.yaw))
        hx = cz * it.fx + sz * it.fy; hy = sz * it.fx + cz * it.fy
        if it.lean is not None:
            hx = hy = max(it.fx, it.fy)
        mx = max(0.0, TOTE_LX / 2 - hx - 0.004); my = max(0.0, TOTE_LY / 2 - hy - 0.004)
        # dropped in: of 5 random spots the item ends where it lies lowest (gravity), so piles stay messy but real
        best = None
        for _ in range(5):
            it.x = TOTE_CX + float(rng.uniform(-mx, mx))
            it.y = TOTE_CY + float(rng.uniform(-my, my))
            settle(it, self.items)
            top = max((it.c + it.R @ np.array([sx * it.fx, sy * it.fy, it.h]))[2] for sx in (-1, 1) for sy in (-1, 1))
            if best is None or top < best[0]: best = (top, it.x, it.y)
        it.x, it.y = best[1], best[2]
        self.items.append(it)

    def resettle(self):
        placed = []
        for it in self.items:
            settle(it, placed)
            placed.append(it)

    def remove(self, k):
        it = self.items.pop(k); self.resettle(); return it

    def nudge(self, k, rng, amt=0.004):
        it = self.items[k]
        it.x += float(rng.normal(0, amt)); it.y += float(rng.normal(0, amt))
        it.x = min(max(it.x, TOTE_CX - TOTE_LX / 2 + 0.01), TOTE_CX + TOTE_LX / 2 - 0.01)
        it.y = min(max(it.y, TOTE_CY - TOTE_LY / 2 + 0.01), TOTE_CY + TOTE_LY / 2 - 0.01)
        self.resettle()


# ------------------------------------------------------------------ camera
_PX = X0 + (np.arange(FW) + 0.5) * RES
_PY = Y0 + (np.arange(FH) + 0.5) * RES
GX, GY = np.meshgrid(_PX, _PY)          # row j = y increasing (CONTRACT v1.2)

_FT_CACHE = {}
def _tote_sig(tote):
    return tuple((it.id, round(float(it.c[0]), 6), round(float(it.c[1]), 6), round(float(it.c[2]), 6),
                  round(float(it.R[0, 0]), 6), round(float(it.R[0, 1]), 6), round(float(it.R[1, 2]), 6), round(float(it.R[2, 2]), 6))
                 for it in tote.items)
def frame_truth(tote):
    """true height map of a tote; cached until any item moves (Dec 13: the frame ray-cast was the world's main cost)"""
    sig = _tote_sig(tote); c = _FT_CACHE.get(id(tote))
    if c is not None and c[0] == sig: return c[1], c[2]
    h, idx, pid, fid = cast(tote.items, GX.ravel(), GY.ravel())
    h, idx = h.reshape(FH, FW), idx.reshape(FH, FW)
    if len(_FT_CACHE) > 4096: _FT_CACHE.clear()
    _FT_CACHE[id(tote)] = (sig, h, idx)
    return h, idx

def frame(tote, rng):
    """The 3D camera's frame: float32 heights (z up, metres), NaN = no return."""
    h, _ = frame_truth(tote)
    gy, gx = np.gradient(h, RES)
    steep = np.arctan(np.hypot(gx, gy)) > DROP_STEEP
    out = h + rng.normal(0, NOISE_SD, h.shape)
    out = np.round(out / QUANT) * QUANT
    drop = (steep & (rng.random(h.shape) < 0.6)) | (rng.random(h.shape) < DROP_RATE)
    out[drop] = np.nan
    return out.astype('<f4')


# ---- angled 3D cameras (Dec 13, owner: "3d isometric 2 cameras"): point cameras on the rig, per-camera visibility by
# marching the ray from each surface point toward the camera over the true height field (tote walls included: outside
# the interior counts as wall-top height), so walls and tall items cast shadows. A surface seen at a grazing angle
# (normal vs view ray past DROP_STEEP) returns with p=0.4, like today's steep-surface rule. The fused frame keeps every
# cell at least one camera returned (NaN where neither did); mask bit 1 = camera A returned, bit 2 = camera B.
# Modes: 'overhead' = today's frame (orthographic, no shadows); 'overhead_pt' = one point camera straight above at
# the same height as today's rig camera (shadows from walls); 'one' = camera A alone; 'two' = A and B fused.
CAMS = os.environ.get('VERRA_CAMS', 'overhead')
CAM_H = 0.80                                   # camera height above the tote floor
CAM_POSES = {
  'A': (TOTE_CX - 0.45, TOTE_CY, ZFLOOR + CAM_H),     # left of the tote (along its long side), tilted toward its centre
  'B': (TOTE_CX + 0.45, TOTE_CY, ZFLOOR + CAM_H),     # right of the tote
  'O': (TOTE_CX, TOTE_CY, ZFLOOR + 0.85),             # straight above (overhead_pt)
}
CAM_SETS = {'overhead_pt': ['O'], 'one': ['A'], 'two': ['A', 'B']}

def cam_pose_meta(name):
    x, y, z = CAM_POSES[name]
    dx, dy, dz = TOTE_CX - x, TOTE_CY - y, ZFLOOR - z
    tilt = math.degrees(math.atan2(math.hypot(dx, dy), -dz))      # 0 = looking straight down
    return dict(cam=name, x=round(x, 3), y=round(y, 3), z=round(z, 3), look_at=[TOTE_CX, TOTE_CY, ZFLOOR],
                tilt_deg=round(tilt, 1), yaw_deg=round(math.degrees(math.atan2(dy, dx)), 1) if tilt > 0.5 else 0.0)

def _visible(h, cam):
    """bool (FH,FW): the straight segment from each cell's surface point to the camera clears the height field."""
    cx, cy, cz = cam
    hmax = max(float(np.nanmax(h)), ZWALL) + 0.002
    P = np.stack([GX, GY, h], -1)
    D = np.array([cx, cy, cz]) - P
    tmax = np.clip((hmax - h) / np.maximum(D[..., 2], 1e-6), 0, 1)        # beyond this the ray is above everything
    vis = np.ones(h.shape, bool)
    L = np.hypot(D[..., 0], D[..., 1]) * tmax
    nstep = int(min(200, max(2, math.ceil(float(L.max()) / (RES * 0.7)))))
    for k in range(1, nstep + 1):
        t = tmax * (k / nstep)
        x = GX + D[..., 0] * t; y = GY + D[..., 1] * t; z = h + D[..., 2] * t
        i = np.floor((x - X0) / RES).astype(np.int64); j = np.floor((y - Y0) / RES).astype(np.int64)
        inside = (i >= 0) & (i < FW) & (j >= 0) & (j < FH)
        hz = np.where(inside, h[np.clip(j, 0, FH - 1), np.clip(i, 0, FW - 1)], ZWALL)
        near = (np.abs(x - GX) < RES * 0.75) & (np.abs(y - GY) < RES * 0.75)  # own cell: never self-shadow
        vis &= ~((hz > z + 0.0015) & ~near)
    return vis

def frame_cams(tote, rng, mode=None):
    """Frame from the camera set `mode` (see CAMS): (float32 heights with NaN, uint8 mask or None for 'overhead')."""
    mode = mode or CAMS
    if mode == 'overhead':
        return frame(tote, rng), None
    h, _ = frame_truth(tote)
    gy, gx = np.gradient(h, RES)
    n = np.stack([-gx, -gy, np.ones_like(h)], -1); n /= np.linalg.norm(n, axis=-1, keepdims=True)
    mask = np.zeros(h.shape, np.uint8)
    for bit, name in enumerate(CAM_SETS[mode]):
        c = np.array(CAM_POSES[name])
        v = c - np.stack([GX, GY, h], -1); v /= np.linalg.norm(v, axis=-1, keepdims=True)
        graze = np.arccos(np.clip((n * v).sum(-1), -1, 1)) > DROP_STEEP
        ret = _visible(h, CAM_POSES[name]) & ~(graze & (rng.random(h.shape) < 0.6)) & ~(rng.random(h.shape) < DROP_RATE)
        mask |= (ret.astype(np.uint8) << bit)
    out = h + rng.normal(0, NOISE_SD, h.shape)
    out = np.round(out / QUANT) * QUANT
    out[mask == 0] = np.nan
    return out.astype('<f4'), mask

def mask_rle(mask):
    """row-major run-length form [[value, count], ...] of the per-cell camera mask"""
    f = mask.ravel(); cut = np.flatnonzero(np.diff(f)) + 1
    starts = np.concatenate([[0], cut]); ends = np.concatenate([cut, [f.size]])
    return [[int(f[a]), int(b - a)] for a, b in zip(starts, ends)]

# ------------------------------------------------------------------ physics verdict on a suction grasp
_ring = [(0.0, 1)] + [(CUP_R * f, n) for f, n in ((1 / 3, 8), (2 / 3, 16), (1.0, 24))]
DISC = np.array([(r * math.cos(2 * math.pi * k / n), r * math.sin(2 * math.pi * k / n)) for r, n in _ring for k in range(n)])

def grasp_eval(tote, x, y, z):
    """Deterministic part of the verdict. Returns dict(p, reason, k (item index or -1), ...)."""
    X = x + DISC[:, 0]; Y = y + DISC[:, 1]
    h, idx, pid, fid = cast(tote.items, X, Y)
    top = h.max()
    k = int(idx[h.argmax()])
    r = dict(p=0.0, k=k, contact=float(top))
    if k < 0: r['reason'] = 'floor'; return r
    if top < z - TIP_REACH: r['reason'] = 'no_contact'; return r
    if top > z + TIP_STROKE: r['reason'] = 'crash'; return r
    same = (idx == k) & (pid == pid[h.argmax()]) & (fid == fid[h.argmax()])
    if not same.all(): r['reason'] = 'edge'; r['frac'] = float(same.mean()); return r
    A = np.stack([np.ones_like(X), DISC[:, 0], DISC[:, 1]], 1)
    coef, *_ = np.linalg.lstsq(A, h, rcond=None)
    resid = float(np.abs(h - A @ coef).max())
    tilt = math.degrees(math.atan(math.hypot(coef[1], coef[2])))
    f_tilt = 1.0 if tilt <= 15 else max(0.0, 1 - (tilt - 15) / 15)
    f_res = 1.0 if resid <= 0.0025 else max(0.0, 1 - (resid - 0.0025) / 0.003)
    it = tote.items[k]
    p_seal = f_tilt * f_res * it.poro
    F = VAC_PA * math.pi * CUP_R ** 2 * (1 - 0.5 * min(1.0, resid / 0.0055)) * (0.75 + 0.25 * it.poro)
    com = it.c + it.R @ it.com_local
    d = math.hypot(com[0] - x, com[1] - y)
    W = DYN * it.mass * G
    m_ax = F * math.cos(math.radians(tilt)) / W
    m_mo = F * CUP_R * 0.6 / (W * max(d, 1e-4))
    m = min(m_ax, m_mo)
    p_hold = min(1.0, max(0.0, (m - 0.9) / 0.4))
    r.update(p=p_seal * p_hold * 0.985, tilt=tilt, resid=resid, d_com=d, m_ax=m_ax, m_mo=m_mo,
             p_seal=p_seal, p_hold=p_hold)
    # the reason a miss would be reported under
    worst = min((f_tilt, 'tilt'), (f_res, 'curvature'), (it.poro, 'porous'), (p_hold, 'peel' if m_mo < m_ax else 'heavy'))
    r['reason'] = worst[1] if worst[0] < 0.999 else 'random'
    return r


# ------------------------------------------------------------------ physics verdict on a two-finger grasp
F_MAX_OPEN = 0.110        # widest opening, metres
F_T, F_B = 0.012, 0.020   # finger thickness (along the closing direction) and breadth, metres
F_LEN = 0.080             # finger length below the palm
F_FORCE = 40.0            # grip force, N
F_MU = 0.5                # pad friction
F_PAD_M = 0.6             # largest twisting moment the pads resist about the closing axis, N m
F_CONE = math.radians(25) # contact normal within this of the closing direction: stable; 0 at 45 deg
FINGER_3D = os.environ.get('VERRA_FINGER_3D', '1') != '0'   # default ON since Dec 13 23:55 PST: pads must touch steep faces (VERRA_FINGER_3D=0 turns it off)

def _mask_normal(tote, k, x, y):
    """in-plane outward normal of item k's outline near (x,y): gradient of its top-view mask, 2 mm samples"""
    o = np.linspace(-0.006, 0.006, 7)
    GXo, GYo = np.meshgrid(o, o)
    _, idx, _, _ = cast(tote.items, (x + GXo).ravel(), (y + GYo).ravel())
    m = (idx == k).reshape(GXo.shape).astype(float)
    gx = (m[:, 4:].sum() - m[:, :3].sum()); gy = (m[4:, :].sum() - m[:3, :].sum())
    n = math.hypot(gx, gy)
    return (-gx / n, -gy / n) if n > 0 else None

def finger_eval(tote, x, y, z, yaw, open_w):
    """fingers centred at (x,y), closing along yaw, tips at height z, opened to open_w. Returns dict(p, reason, k)."""
    ux, uy = math.cos(yaw), math.sin(yaw); vx, vy = -uy, ux
    r = dict(p=0.0, k=-1)
    if open_w > F_MAX_OPEN + 1e-6: r['reason'] = 'too_wide'; return r
    if z < ZFLOOR + 0.002: r['reason'] = 'floor_crash'; return r
    # 1. the fingers must get down to z beside the item: their footprints (t x b) at +-(open/2 + t/2)
    for sgn in (1, -1):
        c = open_w / 2 + F_T / 2
        a = np.linspace(-F_T / 2, F_T / 2, 3); b = np.linspace(-F_B / 2, F_B / 2, 5)
        A, B = np.meshgrid(a, b)
        X = x + sgn * (c + A.ravel()) * ux + B.ravel() * vx; Y = y + sgn * (c + A.ravel()) * uy + B.ravel() * vy
        h = cast(tote.items, X, Y)[0]
        if h.max() > z + 0.003: r['reason'] = 'finger_collision'; return r
    # 2. close: along the centre line, from each side inward, the first material above the finger band
    s = np.linspace(0, open_w / 2, int(open_w / 2 / 0.0015) + 2)
    hit = []
    for sgn in (1, -1):
        X = x + sgn * s[::-1] * ux; Y = y + sgn * s[::-1] * uy
        h, idx, pid, _ = cast(tote.items, X, Y)
        solid = h > z + 0.004
        if not solid.any(): r['reason'] = 'closed_on_nothing'; return r
        j = int(np.argmax(solid))
        # steepness of the surface the finger meets (from the height profile just before contact): a vertical side is a
        # step (90 deg), a leaning board's face is a ramp at its lean angle
        j0 = max(0, j - 4); ds = abs(float(s[::-1][j0]) - float(s[::-1][j])) or 1e-4
        steep = math.degrees(math.atan2(max(0.0, float(h[j]) - float(h[j0])), ds))
        hit.append((int(idx[j]), float(s[::-1][j]), float(X[j]), float(Y[j]), float(h[j]), steep))
    (k1, s1, x1, y1, h1, st1), (k2, s2, x2, y2, h2, st2) = hit
    if k1 != k2 or k1 < 0: r['reason'] = 'two_items'; return r
    k = k1; r['k'] = k; it = tote.items[k]
    # the palm must not hit the item: item top under the palm
    if max(h1, h2, cast(tote.items, np.array([x]), np.array([y]))[0][0]) > z + F_LEN: r['reason'] = 'palm_crash'; return r
    # 3. contact normals vs the closing direction (friction cone)
    q = 1.0
    for (cx, cy, sgn) in ((x1, y1, 1), (x2, y2, -1)):
        n = _mask_normal(tote, k, cx, cy)
        if n is None: continue
        cosang = abs(n[0] * ux + n[1] * uy)
        ang = math.acos(min(1.0, cosang))
        q *= 1.0 if ang <= F_CONE else max(0.0, 1 - (ang - F_CONE) / math.radians(20))
    if FINGER_3D:   # Dec 14 (owner: a flat board pinched "from the flat surface"): the pads press horizontally, so the
        # face they touch must be steep: its normal within the friction cone of the closing direction (90 deg - steepness)
        for st in (st1, st2):
            off = math.radians(90.0 - st)
            q *= 1.0 if off <= F_CONE else max(0.0, 1 - (off - F_CONE) / math.radians(20))
    # 4. hold: friction vs load; twisting about the closing axis from the centre of mass offset
    com = it.c + it.R @ it.com_local
    d_perp = abs((com[0] - x) * vx + (com[1] - y) * vy)
    W = DYN * it.mass * G
    m_ax = 2 * F_MU * F_FORCE / W
    m_tw = F_PAD_M / max(W * d_perp, 1e-4)
    m = min(m_ax, m_tw)
    p_hold = min(1.0, max(0.0, (m - 0.9) / 0.4))
    r.update(p=q * p_hold * 0.98, q=q, d_perp=d_perp, width=s1 + s2, m_ax=m_ax, m_tw=m_tw)
    r['reason'] = 'slip' if q < 0.999 and q <= p_hold else ('twist' if p_hold < 0.999 else 'random')
    return r


def _quat(R):
    """rotation matrix -> [w, x, y, z] rounded"""
    t = R[0, 0] + R[1, 1] + R[2, 2]
    if t > 0:
        S = math.sqrt(t + 1.0) * 2; w = 0.25 * S; x = (R[2, 1] - R[1, 2]) / S; y = (R[0, 2] - R[2, 0]) / S; z = (R[1, 0] - R[0, 1]) / S
    elif R[0, 0] > R[1, 1] and R[0, 0] > R[2, 2]:
        S = math.sqrt(1.0 + R[0, 0] - R[1, 1] - R[2, 2]) * 2; w = (R[2, 1] - R[1, 2]) / S; x = 0.25 * S; y = (R[0, 1] + R[1, 0]) / S; z = (R[0, 2] + R[2, 0]) / S
    elif R[1, 1] > R[2, 2]:
        S = math.sqrt(1.0 + R[1, 1] - R[0, 0] - R[2, 2]) * 2; w = (R[0, 2] - R[2, 0]) / S; x = (R[0, 1] + R[1, 0]) / S; y = 0.25 * S; z = (R[1, 2] + R[2, 1]) / S
    else:
        S = math.sqrt(1.0 + R[2, 2] - R[0, 0] - R[1, 1]) * 2; w = (R[1, 0] - R[0, 1]) / S; x = (R[0, 2] + R[2, 0]) / S; y = (R[1, 2] + R[2, 1]) / S; z = 0.25 * S
    return [round(float(w), 4), round(float(x), 4), round(float(y), 4), round(float(z), 4)]


def miss_why(T, r):
    """plain words for a miss; an item standing on its edge against the wall says so (Dec 13, film)"""
    k = r.get('k', -1)
    if 0 <= k < len(T.items) and T.items[k].lean is not None and r.get('reason') in ('tilt', 'edge', 'no_contact', 'crash', 'slip', 'twist', 'palm_crash', 'finger_collision'):
        return 'the %s stands on its edge against the tote wall; no flat face to hold' % KINDS[T.items[k].kind]['name']
    return MISS_WORDS.get(r['reason'], r['reason'])


def nudge(tote, x, y, rng):
    """the tool stirs the tote around (x,y): items within 12 cm move 1-3 cm and turn up to 25 deg; leaning ones
    within reach fall flat with probability 0.6. Then everything re-settles."""
    moved = 0
    for it in tote.items:
        if math.hypot(it.x - x, it.y - y) > 0.12: continue
        ang = rng.uniform(0, 2 * math.pi); dist = rng.uniform(0.01, 0.03)
        it.x = float(np.clip(it.x + dist * math.cos(ang), TOTE_CX - TOTE_LX / 2 + it.fy, TOTE_CX + TOTE_LX / 2 - it.fy))
        it.y = float(np.clip(it.y + dist * math.sin(ang), TOTE_CY - TOTE_LY / 2 + it.fy, TOTE_CY + TOTE_LY / 2 - it.fy))
        it.yaw += rng.uniform(-0.44, 0.44)
        if it.lean is not None and rng.random() < 0.6: it.lean = None
        moved += 1
    tote.resettle()
    return moved



# ------------------------------------------------------------------ v1.1 (Dec 14): a program's own tool (rack slot 3)
# SIMULATED tool models built from the same rules as the built-in tools, so a designed tool is a trade-off, not a cheat.
STEEL_KINDS = {'bracket', 'brake_pad', 'small_casting', 'shaft', 'spanner', 'ring_flange', 'lean_panel', 'flat_plate',
               'tray', 'tin_lying'}          # solid steel/iron goods; bags of steel parts are NOT steel to a magnet

def _cup_disc(r):
    ring = [(0.0, 1)] + [(r * f, n) for f, n in ((1 / 3, 8), (2 / 3, 16), (1.0, 24))]
    return np.array([(q * math.cos(2 * math.pi * k / n), q * math.sin(2 * math.pi * k / n)) for q, n in ring for k in range(n)])

def _one_cup(tote, cx, cy, z, r, stroke):
    """one cup of radius r at (cx,cy), tip at z, bellows travel `stroke`: same seal rules as the built-in cup"""
    D = _cup_disc(r); X = cx + D[:, 0]; Y = cy + D[:, 1]
    h, idx, pid, fid = cast(tote.items, X, Y)
    top = h.max(); k = int(idx[h.argmax()])
    out = dict(k=k, contact=float(top), p_seal=0.0, F=0.0, reason='random', tilt=0.0)
    if k < 0: out['reason'] = 'floor'; return out
    if top < z - TIP_REACH: out['reason'] = 'no_contact'; return out
    if top > z + stroke: out['reason'] = 'crash'; return out
    same = (idx == k) & (pid == pid[h.argmax()]) & (fid == fid[h.argmax()])
    if not same.all(): out['reason'] = 'edge'; return out
    A = np.stack([np.ones_like(X), D[:, 0], D[:, 1]], 1)
    coef, *_ = np.linalg.lstsq(A, h, rcond=None)
    resid = float(np.abs(h - A @ coef).max()); tilt = math.degrees(math.atan(math.hypot(coef[1], coef[2])))
    f_tilt = 1.0 if tilt <= 15 else max(0.0, 1 - (tilt - 15) / 15)
    f_res = 1.0 if resid <= 0.0025 else max(0.0, 1 - (resid - 0.0025) / 0.003)
    it = tote.items[k]
    out.update(p_seal=f_tilt * f_res * it.poro, tilt=tilt,
               F=VAC_PA * math.pi * r ** 2 * (1 - 0.5 * min(1.0, resid / 0.0055)) * (0.75 + 0.25 * it.poro))
    worst = min((f_tilt, 'tilt'), (f_res, 'curvature'), (it.poro, 'porous'))
    out['reason'] = worst[1] if worst[0] < 0.999 else 'random'
    return out

def suction3_eval(tote, x, y, z, yaw, P):
    """1 or 2 cups (centres +-spacing/2 along yaw). Each cup must seal on its own; the held weight and the lever moment
    are shared by the cups that seal (two cups add a couple of F x spacing/2 against peel)."""
    r = P['cup_d'] / 2; n = int(P['cups'] or 1)
    offs = [(0.0, 0.0)] if n == 1 else [(math.cos(yaw) * P['spacing'] / 2 * s, math.sin(yaw) * P['spacing'] / 2 * s) for s in (-1, 1)]
    cups = [_one_cup(tote, x + ox, y + oy, z, r, P['bellows']) for ox, oy in offs]
    ks = {c['k'] for c in cups}
    if len(ks) > 1 or -1 in ks:
        bad = next(c for c in cups if c['k'] < 0 or c['reason'] in ('floor', 'no_contact', 'crash', 'edge')) if any(c['k'] < 0 for c in cups) else cups[0]
        return dict(p=0.0, k=cups[0]['k'] if cups[0]['k'] >= 0 else -1, reason='two_items' if (len(ks) > 1 and -1 not in ks) else bad['reason'])
    k = cups[0]['k']
    for c in cups:
        if c['reason'] in ('no_contact', 'crash', 'edge'): return dict(p=0.0, k=k, reason=c['reason'])
    it = tote.items[k]; com = it.c + it.R @ it.com_local; d = math.hypot(com[0] - x, com[1] - y); W = DYN * it.mass * G
    def p_hold(F_list):
        F = sum(F_list)
        couple = (min(F_list) * P['spacing'] / 2) if len(F_list) == 2 else 0.0
        m_ax = F / W; m_mo = (sum(f * r * 0.6 for f in F_list) + couple) / (W * max(d, 1e-4))
        return min(1.0, max(0.0, (min(m_ax, m_mo) - 0.9) / 0.4)), (m_mo < m_ax)
    if n == 1:
        ph, peel = p_hold([cups[0]['F']]); p = cups[0]['p_seal'] * ph
        reason = cups[0]['reason'] if cups[0]['p_seal'] < 0.999 else ('peel' if peel else 'heavy') if ph < 0.999 else 'random'
    else:
        a, b = cups
        ph2, peel = p_hold([a['F'], b['F']]); pa, _ = p_hold([a['F']]); pb, _ = p_hold([b['F']])
        p = a['p_seal'] * b['p_seal'] * ph2 + a['p_seal'] * (1 - b['p_seal']) * pa + (1 - a['p_seal']) * b['p_seal'] * pb
        reason = 'curvature' if min(a['p_seal'], b['p_seal']) < 0.5 else ('peel' if peel else 'heavy') if ph2 < 0.999 else 'random'
    return dict(p=p * 0.985, k=k, reason=reason, d_com=d)

def fingers3_eval(tote, x, y, z, yaw, open_w, P):
    """the built-in finger rules with the tool's numbers: opening, pad width, finger length, grip force"""
    g = globals(); keep = (g['F_MAX_OPEN'], g['F_B'], g['F_LEN'], g['F_FORCE'])
    try:
        g['F_MAX_OPEN'], g['F_B'], g['F_LEN'], g['F_FORCE'] = P['max_open'], P['pad_w'], P['finger_len'], P['grip_n']
        return finger_eval(tote, x, y, z, yaw, open_w)
    finally:
        g['F_MAX_OPEN'], g['F_B'], g['F_LEN'], g['F_FORCE'] = keep

def magnet_eval(tote, x, y, z, yaw, P):
    """flat magnet face (face_w x face_l, long side along yaw) pressed down at (x,y), face at height z.
    Pull per face point falls with its air gap (half at 0.8 mm); only points over steel goods pull. Holds against the
    item's weight and the lever moment about the face's edge; a second steel item under the face that it lifts too is a
    double pick (a miss)."""
    nw, nl = 7, 11
    u = np.array([math.cos(yaw), math.sin(yaw)]); v = np.array([-u[1], u[0]])
    a = np.linspace(-P['face_l'] / 2, P['face_l'] / 2, nl); b = np.linspace(-P['face_w'] / 2, P['face_w'] / 2, nw)
    A, B = np.meshgrid(a, b); X = x + A.ravel() * u[0] + B.ravel() * v[0]; Y = y + A.ravel() * u[1] + B.ravel() * v[1]
    h, idx, pid, fid = cast(tote.items, X, Y)
    top = float(h.max()); kc = int(idx[h.argmax()])
    r = dict(p=0.0, k=kc)
    if kc < 0: r['reason'] = 'floor'; return r
    if top < z - TIP_REACH: r['reason'] = 'no_contact'; return r
    if top > z + 0.004: r['reason'] = 'crash'; return r
    gap = top - h; per = P['pull_n'] / len(h) / (1.0 + (gap / 0.0008) ** 2)
    pull = {}
    for i, k in enumerate(idx):
        if k >= 0 and tote.items[int(k)].kind in STEEL_KINDS: pull[int(k)] = pull.get(int(k), 0.0) + per[i]
    if not pull: r['reason'] = 'not_steel'; return r
    k = max(pull, key=pull.get); F = pull[k]; it = tote.items[k]; r['k'] = k
    com = it.c + it.R @ it.com_local; d = math.hypot(com[0] - x, com[1] - y); W = DYN * it.mass * G
    lever = 0.5 * min(P['face_w'], P['face_l']) / 2
    m = min(F / W, F * lever / (W * max(d, 1e-4)))
    ph = min(1.0, max(0.0, (m - 0.9) / 0.4))
    others = [j for j, f in pull.items() if j != k and f > DYN * tote.items[j].mass * G * 0.9]
    r.update(p=ph * 0.985 * (0.15 if others else 1.0), pull_n=F, d_com=d,
             reason='two_items' if others else ('peel' if F * lever / max(d, 1e-4) < F else 'heavy') if ph < 0.999 else 'random')
    return r

# ------------------------------------------------------------------ the world
class World:
    STOCK = 6                         # items per stock tote with --finite-stock (agreed with qnx2, Dec 13)

    def __init__(self, seed=1, hub=None, run_dir=None, kinds=None, finite=False):
        self.seed = seed
        self.rng = np.random.default_rng(seed)
        self.totes = {}                 # tote id -> Tote
        self.sku_override = {}          # tote -> sku (from the brain, if told)
        self.held = {}                  # cell -> (item, tote)
        self.orders = {}                # order tote -> {slot: item}
        self.finite = finite            # --finite-stock: 6 per tote, never refilled except by a restock command
        self.fills = {}                 # tote -> how many times it was filled (seeds each fill's content)
        self.restock_at = {}            # tote -> monotonic time when a commanded restock lands
        self.stock_totes = []           # --stock-totes: ids preloaded and announced at start and after a reset (what was placed, for `world bin` of the order tote)
        self.last_frame = {}            # cell -> (tote, frame array)
        self.kinds = kinds              # restrict kinds (tests): list or None
        self.lock = threading.RLock()
        self.hub = hub
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM) if hub else None
        self.run_dir = run_dir
        self.stats = dict(frames=0, grasps=0, held=0, places=0, restocks=0)
        self.t0 = time.monotonic_ns()
        self.ops = {}                   # tote -> operations served (per-tote random stream, Dec 13)
        self.fast = False               # --fast: no bin/stock/frame_meta telemetry (fast shifts)
        self.keep_fail = False          # --keep-fail: keep each cell's frames + tote states since MARK, SAVEFAIL writes them
        self.ring = {}                  # cell -> [(tote, frame, rows)]
        self.tool3 = {}                 # cell -> its program's own tool (v1.1), set by TOOL3

    # telemetry
    def emit(self, k, **kw):
        if not self.sock: return
        msg = dict(t=time.monotonic_ns(), src='world', k=k); msg.update(kw)
        b = json.dumps(msg, separators=(',', ':')).encode()
        try: self.sock.sendto(b, self.hub)
        except OSError: pass

    def emit_skus(self):
        seen = {}; skus = []
        for s in range(NSKU):
            k = sku_kind(s); seen[k] = seen.get(k, 0) + 1
            skus.append(dict(sku=s, kind=k, name=KINDS[k]['name'] + ('' if seen[k] == 1 else ' ' + 'ABCDEFGH'[seen[k] - 1]),
                             shape=KINDS[k]['shape'], set=KINDS[k]['set']))
        # <= 1300 bytes per datagram: three parts of 8
        for part in range(3):
            self.emit('skus', scenario=SCEN['name'], seed=self.seed, skus=skus[part * 8:(part + 1) * 8], part=part, parts=3,
                      tote=[TOTE_LX, TOTE_LY, round(ZWALL - ZFLOOR, 3)], order_tote=ORDER_TOTE, zfloor=ZFLOOR)

    def cmd_restock(self, tote, delay=120.0, full=False):
        """refill a stock tote after delay seconds of wall time (default 120). delay 0: at once (the brain times the dwell
        in its own clock, e.g. fast shifts). full: refill even if items remain (a fresh full fill); otherwise only an
        empty tote is refilled. The fill is seeded by (seed, tote, fill number), so runs repeat."""
        def land():
            with self.lock:
                T = self.totes.get(tote)
                if tote in self.restock_at and (full or T is None or not T.items):
                    del self.restock_at[tote]; self._fill(tote, True)
                # else: as before, the entry stays and tote() refills the tote once it is empty
        with self.lock:
            self.restock_at[tote] = time.monotonic() + delay
            self.emit('restock_scheduled', tote=tote, in_s=delay, full=bool(full))
        if delay <= 0:
            land(); return
        def later():
            time.sleep(delay); land()
        threading.Thread(target=later, daemon=True).start()

    def preload(self, totes, spread_s=30.0):
        """generate and announce every stock tote (bin + stock) so the page draws real contents from the first frame;
        spread over spread_s, holding the lock per tote only. A tote a cell asks for meanwhile is generated on demand,
        identically (same seed and fill number)."""
        totes = list(totes)
        def run():
            gap = spread_s / max(1, len(totes))
            for t in totes:
                with self.lock:
                    if t not in self.totes: self._fill(t, False)
                    else: self.emit_bin(t); self.finite and self.emit_stock(t)
                time.sleep(gap)
            self.emit('preloaded', totes=len(totes), scenario=SCEN['name'], seed=self.seed)
        threading.Thread(target=run, daemon=True).start()

    def cmd_reset(self, epoch):
        with self.lock:
            known = sorted(set(self.totes) | set(self.stock_totes))
            self.totes.clear(); self.held.clear(); self.orders.clear(); self.fills.clear(); self.restock_at.clear()
            self.emit('reset', epoch=epoch, totes=len(known)); self.emit_skus()
        self.preload(known)                          # same seed and fill count 0: identical start content, re-announced

    def set_scenario(self, name, seed=None):
        global SCEN
        with self.lock:
            SCEN = load_scenario(name)
            if seed is not None: self.seed = int(seed)
            self.rng = np.random.default_rng(self.seed)
            self.totes.clear(); self.held.clear(); self.last_frame.clear(); self.sku_override.clear(); self.orders.clear()
            self.emit_skus()

    def emit_bin(self, tote):
        if self.fast: return
        """stock tote contents; qw..qz = the item's full orientation (unit quaternion, world from item frame; item frame:
        origin at the bottom centre of the resting pose, sx along x, sy along y, z up), so a leaning panel can be drawn leaning"""
        T = self.totes[tote]
        rows = []
        for it in T.items:
            yaw = math.atan2(it.R[1, 0], it.R[0, 0])
            tilt = math.degrees(math.acos(max(-1.0, min(1.0, it.R[2, 2]))))
            rows.append([it.id, it.kind, round(it.c[0] - TOTE_CX, 4), round(it.c[1] - TOTE_CY, 4),
                         round(it.c[2] - ZFLOOR, 4), round(yaw, 3), round(2 * it.fx, 3), round(2 * it.fy, 3),
                         round(it.h, 3), round(tilt, 1)] + _quat(it.R))
        chunk = 10
        parts = max(1, (len(rows) + chunk - 1) // chunk)
        for p in range(parts):
            self.emit('bin', tote=tote, role='stock', sku=self.sku_of(tote), items=rows[p * chunk:(p + 1) * chunk], part=p, parts=parts,
                      cols='item,kind,x,y,z,rz,sx,sy,sz,tilt_deg,qw,qx,qy,qz')

    def sku_of(self, tote):
        return self.sku_override.get(tote, tote_sku(tote))

    def emit_stock(self, tote):
        if self.fast: return
        T = self.totes.get(tote)
        self.emit('stock', tote=tote, sku=self.sku_of(tote), left=len(T.items) if T else self.STOCK, finite=self.finite)

    def trng(self, tote):
        """randomness for one operation on one tote: depends only on (seed, tote, fill, operation number on that tote),
        so a shift repeats for its seed whatever order the cells' requests arrive in (Dec 13)"""
        n = self.ops.get(tote, 0); self.ops[tote] = n + 1
        return np.random.default_rng([self.seed, tote, self.fills.get(tote, 0), n, 7])

    def _fill(self, tote, restock):
        kind = sku_kind(self.sku_of(tote)) if self.kinds is None else self.kinds[tote % len(self.kinds)]
        k = self.fills.get(tote, 0); self.fills[tote] = k + 1
        T = Tote(tote, kind, np.random.default_rng([self.seed, tote, k]), n=self.STOCK if self.finite else None)
        self.totes[tote] = T
        if restock: self.stats['restocks'] += 1; self.emit('restock', tote=tote)
        self.emit_bin(tote)
        if self.finite: self.emit_stock(tote)
        return T

    def tote(self, tote):
        T = self.totes.get(tote)
        if self.finite:
            # never refill silently: an empty tote stays empty until a commanded restock lands (120 s later)
            if T is None: return self._fill(tote, False)
            due = self.restock_at.get(tote)
            if due is not None and time.monotonic() >= due and not T.items:
                del self.restock_at[tote]; return self._fill(tote, True)
            return T
        if T is None or not T.items:
            kind = sku_kind(self.sku_of(tote)) if self.kinds is None else self.kinds[tote % len(self.kinds)]
            rng = np.random.default_rng([self.seed, tote, 0 if T is None else T.next_id])
            restock = T is not None
            T = Tote(tote, kind, rng)
            self.totes[tote] = T
            if restock:
                self.stats['restocks'] += 1; self.emit('restock', tote=tote)
            self.emit_bin(tote)
        return T

    # protocol actions
    def do_frame(self, cell, tote):
        with self.lock:
            T = self.tote(tote)
            f, mask = frame_cams(T, self.trng(tote))
            if mask is None:            # today's overhead frame: one orthographic camera; mask 1 = returned, 0 = no return
                mask = (~np.isnan(f)).astype(np.uint8)
                poses = [dict(cam='A', x=TOTE_CX, y=TOTE_CY, z=round(ZFLOOR + 0.85, 3), look_at=[TOTE_CX, TOTE_CY, ZFLOOR],
                              tilt_deg=0.0, yaw_deg=0.0, orthographic=True)]
            else:
                poses = [cam_pose_meta(c) for c in CAM_SETS[CAMS]]
            if not self.fast:
                rle = mask_rle(mask)
                self.emit('frame_meta', cell=cell, tote=tote, cams=len(poses), mode=CAMS,
                          poses=poses, w=FW, h=FH,
                          seen={'none': int((mask == 0).sum()), 'A': int((mask == 1).sum()), 'B': int((mask == 2).sum()), 'both': int((mask == 3).sum())},
                          mask_rle=rle if len(rle) <= 3000 else None, mask_note=None if len(rle) <= 3000 else 'mask too long for one datagram')
            self.last_frame[cell] = (tote, f)
            if self.keep_fail:
                rows = [[it.id, it.kind] + [round(float(v), 5) for v in it.c] + [round(float(v), 5) for v in it.R.ravel()] for it in T.items]
                rg = self.ring.setdefault(cell, [])
                if len(rg) < 24: rg.append((tote, f, rows))
            self.stats['frames'] += 1
            return f

    def do_grasp(self, cell, tote, x, y, z, task=0):
        with self.lock:
            if cell in self.held: return 'BUSY holding'
            T = self.tote(tote)
            self.stats['grasps'] += 1
            r = grasp_eval(T, x, y, z)
            rng = self.trng(tote)
            if r['k'] >= 0 and rng.random() < r['p']:
                it = T.remove(r['k'])
                self.held[cell] = (it, tote)
                self.stats['held'] += 1
                self.emit('attach', cell=cell, task=task, item=it.id, tote=tote, kind=it.kind, tool='suction')
                self.emit_bin(tote)
                if self.finite: self.emit_stock(tote)
                return 'HELD %d' % it.id
            if r['reason'] in ('crash', 'edge', 'tilt', 'curvature', 'porous', 'peel', 'heavy') and r['k'] >= 0:
                T.nudge(r['k'], rng, 0.006 if r['reason'] == 'crash' else 0.002)
                self.emit_bin(tote)
            self.emit('miss', cell=cell, task=task, tote=tote, reason=r['reason'], why=miss_why(T, r), tool='suction')
            return 'MISS'

    def do_fgrasp(self, cell, tote, x, y, z, yaw, open_w, task=0):
        with self.lock:
            if cell in self.held: return 'BUSY holding'
            T = self.tote(tote)
            self.stats['grasps'] += 1
            r = finger_eval(T, x, y, z, yaw, open_w)
            rng = self.trng(tote)
            if r['k'] >= 0 and rng.random() < r['p']:
                it = T.remove(r['k'])
                self.held[cell] = (it, tote)
                self.stats['held'] += 1
                self.emit('attach', cell=cell, task=task, item=it.id, tote=tote, kind=it.kind, tool='fingers')
                self.emit_bin(tote)
                if self.finite: self.emit_stock(tote)
                return 'HELD %d' % it.id
            if r['reason'] in ('finger_collision', 'palm_crash', 'slip') and r['k'] >= 0:
                T.nudge(r['k'], rng, 0.003); self.emit_bin(tote)
            self.emit('miss', cell=cell, task=task, tote=tote, reason=r['reason'], why=miss_why(T, r), tool='fingers')
            return 'MISS'

    def do_nudge(self, cell, tote, x, y, task=0):
        with self.lock:
            T = self.tote(tote)
            n = nudge(T, x, y, self.trng(tote))
            self.emit('nudge', cell=cell, task=task, tote=tote, moved=n)
            self.emit_bin(tote)
            return 'NUDGED %d' % n

    def do_place(self, cell, order_tote, slot):
        with self.lock:
            if cell not in self.held: return 'NOTHING'
            it, tote = self.held.pop(cell)
            self.stats['places'] += 1
            self.emit('release', cell=cell, item=it.id, tote=order_tote, slot=slot, kind=it.kind)
            self.orders.setdefault(order_tote, {})[slot] = it
            self.emit_order_bin(order_tote)
            return 'PLACED %d' % it.id

    def emit_order_bin(self, tote):
        """`world bin` for an order tote: items standing in their slots (3 x 2 at 0.12 m), poses relative to the order
        tote centre, z from its floor, upright (the cell sets items down; their pose inside the slot is not simulated)."""
        rows = []
        for slot, it in sorted(self.orders.get(tote, {}).items()):
            x = ((slot % 3) - 1) * 0.12; y = ((slot // 3) - 0.5) * 0.12
            # same columns as a stock tote's rows, so the page draws the item with its own kind's model (a coil stays a coil):
            # resting pose, set down level (identity orientation), origin at its bottom centre
            rows.append([it.id, it.kind, round(x, 4), round(y, 4), 0.0, 0.0, round(2 * it.fx, 3), round(2 * it.fy, 3), round(it.h, 3), 0.0,
                         1.0, 0.0, 0.0, 0.0])
        self.emit('bin', tote=tote, role='order', items=rows, part=0, parts=1, cols='item,kind,x,y,z,rz,sx,sy,sz,tilt_deg,qw,qx,qy,qz')

    def do_drop(self, cell):
        with self.lock:
            if cell not in self.held: return 'NOTHING'
            it, tote = self.held.pop(cell)
            T = self.tote(tote)
            it.x, it.y = TOTE_CX, TOTE_CY
            T.items.append(it); T.resettle(); self.emit_bin(tote)
            self.emit('release', cell=cell, item=it.id, tote=tote, slot=-1, kind=it.kind)
            return 'DROPPED %d' % it.id

    def do_tool3(self, cell, a):
        fam = int(a[0]); keys = ('cups', 'cup_d', 'spacing', 'bellows', 'finger_len', 'max_open', 'pad_w', 'grip_n', 'face_w', 'face_l', 'pull_n', 'mass')
        P = dict(family=fam, **{k: float(x) for k, x in zip(keys, a[1:])})
        with self.lock:
            self.tool3[cell] = P
        self.emit('tool3', cell=cell, family=['none', 'suction', 'fingers', 'magnet'][fam] if 0 <= fam <= 3 else fam,
                  **{k: P[k] for k in keys})
        return 'OK'

    def do_grasp3(self, cell, tote, x, y, z, yaw, open_w, task=0):
        with self.lock:
            P = self.tool3.get(cell)
            if not P: return 'ERR no tool3'
            if cell in self.held: return 'BUSY holding'
            T = self.tote(tote); self.stats['grasps'] += 1
            fam = int(P['family'])
            r = (suction3_eval(T, x, y, z, yaw, P) if fam == 1 else fingers3_eval(T, x, y, z, yaw, open_w, P) if fam == 2
                 else magnet_eval(T, x, y, z, yaw, P))
            rng = self.trng(tote); tn = 'tool3:' + ['none', 'suction', 'fingers', 'magnet'][fam]
            if r['k'] >= 0 and rng.random() < r['p']:
                it = T.remove(r['k']); self.held[cell] = (it, tote); self.stats['held'] += 1
                self.emit('attach', cell=cell, task=task, item=it.id, tote=tote, kind=it.kind, tool=tn)
                self.emit_bin(tote)
                if self.finite: self.emit_stock(tote)
                return 'HELD %d' % it.id
            if r['k'] >= 0 and r['reason'] in ('crash', 'edge', 'tilt', 'curvature', 'porous', 'peel', 'heavy', 'slip', 'twist', 'two_items'):
                T.nudge(r['k'], rng, 0.003); self.emit_bin(tote)
            why = 'the magnet only holds steel goods' if r['reason'] == 'not_steel' else miss_why(T, r)
            self.emit('miss', cell=cell, task=task, tote=tote, reason=r['reason'], why=why, tool=tn)
            return 'MISS'

    def do_mark(self, cell):
        with self.lock:
            self.ring[cell] = []
            return 'OK'

    def do_savefail(self, cell, task):
        """write every frame this cell planned on since its last MARK, each with the tote's true state at that moment
        (items: id, kind, origin x y z, rotation 3x3 row-major) - training data for the grasp net, never shown to a picker"""
        with self.lock:
            rg = self.ring.pop(cell, [])
            d = os.path.join(self.run_dir or ((os.environ.get("VERRA_ROOT") or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))) + "/runs/current"), 'fail')
            os.makedirs(d, exist_ok=True)
            for k, (tote, f, rows) in enumerate(rg):
                base = os.path.join(d, 'c%d_t%d_%d' % (cell, task, k))
                f.tofile(base + '.f32')
                json.dump(dict(cell=cell, task=task, k=k, tote=tote, kind=self.totes[tote].kind if tote in self.totes else None,
                               w=FW, h=FH, x0=X0, y0=Y0, res=RES, zfloor=ZFLOOR, seed=self.seed, fill=self.fills.get(tote, 1) - 1, finite=self.finite,
                               scenario=SCEN['name'], dock_y=DOCK_Y,
                               cols='item,kind,x,y,z,R00..R22', items=rows), open(base + '.json', 'w'))
            return 'SAVED %d' % len(rg)

    def do_save(self, cell, tag):
        with self.lock:
            if cell not in self.last_frame: return 'ERR no frame'
            tote, f = self.last_frame[cell]
            name = 'c%d_%s_%d' % (cell, tag, time.monotonic_ns() // 1000000)
            d = os.path.join(self.run_dir or ((os.environ.get("VERRA_ROOT") or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))) + "/runs/current"), 'frames')
            os.makedirs(d, exist_ok=True)
            f.tofile(os.path.join(d, name + '.f32'))
            return 'SAVED frames/%s.f32' % name


# ------------------------------------------------------------------ TCP server (protocol in PROTOCOL.md)
class Handler(socketserver.StreamRequestHandler):
    def handle(self):
        W = self.server.world
        while True:
            line = self.rfile.readline()
            if not line: return
            a = line.decode(errors='replace').split()
            if not a: continue
            c = a[0].upper()
            try:
                if c == 'HELLO':
                    rep = 'OK worldsim v1 w=%d h=%d x0=%.4f y0=%.4f res=%.4f zfloor=%.4f zwall=%.4f zmax=%.3f' % (
                        FW, FH, X0, Y0, RES, ZFLOOR, ZWALL, ZMAX)
                elif c == 'FRAME':
                    f = W.do_frame(int(a[1]), int(a[2]))
                    b = f.tobytes()
                    self.wfile.write(('FRAME %d %d %.4f %.4f %.4f %.4f %d\n' % (FW, FH, X0, Y0, RES, ZFLOOR, len(b))).encode())
                    self.wfile.write(b); self.wfile.flush(); continue
                elif c == 'GRASP':
                    rep = W.do_grasp(int(a[1]), int(a[2]), float(a[3]), float(a[4]), float(a[5]), int(a[6]) if len(a) > 6 else 0)
                elif c == 'FGRASP':
                    rep = W.do_fgrasp(int(a[1]), int(a[2]), float(a[3]), float(a[4]), float(a[5]), float(a[6]), float(a[7]),
                                      int(a[8]) if len(a) > 8 else 0)
                elif c == 'NUDGE':
                    rep = W.do_nudge(int(a[1]), int(a[2]), float(a[3]), float(a[4]), int(a[5]) if len(a) > 5 else 0)
                elif c == 'PLACE':
                    rep = W.do_place(int(a[1]), int(a[2]), int(a[3]))
                elif c == 'DROP':
                    rep = W.do_drop(int(a[1]))
                elif c == 'TOOL3':
                    rep = W.do_tool3(int(a[1]), a[2:15])
                elif c == 'GRASP3':
                    rep = W.do_grasp3(int(a[1]), int(a[2]), float(a[3]), float(a[4]), float(a[5]), float(a[6]), float(a[7]), int(a[8]) if len(a) > 8 else 0)
                elif c == 'MARK':
                    rep = W.do_mark(int(a[1]))
                elif c == 'SAVEFAIL':
                    rep = W.do_savefail(int(a[1]), int(a[2]))
                elif c == 'SAVE':
                    rep = W.do_save(int(a[1]), a[2] if len(a) > 2 else 'help')
                elif c == 'NAME':                      # catalogue name of a SKU (order data, not item truth)
                    rep = 'NAME ' + KINDS[sku_kind(int(a[1]))]['name']
                elif c == 'SKU':
                    W.sku_override[int(a[1])] = int(a[2]) % NSKU; rep = 'OK'
                elif c == 'STATS':
                    rep = 'STATS ' + json.dumps(W.stats, separators=(',', ':'))
                elif c == 'BYE':
                    self.wfile.write(b'BYE\n'); return
                else:
                    rep = 'ERR unknown'
            except (IndexError, ValueError) as e:
                rep = 'ERR %s' % e
            self.wfile.write((rep + '\n').encode()); self.wfile.flush()


class Server(socketserver.ThreadingMixIn, socketserver.TCPServer):
    allow_reuse_address = True
    daemon_threads = True


def main():
    global CAMS
    ap = argparse.ArgumentParser()
    ap.add_argument('--port', type=int, default=int(os.environ.get('VERRA_WORLD', '127.0.0.1:9320').rsplit(':', 1)[1]))
    ap.add_argument('--bind', default='127.0.0.1')
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--hub', default=os.environ.get('VERRA_HUB', '127.0.0.1:9310'))
    ap.add_argument('--run', default=os.environ.get('VERRA_RUN', ((os.environ.get("VERRA_ROOT") or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))) + "/runs/current")))
    ap.add_argument('--ctl', default=os.environ.get('VERRA_WORLD_CTL', '127.0.0.1:9321'), help='UDP JSON control (scenario)')
    ap.add_argument('--scenario', default='ecommerce')
    ap.add_argument('--stock-totes', default='', help='A-B: generate and announce these stock totes at start and after a reset')
    ap.add_argument('--cams', default=None, choices=['overhead', 'overhead_pt', 'one', 'two'], help='camera set (default VERRA_CAMS or overhead)')
    ap.add_argument('--fast', action='store_true', help='fast shifts: no bin/stock/frame_meta telemetry')
    ap.add_argument('--keep-fail', action='store_true', help='keep frames + tote states per cell; SAVEFAIL writes them to <run>/fail/')
    ap.add_argument('--finite-stock', action='store_true', help='6 items per stock tote, no silent refill (integration floor)')
    ap.add_argument('--kinds', default='', help='comma list: restrict to these kinds (tests / held-out eval)')
    a = ap.parse_args()
    h, p = a.hub.rsplit(':', 1)
    if a.cams: CAMS = a.cams

    W = World(a.seed, hub=(h, int(p)), run_dir=a.run, kinds=[k for k in a.kinds.split(',') if k] or None, finite=a.finite_stock)
    W.fast = a.fast; W.keep_fail = a.keep_fail
    if a.scenario != 'ecommerce': W.set_scenario(a.scenario)
    if a.stock_totes:
        lo, hi = (int(x) for x in a.stock_totes.split('-')); W.stock_totes = list(range(lo, hi + 1)); W.preload(W.stock_totes)
    srv = Server((a.bind, a.port), Handler); srv.world = W
    def beat():
        while True:
            W.emit_skus(); time.sleep(5)
    def ctl():
        ch, cp = a.ctl.rsplit(':', 1)
        cs = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); cs.bind((ch, int(cp)))
        while True:
            b, _ = cs.recvfrom(65536)
            try: m = json.loads(b)
            except ValueError: continue
            if m.get('cmd') == 'scenario':
                # Dec 13: the scenario changes ONLY by restarting the world (cell/tools/restart_world.sh SCEN SEED), so the
                # world and the brain can never run different catalogues; a control-port switch is refused and reported
                W.emit('scenario_refused', asked=str(m.get('name'))[:40], seed=m.get('seed'), scenario=SCEN['name'], world_seed=W.seed,
                       why='restart the world with cell/tools/restart_world.sh to change the scenario')
                print('scenario %r refused: use restart_world.sh (running %s seed %s)' % (m.get('name'), SCEN['name'], W.seed), flush=True)
            elif m.get('cmd') == 'restock' and isinstance(m.get('tote'), int) and W.finite:
                dl = m.get('delay', 120.0); dl = float(dl) if isinstance(dl, (int, float)) and dl >= 0 else 120.0
                W.cmd_restock(m['tote'], dl, bool(m.get('full', False)))
                print('restock %d in %g s%s' % (m['tote'], dl, ' (full)' if m.get('full') else ''), flush=True)
            elif m.get('cmd') == 'reset':
                W.cmd_reset(m.get('epoch')); print('reset epoch %s' % m.get('epoch'), flush=True)
    threading.Thread(target=ctl, daemon=True).start()
    threading.Thread(target=beat, daemon=True).start()
    print('worldsim on %s:%d seed=%d hub=%s run=%s finite_stock=%s cams=%s (SIMULATED world)' % (a.bind, a.port, a.seed, a.hub, a.run, a.finite_stock, CAMS), flush=True)
    srv.serve_forever()


if __name__ == '__main__':
    main()
