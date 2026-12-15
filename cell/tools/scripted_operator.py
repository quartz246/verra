#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""scripted_operator - answers the cells' help requests in unattended runs, labelled "scripted" in the log.

Follows $VERRA_RUN/telemetry.jsonl; for every open `cell help` request it loads the saved camera frame
(frames/<name>.f32, float32 heights, row j = y increasing), picks a point with the policy below (POLICY),
waits a delay (a person is not instant), and sends
  {"cmd":"help_answer","req":id,"x":m,"y":m,"by":"scripted"}
to the hub's command input (HTTP POST to --post URL, the real path) or, in a cell-only dev loop, as UDP JSON
to --udp host:port (fake_brain --cmd). It is a script, not a person: every answer says "by":"scripted".

  scripted_operator.py [--run DIR] (--post URL | --udp HOST:PORT) [--delay 2.0] [--miss 0.0] [--seed 1]
"""
import argparse, json, os, socket, sys, time, urllib.request
import numpy as np


POLICY = """Scripted operator policy (uses only the camera frame a person sees, never item truth):
 1. holes (no return) are filled from neighbours; the map is smoothed 3x3 (a person does not see sensor noise);
 2. flat = above the tote floor by 8 mm and every step to a neighbour pixel under 1.2 mm (slope under ~22 deg);
 3. flat pixels are grouped into connected surfaces;
 4. on each surface, the places where the cup fits = at least 18 mm (6 px) inside the surface's edge;
 5. the surface chosen is the one with the most room for the cup, higher surfaces preferred (not covered by others):
    score = cup-fit area x (1 + 3 x height above the floor in metres);
 6. the click is the cup-fit point nearest the surface's centre (for a box seen from above, near its centre of mass);
 7. no surface fits the cup: click the middle of the largest flat surface anyway;
 8. a click lands within about 2 mm of where it was aimed (Gaussian sigma 2 mm)."""


def choose_point(z, x0, y0, res, zfloor, rng):
    z = np.where(np.isnan(z), np.nan, z).astype(np.float64)
    H, W = z.shape
    for _ in range(3):                                    # fill holes from valid neighbours
        m = np.isnan(z)
        if not m.any(): break
        p = np.pad(z, 1, constant_values=np.nan)
        nb = np.stack([p[:-2, 1:-1], p[2:, 1:-1], p[1:-1, :-2], p[1:-1, 2:]])
        z = np.where(m, np.nanmax(np.where(np.isnan(nb), -np.inf, nb), axis=0), z)
        z[np.isinf(z)] = np.nan
    z = np.where(np.isnan(z), zfloor, z)
    p = np.pad(z, 1, mode='edge')
    zs = sum(p[1 + dj:H + 1 + dj, 1 + di:W + 1 + di] for dj in (-1, 0, 1) for di in (-1, 0, 1)) / 9.0
    flat = zs > zfloor + 0.008
    d = np.abs(np.diff(zs, axis=1)) < 0.0012
    flat[:, 1:] &= d; flat[:, :-1] &= d
    d = np.abs(np.diff(zs, axis=0)) < 0.0012
    flat[1:, :] &= d; flat[:-1, :] &= d
    lab = -np.ones((H, W), dtype=np.int64); regions = []; nl = 0
    for j0, i0 in zip(*np.nonzero(flat)):
        if lab[j0, i0] >= 0: continue
        st = [(j0, i0)]; lab[j0, i0] = nl; px = []
        while st:
            j, i = st.pop(); px.append((j, i))
            for a_, b_ in ((j + 1, i), (j - 1, i), (j, i + 1), (j, i - 1)):
                if 0 <= a_ < H and 0 <= b_ < W and flat[a_, b_] and lab[a_, b_] < 0:
                    lab[a_, b_] = nl; st.append((a_, b_))
        if len(px) >= 30: regions.append((nl, np.array(px)))
        nl += 1
    pick = None; fallback = None
    for lid, px in regions:
        m = lab == lid
        depth = np.zeros((H, W), np.int32); cur = m.copy()
        for dd in range(1, 9):                            # erosion depth up to 8 px
            depth[cur] = dd
            nxt = cur.copy()
            nxt[1:, :] &= cur[:-1, :]; nxt[:-1, :] &= cur[1:, :]; nxt[:, 1:] &= cur[:, :-1]; nxt[:, :-1] &= cur[:, 1:]
            nxt[0, :] = nxt[-1, :] = False; nxt[:, 0] = nxt[:, -1] = False
            cur = nxt
            if not cur.any(): break
        fit = np.argwhere(depth >= 6)
        cj, ci = px[:, 0].mean(), px[:, 1].mean()
        hgt = zs[px[:, 0], px[:, 1]].mean() - zfloor
        if len(fit):
            score = len(fit) * (1 + 3 * hgt)
            k = np.argmin((fit[:, 0] - cj) ** 2 + (fit[:, 1] - ci) ** 2)
            if pick is None or score > pick[0]: pick = (score, fit[k][0], fit[k][1])
        elif fallback is None or len(px) > fallback[0]:
            k = np.argmin((px[:, 0] - cj) ** 2 + (px[:, 1] - ci) ** 2)
            fallback = (len(px), px[k][0], px[k][1])
    if pick is None: pick = fallback
    if pick is None:
        j, i = np.unravel_index(np.argmax(zs), zs.shape)
    else:
        j, i = pick[1], pick[2]
    x = x0 + (i + 0.5) * res + rng.normal(0, 0.002)
    y = y0 + (j + 0.5) * res + rng.normal(0, 0.002)
    return float(x), float(y)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--run', default=os.environ.get('VERRA_RUN', ((os.environ.get("VERRA_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))) + "/runs/current")))
    ap.add_argument('--post', default='', help='hub command URL (HTTP POST JSON)')
    ap.add_argument('--udp', default='', help='host:port for UDP JSON commands (fake_brain --cmd)')
    ap.add_argument('--delay', type=float, default=2.0, help='seconds before answering (a person is not instant)')
    ap.add_argument('--seed', type=int, default=1)
    a = ap.parse_args()
    if not a.post and not a.udp: sys.exit('need --post URL or --udp HOST:PORT')
    rng = np.random.default_rng(a.seed)
    us = socket.socket(socket.AF_INET, socket.SOCK_DGRAM) if a.udp else None
    if us: h, p = a.udp.rsplit(':', 1); dest = (h, int(p))
    path = os.path.join(a.run, 'telemetry.jsonl')
    while not os.path.exists(path): time.sleep(0.5)
    f = open(os.path.realpath(path)); f.seek(0, 2)
    pending = []                     # (due time, msg)
    print('scripted_operator following %s (answers say by=scripted)' % path, flush=True)
    while True:
        line = f.readline()
        if not line:
            now = time.time()
            for due, m in [q for q in pending if q[0] <= now]:
                pending.remove((due, m))
                try:
                    fr = np.fromfile(os.path.join(a.run, m['frame']), dtype='<f4').reshape(m['h'], m['w'])
                except (OSError, ValueError) as e:
                    print('frame missing', m.get('frame'), e, flush=True); continue
                x, y = choose_point(fr, m['x0'], m['y0'], m['res'], m.get('zfloor', float(np.nanmin(fr))), rng)
                cmd = dict(cmd='help_answer', req=m['req'], x=round(x, 4), y=round(y, 4), by='scripted')
                b = json.dumps(cmd).encode()
                if us: us.sendto(b, dest)
                else:
                    try: urllib.request.urlopen(urllib.request.Request(a.post, b, {'Content-Type': 'application/json'}), timeout=3).read()
                    except OSError as e: print('post failed', e, flush=True)
                print('answered req %s cell %s at %.4f %.4f' % (m['req'], m['cell'], x, y), flush=True)
            time.sleep(0.05); continue
        try: m = json.loads(line)
        except ValueError: continue
        if m.get('src') == 'cell' and m.get('k') == 'help' and 'frame' in m:
            pending.append((time.time() + a.delay, m))


if __name__ == '__main__':
    main()
