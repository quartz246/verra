#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gen_telemetry.py - SYNTHETIC Verra telemetry for building the hub and the page without the brain and cells.

    python3 -I hub/tools/gen_telemetry.py [--hub 127.0.0.1:9610] [--cmd-port 9611] [--robots 24] [--run-dir DIR]

Emits every kind in CONTRACT.md (v1.2) at contract rates: brain map/robots/totes/order/metric/robot_down/robot_up/
person/help_answer, cell joints/vision/pick/help/loop, world bin/attach/release/skus. Listens for the brain's
commands (order, rate, kill, help_answer, person, pause) on 127.0.0.1:<cmd-port> so the page's controls close the loop.
Every number it sends is MADE UP (random timings, no real control loop): its map says "synthetic": true and the page
shows a SYNTHETIC banner. Never cut film or quote numbers from a run fed by this tool.
Help frames (.f32 height maps) are written to <run-dir>/frames/ (default: ../runs/current, the hub's run folder).
"""
import argparse, array, json, math, os, random, socket, time
from collections import deque

HERE = os.path.dirname(os.path.realpath(__file__))
ap = argparse.ArgumentParser()
ap.add_argument("--hub", default="127.0.0.1:9610")
ap.add_argument("--cmd-port", type=int, default=9611)
ap.add_argument("--robots", type=int, default=24)
ap.add_argument("--run-dir", default=os.environ.get("VERRA_RUN", os.path.join(HERE, "..", "..", "runs", "current")))
ap.add_argument("--orders-per-min", type=float, default=10.0)
ap.add_argument("--p-l1", type=float, default=0.80)
ap.add_argument("--p-l2", type=float, default=0.55)
ap.add_argument("--seconds", type=float, default=0, help="stop after this many seconds (0 = forever)")
ap.add_argument("--seed", type=int, default=7)
ap.add_argument("--scenario", default="ecommerce", choices=["ecommerce", "car_factory", "dense"])
ap.add_argument("--specs", default="{}", help="JSON specs (v1.3), clamped like the brain does")
A = ap.parse_args()
random.seed(A.seed)
RANGES = {"robot_speed": (0.5, 3.0, 1.5), "robot_accel": (0.3, 2.0, 1.0), "arm_speed": (0.5, 2.5, 1.8),
          "stop_radius": (1.0, 3.0, 1.5), "orders_per_min": (0, 600, A.orders_per_min), "help_timeout": (5, 60, 20),
          "cells": (1, 8, 6 if A.scenario == "dense" else 3)}
_in = json.loads(A.specs)
SPEC = {k: min(hi, max(lo, float(_in.get(k, d)))) for k, (lo, hi, d) in RANGES.items()}
SPEC["grasp"] = _in.get("grasp", "rule") if _in.get("grasp") in ("rule", "net") else "rule"
SPEC["human_assist"] = bool(_in.get("human_assist", False))      # v1.5: off by default, the floor is fully automated
A.orders_per_min = SPEC["orders_per_min"]
A.robots = min(200, max(4, A.robots))
ARM_T = 1.8 / SPEC["arm_speed"]                   # move durations scale with arm speed

HUB = (A.hub.rsplit(":", 1)[0], int(A.hub.rsplit(":", 1)[1]))
TX = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
RX = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
RX.bind(("127.0.0.1", A.cmd_port)); RX.setblocking(False)
H0, L1, L2, L3 = 0.55, 0.80, 0.70, 0.22          # verra.h VR_ARM_*
CM = 0.5
HZ = 30
SKUS_EC = ["mug", "soap", "can", "pouch", "box-s", "box-m", "bottle", "tube", "sock-pack", "battery", "cable", "toy",
        "jar", "spray", "brush", "book", "tape", "glove", "lamp", "filter", "cup", "candle", "clip", "tin"]
SKUS_CAR = ["bracket", "bolt-box", "sensor", "hose-coil", "brake-pad", "casting", "clip-bag", "gasket"] * 3
SKUS = SKUS_CAR if A.scenario == "car_factory" else SKUS_EC
SHAPES = ["cyl", "box", "cyl", "pouch", "box", "box", "cyl", "cyl", "pouch", "box", "pouch", "box",
          "cyl", "cyl", "box", "box", "cyl", "pouch", "box", "cyl", "cyl", "cyl", "box", "cyl"]
SIZES = {"cyl": (0.08, 0.08, 0.11), "box": (0.12, 0.08, 0.06), "pouch": (0.14, 0.10, 0.03)}
sent = 0


def now_ns():
    return time.monotonic_ns()


def send(src, k, **kw):
    global sent
    m = {"t": kw.pop("_t", now_ns()), "src": src, "k": k}; m.update(kw)
    b = json.dumps(m, separators=(",", ":")).encode()
    assert len(b) <= 1300, (k, len(b))
    TX.sendto(b, HUB); sent += 1


# ---------------------------------------------------------------- the floor (rows[0] = y 0..0.5, v1.2)
W, Hh = 64, 40
g = [["." for _ in range(W)] for _ in range(Hh)]
for i in range(W):
    g[0][i] = g[Hh - 1][i] = "W"
for j in range(Hh):
    g[j][0] = g[j][W - 1] = "W"
racks = []
for j in range(4, 36):
    if (j - 4) % (4 if A.scenario == "dense" else 5) in (1, 2):   # two rack rows, then 3 aisle rows (dense: 2)
        for i in range(3, 41):
            if (i - 3) % 13 not in (11, 12):
                g[j][i] = "#"; racks.append((i, j))
for j in range(2, 38):
    g[j][44] = "H"
CELLS = []
NCELLS = int(SPEC["cells"]); SPEC["cells"] = NCELLS
for c, j in enumerate([round(4 + (32 / NCELLS) * (k + 0.5)) for k in range(NCELLS)]):   # v1.7: 1..8 cells down the right side
    base = (52, j); binc = (50, j); orderc = (54, j)
    g[j][50] = "C"; g[j][54] = "O"; g[j][52] = "W"
    CELLS.append({"id": c, "bin": binc, "order": orderc, "base": base})
g[37][58] = "M"; MANUAL = (58, 37)
g[2][58] = "X"; OUTBOUND = (58, 2)
CHARGERS = []
for i in range(3, 3 + max(8, A.robots // 2)):
    if i < 40:
        g[1][i] = "K"; CHARGERS.append((i, 1))
ROWS = ["".join(r) for r in g]


def ctr(c):
    return ((c[0] + 0.5) * CM, (c[1] + 0.5) * CM)


def passable(i, j):
    return 0 <= i < W and 0 <= j < Hh and g[j][i] in ".HCOMXK"


def bfs(a, b):
    if a == b:
        return [a]
    prev = {a: None}; dq = deque([a])
    while dq:
        p = dq.popleft()
        if p == b:
            break
        for d in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            q = (p[0] + d[0], p[1] + d[1])
            if q not in prev and passable(*q):
                prev[q] = p; dq.append(q)
    if b not in prev:
        return [a]
    path = [b]
    while path[-1] != a:
        path.append(prev[path[-1]])
    return path[::-1]


def rack_access(rc):
    for d in ((0, -1), (0, 1)):
        q = (rc[0] + d[0], rc[1] + d[1])
        if passable(*q):
            return q
    return None


TOTES = {}                                          # tote -> [x, y, where, sku, home rack]
for n, rc in enumerate(racks):
    t = 1000 + n; x, y = ctr(rc)
    TOTES[t] = [x, y, 0, n % 24, rc]
ORDER_TOTE = {c["id"]: 5000 + c["id"] for c in CELLS}
for c in CELLS:
    x, y = ctr(c["order"]); TOTES[ORDER_TOTE[c["id"]]] = [x, y, 3, -1, None]
ORDER_FILL = {c["id"]: 0 for c in CELLS}
next_order_tote = 5000 + len(CELLS)


def totes_msgs(ids=None):
    ids = list(TOTES) if ids is None else ids
    rows = []
    for t in ids:
        x, y, where, sku, _ = TOTES[t]
        rows.append([t, round(x, 2), round(y, 2), where, sku])
    for i in range(0, len(rows), 20):
        send("brain", "totes", totes=rows[i:i + 20])


def send_map():
    t = now_ns()
    extras = {"cells": [{"id": c["id"], "bin": list(ctr(c["bin"])), "order": list(ctr(c["order"])), "base": list(ctr(c["base"]))}
                        for c in CELLS],
              "manual": list(ctr(MANUAL)), "outbound": list(ctr(OUTBOUND)), "target": "linux", "robots": A.robots,
              "skus": 24, "synthetic": True, "scenario": A.scenario, "seed": A.seed, "specs": SPEC,
              "fixed": {"robot_loop_hz": 100, "arm_loop_hz": 1000, "grid_m": 0.5}}
    chunks = [ROWS[0:1]] + [ROWS[i:i + 14] for i in range(1, Hh, 14)]   # part 0 carries the other keys (up to 8 cells)
    for p, rows in enumerate(chunks):
        kw = {"w": W, "h": Hh, "part": p, "parts": len(chunks), "rows": rows, "_t": t}
        if p == 0:
            kw.update(extras)
        send("brain", "map", **kw)


def send_skus():
    sk = [{"sku": s, "kind": s, "name": SKUS[s], "shape": SHAPES[s]} for s in range(24)]
    for i in range(0, 24, 12):
        send("world", "skus", skus=sk[i:i + 12])


# ---------------------------------------------------------------- robots
class Robot:
    def __init__(self, i):
        self.id = i; self.cell = CHARGERS[i % len(CHARGERS)] if i < len(CHARGERS) else (46 + i % 10, 2 + (i // 10) % 30)
        if not passable(*self.cell):
            self.cell = (46, 2)
        self.x, self.y = ctr(self.cell); self.h = math.pi / 2
        self.state = 0; self.tote = 0; self.path = []; self.job = None; self.wait = 0.0
        self.pid = 4000 + i; self.down_until = 0.0

    def go(self, dest, why=""):
        self.path = bfs(self.cell, dest)[1:]; self.state = 1 if self.path else self.state
        if self.path:                              # v1.8: the plan, for drawing, and the decision in one sentence
            pts = [list(ctr(self.cell))] + [list(ctr(c)) for c in self.path]
            send("brain", "route", robot=self.id, path=pts[:60])
            trace(self.id, "route", "%s: %d cells, %.1f m" % (why or "to (%d,%d)" % dest, len(self.path), len(self.path) * CM), "route_plan")


WATCHED = set()


def trace(robot, ev, why, region):
    send("brain", "trace", robot=robot, ev=ev, why=why[:120], region=region)


def ctrace(cell, task, ev, why, region):
    send("cell", "trace", cell=cell, task=task, ev=ev, why=why[:120], region=region)


ROBOTS = [Robot(i) for i in range(A.robots)]

# ---------------------------------------------------------------- v1.6 engineer agent (SYNTHETIC demo of the telemetry)
HARD = 3 if A.scenario == "car_factory" else 10        # the kind the built-in chooser cannot pick
HARD_KIND = SKUS[HARD].replace("-", "_")
AG = {"skill": "builtin", "stats": [0, 0]}             # stats: picks, exceptions of the hard kind
DEMO_SKILLS = os.path.join(HERE, "demo_skills")
DEMO_SRC = """/* SYNTHETIC DEMO FILE written by hub/tools/gen_telemetry.py to build the page.
 * It is NOT output of the engineer agent and it never ran on a cell. */
#include "verra_skill.h"

/* %s_v%d: pick a %s with the two-finger gripper across its narrowest width. */
int skill_plan(const vr_frame_t *f, const vr_cand_t *c, int n, vr_plan_t *out)
{
    int k = 0;
    for (int i = 0; i < n && k < 6; i++) {
        if (c[i].tool != VR_TOOL_FINGERS) continue;
        float w = vr_width_across(f, c[i].x, c[i].y, c[i].yaw);
        if (w < 0.012f || w > 0.070f) continue;          /* fingers open 12..70 mm */
        out->a[k].tool = VR_TOOL_FINGERS;
        out->a[k].x = c[i].x; out->a[k].y = c[i].y; out->a[k].z = c[i].z - 0.01f;
        out->a[k].yaw = c[i].yaw;
        out->a[k].approach_speed = %s;
        out->a[k].press_mm = 6; out->a[k].dwell_ms = 120; out->a[k].nudge_first = (k == 0);
        k++;
    }
    out->n = k;
    return k;
}
"""


def write_demo_skill(v, speed):
    import hashlib
    os.makedirs(DEMO_SKILLS, exist_ok=True)
    src = DEMO_SRC % (HARD_KIND, v, SKUS[HARD], speed)
    if v == 2:
        src = src.replace("int k = 0;", "int k = 0;\n    for (volatile long spin = 0; spin < 400000000L; spin++) { }   /* deliberately late: fence test */")
    name = "%s_v%d.c" % (HARD_KIND, v)
    with open(os.path.join(DEMO_SKILLS, name), "w") as fh:
        fh.write(src)
    return name[:-2], hashlib.sha256(src.encode()).hexdigest(), src.count("\n")


def agent_step(el):
    """A scripted timeline of the v1.6 kinds: adapt -> start -> 3 gate tries -> deploy; later a bad deploy -> rollback."""
    st = AG.setdefault("step", 0)
    plan = [(45, "adapt"), (47, "start"), (60, "g1"), (78, "g2"), (100, "g3"), (104, "deploy"), (230, "bad"), (238, "rollback")]
    if st >= len(plan) or el < plan[st][0]:
        return
    what = plan[st][1]; AG["step"] = st + 1
    if what == "adapt":
        send("brain", "adapt", kind=HARD_KIND, sku=HARD, reason="exception rate %d of %d picks over the window" % (AG["stats"][1], max(1, AG["stats"][0])),
             exceptions=AG["stats"][1], picks=AG["stats"][0])
    elif what == "start":
        send("agent", "start", job="j1", kind=HARD_KIND)
    elif what == "g1":
        send("agent", "gate", job="j1", **{"try": 1}, **{"pass": False}, why="qcc: error: implicit declaration of 'vr_width'", rate_new=None, rate_old=0.18)
    elif what == "g2":
        send("agent", "gate", job="j1", **{"try": 2}, **{"pass": False}, why="success 0.16 < current 0.18 on gate seeds", rate_new=0.16, rate_old=0.18)
    elif what == "g3":
        send("agent", "gate", job="j1", **{"try": 3}, **{"pass": True}, why="success 0.88 >= 0.18, 0 limit violations, 0 timeouts", rate_new=0.88, rate_old=0.18)
    elif what == "deploy":
        sk, sha, n = write_demo_skill(1, "0.15f")
        send("agent", "deploy", job="j1", skill=sk, version=1, sha256=sha, lines=n)
        AG["skill"] = sk
    elif what == "bad":
        sk, sha, n = write_demo_skill(2, "0.15f")
        send("agent", "deploy", job="op-fence", skill=sk, version=2, sha256=sha, lines=n, by="operator", note="fence test: deliberately late skill")
        AG["skill"] = sk; AG["late"] = 0
    elif what == "rollback":
        send("agent", "rollback", skill=HARD_KIND, version=1, why="3 strikes: plan late (>50 ms) x3; built-in chooser used meanwhile")
        AG["skill"] = HARD_KIND + "_v1"
ORDERS = deque(); order_no = 0; lines_q = deque()
CELL_BUSY = {c["id"]: None for c in CELLS}
M = {"lines_done": 0, "lines_manual": 0, "orders_done": 0, "restarts": 0, "collisions": 0, "layer": [0, 0, 0, 0]}
ORDER_LEFT = {}
T0 = time.monotonic()
PERSON = {"on": False, "x": 0.0, "y": 0.0, "dir": 1}
PAUSED = False
HELP = {}                                          # req -> cell
req_no = 0; task_no = 0; item_no = 1


def new_order(skus=None):
    global order_no
    order_no += 1
    skus = skus or [random.randrange(24) for _ in range(random.randint(1, 4))]
    if random.random() < 0.35 and HARD not in skus:
        skus[0] = HARD
    ORDER_LEFT[order_no] = len(skus)
    for ln, s in enumerate(skus):
        send("brain", "order", ev="new", order=order_no, line=ln, sku=s, robot=-1, cell=-1)
        lines_q.append((order_no, ln, s))


def assign():
    for r in ROBOTS:
        if r.job or r.state == 5 or not lines_q:
            continue
        o, ln, s = lines_q.popleft()
        cands = [t for t, v in TOTES.items() if t < 5000 and v[3] == s and v[2] == 0]
        if not cands:
            lines_q.append((o, ln, s)); continue
        t = random.choice(cands); acc = rack_access(TOTES[t][4])
        if acc is None:
            continue
        c = min(CELLS, key=lambda c: sum(1 for rr in ROBOTS if rr.job and rr.job["cell"] == c["id"]))["id"]
        r.job = {"order": o, "line": ln, "sku": s, "tote": t, "acc": acc, "cell": c, "phase": "to_rack"}
        send("brain", "order", ev="line_assigned", order=o, line=ln, sku=s, robot=r.id, cell=c)
        trace(r.id, "assigned", "line %d of order %d (%s): nearest idle robot, then cell %d" % (ln + 1, o, SKUS[s], c), "assign")
        r.go(acc, "to rack of tote %d" % t)


def step_robot(r, dt, now):
    if r.state == 5:
        if now >= r.down_until:
            r.pid += 1000; r.state = 1 if r.path else (3 if r.job and r.job["phase"] == "at_cell" else 0)
            M["restarts"] += 1
            send("brain", "robot_up", robot=r.id, pid=r.pid)
            trace(r.id, "restart", "new robot process pid %d attached; resuming its task" % r.pid, "restart")
        return
    if PERSON["on"] and math.hypot(r.x - PERSON["x"], r.y - PERSON["y"]) < SPEC["stop_radius"]:
        if r.state != 6:
            trace(r.id, "stop", "person at %.1f m, inside the %.1f m stop radius" % (math.hypot(r.x - PERSON["x"], r.y - PERSON["y"]), SPEC["stop_radius"]), "person_stop")
        r.state = 6; return
    if r.state == 6:
        r.state = 1 if r.path else 0
    if r.wait > 0:
        r.wait -= dt
        if r.wait > 0:
            return
        r.wait = 0
        arrive(r, now, waited=True)
        return
    if r.path:
        r.state = 1
        tx, ty = ctr(r.path[0]); dx, dy = tx - r.x, ty - r.y; d = math.hypot(dx, dy)
        sp = SPEC["robot_speed"] * dt
        if d > 1e-6:
            r.h = math.atan2(dy, dx)
        if d <= sp:
            r.x, r.y = tx, ty; r.cell = r.path.pop(0)
            if not r.path:
                arrive(r, now)
        else:
            r.x += dx / d * sp; r.y += dy / d * sp
        if r.tote:
            TOTES[r.tote][0] = r.id; TOTES[r.tote][1] = 0.0
    elif r.state not in (2, 3):
        r.state = 0


def arrive(r, now, waited=False):
    j = r.job
    if not j:
        r.state = 0; return
    if j["phase"] == "to_rack":
        if not waited:
            r.state = 2; r.wait = 1.2; trace(r.id, "load", "at the rack: lifting tote %d" % j["tote"], "load_unload"); return
        r.tote = j["tote"]; TOTES[r.tote][2] = 1; TOTES[r.tote][0] = r.id; TOTES[r.tote][1] = 0.0
        totes_msgs([r.tote]); j["phase"] = "to_cell"
        r.go(CELLS[j["cell"]]["bin"], "to cell %d bin dock" % j["cell"])
    elif j["phase"] == "to_cell":
        c = j["cell"]
        if CELL_BUSY[c] is not None:
            r.state = 3; r.wait = 0.5; return
        r.state = 3
        x, y = ctr(CELLS[c]["bin"]); TOTES[r.tote][:3] = [x, y, 2]; totes_msgs([r.tote])
        CELL_BUSY[c] = CellTask(c, r, j); j["phase"] = "at_cell"
    elif j["phase"] == "to_rack_back":
        if not waited:
            r.state = 2; r.wait = 1.0; return
        t = r.tote; x, y = ctr(TOTES[t][4]); TOTES[t][:3] = [x, y, 0]; totes_msgs([t])
        r.tote = 0; r.job = None; r.state = 0


# ---------------------------------------------------------------- cells
def ik(x, y, z):
    yaw = math.atan2(y, x); rr = math.hypot(x, y); zz = z + L3 - H0
    d = min(L1 + L2 - 1e-4, math.hypot(rr, zz))
    ce = (d * d - L1 * L1 - L2 * L2) / (2 * L1 * L2); el = -math.acos(max(-1, min(1, ce)))
    sh = math.atan2(zz, rr) - math.atan2(L2 * math.sin(el), L1 + L2 * math.cos(el))
    return [yaw, sh, el, -math.pi / 2 - sh - el]          # cup hangs straight down (verra.h, MODELS.md)


def fk(q):
    rr = L1 * math.cos(q[1]) + L2 * math.cos(q[1] + q[2])
    return [rr * math.cos(q[0]), rr * math.sin(q[0]), H0 + L1 * math.sin(q[1]) + L2 * math.sin(q[1] + q[2]) - L3]


ZTOTE = 0.35                                       # tote floor height at the bin dock (on the robot)


def make_items(tote, sku):
    global item_no
    items = []
    sx, sy, sz = SIZES[SHAPES[sku]]
    for _ in range(random.randint(3, 7)):
        items.append([item_no, sku, round(random.uniform(-0.22, 0.22), 3), round(random.uniform(-0.13, 0.13), 3),
                      round(sz / 2, 3), round(random.uniform(-3.14, 3.14), 2), sx, sy, sz]); item_no += 1
    return items


BINS = {}


def write_frame(cell, tote, rel):
    """Height map of the tote at the bin dock, cell frame, 64 x 48 px at 1 cm. Returns frame info."""
    w, h, res = 64, 48, 0.01
    cx, cy = rel
    x0, y0 = cx - w * res / 2, cy - h * res / 2
    a = array.array("f", [ZTOTE] * (w * h))
    for j in range(h):
        for i in range(w):
            if i < 2 or j < 2 or i >= w - 2 or j >= h - 2:
                a[j * w + i] = ZTOTE + 0.18
    for it in BINS.get(tote, []):
        _, kind, ix, iy, iz, rz, sx, sy, sz = it
        c, s = math.cos(rz), math.sin(rz)
        for j in range(h):
            for i in range(w):
                px = x0 + (i + 0.5) * res - cx - ix; py = y0 + (j + 0.5) * res - cy - iy
                u, v = c * px + s * py, -s * px + c * py
                if SHAPES[kind] == "cyl":
                    inside = u * u + v * v <= (sx / 2) ** 2; top = ZTOTE + sz
                else:
                    inside = abs(u) <= sx / 2 and abs(v) <= sy / 2
                    top = ZTOTE + sz * (1 - 0.5 * (u / (sx / 2)) ** 2) if SHAPES[kind] == "pouch" else ZTOTE + sz
                if inside and top > a[j * w + i]:
                    a[j * w + i] = top
    for k in range(0, w * h, 97):
        if random.random() < 0.3:
            a[k] = float("nan")                    # a few missing returns, as a real 3D camera has
    os.makedirs(os.path.join(A.run_dir, "frames"), exist_ok=True)
    name = "c%d_r%d_%d.f32" % (cell, req_no, int(time.time()))
    with open(os.path.join(A.run_dir, "frames", name), "wb") as f:
        a.tofile(f)
    return {"frame": "frames/" + name, "w": w, "h": h, "x0": round(x0, 4), "y0": round(y0, 4), "res": res,
            "zfloor": ZTOTE, "zmax": ZTOTE + 0.2}


class CellTask:
    def __init__(self, c, robot, job):
        global task_no
        task_no += 1
        self.c = c; self.r = robot; self.job = job; self.task = task_no; self.layer = 1
        cell = CELLS[c]; bx, by = ctr(cell["base"])
        bn = ctr(cell["bin"]); od = ctr(cell["order"])
        self.rel_bin = (bn[0] - bx, bn[1] - by); self.rel_order = (od[0] - bx, od[1] - by)
        t = robot.tote
        BINS[t] = make_items(t, job["sku"]); send("world", "bin", tote=t, items=BINS[t])
        self.q = ik(0.6, 0.0, 0.9); self.plan = []; self.t_state = 0.0; self.stage = "look"; self.wait = 0.6
        self.ticks = 0; self.help_req = None; self.answer = None; self.tool = "suction"; self.nudged = False

    def target_item(self):
        return random.choice(BINS[self.r.tote]) if BINS.get(self.r.tote) else None

    def move(self, xyz, secs):
        q1 = ik(*xyz); n = max(2, int(secs * ARM_T * HZ)); q0 = list(self.q)
        self.plan = [[q0[k] + (q1[k] - q0[k]) * (0.5 - 0.5 * math.cos(math.pi * s / n)) for k in range(4)] for s in range(1, n + 1)]

    def step(self, dt):
        if self.plan:
            self.q = self.plan.pop(0); self.ticks += 33
            send("cell", "joints", cell=self.c, q=[round(v, 4) for v in self.q], grip=1 if self.stage in ("carry", "drop") else 0,
                 tool=[round(v, 3) for v in fk(self.q)])
            return
        if self.wait > 0:
            self.wait -= dt; return
        st = self.stage
        bx, by = self.rel_bin
        if st == "look":
            it = self.target_item()
            if it is None:
                return self.finish(False)
            self.item = it
            meth = SPEC["grasp"]
            self.gx, self.gy = bx + it[2] + random.gauss(0, 0.01), by + it[3] + random.gauss(0, 0.01)
            ctrace(self.c, self.task, "chosen", "%s grasp on %s, score %.2f (layer %d)" % (meth, SKUS[it[1]], 0.5 + random.random() * 0.45, self.layer), "grasp_choose")
            send("cell", "vision", cell=self.c, task=self.task, method=meth, x=round(self.gx, 3), y=round(self.gy, 3),
                 z=round(ZTOTE + it[8], 3), score=round(random.uniform(0.4, 0.95), 2), ms=round(random.uniform(4, 18), 1), layer=self.layer)
            self.move((self.gx, self.gy, ZTOTE + 0.4), 0.9); self.stage = "descend"
        elif st == "descend":
            self.move((self.gx, self.gy, ZTOTE + self.item[8] + 0.01), 0.5); self.stage = "grasp"
        elif st == "grasp":
            p = A.p_l1 if self.layer == 1 else A.p_l2 if self.layer == 2 else 0.7 if self.layer == 3 else 0.6
            if self.job["sku"] == HARD:
                p = 0.9 if AG["skill"].endswith("_v1") else 0.1
            ok = random.random() < p
            if self.help_req is not None:
                ok = self.answer is not None and any(math.hypot(self.answer[0] - (bx + i2[2]), self.answer[1] - (by + i2[3])) < 0.05
                                                     for i2 in BINS.get(self.r.tote, []))
            ctrace(self.c, self.task, "try", ("held" if ok else "missed") + " with %s at layer %d" % (self.tool, self.layer), "pick_try")
            if ok:
                send("world", "attach", cell=self.c, item=self.item[0], tote=self.r.tote, slot=ORDER_FILL[self.c])
                BINS[self.r.tote] = [i2 for i2 in BINS[self.r.tote] if i2[0] != self.item[0]]
                send("world", "bin", tote=self.r.tote, items=BINS[self.r.tote])
                self.move((self.gx, self.gy, ZTOTE + 0.45), 0.5); self.stage = "carry"
            else:
                self.move((self.gx, self.gy, ZTOTE + 0.4), 0.4)
                send("world", "miss", cell=self.c, task=self.task, reason=random.choice(["no seal", "slipped", "item moved"]))
                if self.layer == 1:
                    self.layer = 2; self.stage = "look"
                elif self.layer == 2:                    # v1.5 L3: tool change to the two-finger gripper
                    self.layer = 3; self.tool = "fingers"; self.wait = 1.2; self.stage = "look"
                    ctrace(self.c, self.task, "tool", "two suction tries missed: changing to the finger gripper", "tool_change")
                elif self.layer == 3 and not self.nudged:  # L4: nudge the tote, new frame, start again (once)
                    self.layer = 4; self.nudged = True; self.tool = "suction"; self.wait = 1.0; self.stage = "look"
                    ctrace(self.c, self.task, "nudge", "fingers missed too: nudging the tote, new frame, start again", "nudge")
                elif SPEC["human_assist"] and self.help_req is None:
                    self.ask_help()
                else:
                    ctrace(self.c, self.task, "exception", "every layer failed: tote goes to the exception shelf", "ladder")
                    self.finish(False)
        elif st == "carry":
            ox, oy = self.rel_order
            self.move((ox, oy, ZTOTE + 0.35), 1.1); self.stage = "drop"
        elif st == "drop":
            ot = ORDER_TOTE[self.c]
            send("world", "release", cell=self.c, item=self.item[0], tote=ot, slot=ORDER_FILL[self.c])
            items = BINS.setdefault(ot, [])
            it = list(self.item); it[2] = round(-0.2 + 0.2 * (ORDER_FILL[self.c] % 3), 3); it[3] = -0.08 if ORDER_FILL[self.c] < 3 else 0.08
            items.append(it); send("world", "bin", tote=ot, items=items)
            self.move((0.6, 0.0, 0.9), 0.8); self.stage = "done"
        elif st == "done":
            self.finish(True)
        elif st == "help":
            if self.answer is not None:
                self.gx, self.gy = self.answer
                self.move((self.gx, self.gy, ZTOTE + 0.12), 0.8); self.stage = "grasp"
                near = [i2 for i2 in BINS.get(self.r.tote, []) if math.hypot(self.gx - (bx + i2[2]), self.gy - (by + i2[3])) < 0.05]
                if near:
                    self.item = near[0]
            elif time.monotonic() - self.help_t > SPEC["help_timeout"]:
                send("cell", "help", cell=self.c, req=self.help_req, resolved="timeout")
                HELP.pop(self.help_req, None)
                self.layer = 4; self.finish(False)

    def ask_help(self):
        global req_no
        req_no += 1; self.layer = 3; self.help_req = req_no; HELP[req_no] = self; self.help_t = time.monotonic()
        info = write_frame(self.c, self.r.tote, self.rel_bin)
        send("cell", "help", cell=self.c, req=req_no, task=self.task, **info)
        self.stage = "help"; self.layer = 4

    def finish(self, ok):
        global next_order_tote
        j = self.job
        sk = AG["skill"] if j["sku"] == HARD else "builtin"
        send("cell", "pick", cell=self.c, task=self.task, ok=bool(ok), layer=self.layer, item=self.item[0] if ok else -1, tool=self.tool, skill=sk)
        if j["sku"] == HARD:
            AG["stats"][0] += 1; AG["stats"][1] += 0 if ok else 1
        send("cell", "loop", cell=self.c, ticks=self.ticks, late_us_p50=random.randint(2, 9), late_us_p99=random.randint(15, 60),
             late_us_max=random.randint(60, 240), missed=0)
        M["layer"][self.layer - 1] += 1
        o = j["order"]
        if ok:
            M["lines_done"] += 1; ev = "line_done"
            ORDER_FILL[self.c] += 1
        else:
            M["lines_manual"] += 1; ev = "line_exception"
        send("brain", "order", ev=ev, order=o, line=j["line"], sku=j["sku"], robot=self.r.id, cell=self.c)
        ORDER_LEFT[o] -= 1
        if ORDER_LEFT[o] <= 0:
            M["orders_done"] += 1; send("brain", "order", ev="done", order=o, line=-1, sku=-1, robot=-1, cell=-1)
        if ORDER_FILL[self.c] >= 6:                # full order tote -> outbound, a fresh one arrives
            old = ORDER_TOTE[self.c]; x, y = ctr(OUTBOUND); TOTES[old][:3] = [x, y, 5]
            ORDER_TOTE[self.c] = next_order_tote; x, y = ctr(CELLS[self.c]["order"])
            TOTES[next_order_tote] = [x, y, 3, -1, None]; next_order_tote += 1; ORDER_FILL[self.c] = 0
            BINS.pop(old, None); totes_msgs([old, ORDER_TOTE[self.c]])
        CELL_BUSY[self.c] = None
        TOTES[self.r.tote][2] = 1; TOTES[self.r.tote][0] = self.r.id; TOTES[self.r.tote][1] = 0.0; totes_msgs([self.r.tote])
        j["phase"] = "to_rack_back"; self.r.state = 1; self.r.go(j["acc"], "return tote %d to its rack" % self.r.tote)


# ---------------------------------------------------------------- commands from the hub
def handle_cmds():
    global PAUSED
    rate = A.orders_per_min
    while True:
        try:
            data, _ = RX.recvfrom(2048)
        except BlockingIOError:
            return
        try:
            c = json.loads(data)
        except ValueError:
            continue
        k = c.get("cmd")
        if k == "order" and isinstance(c.get("lines"), list):
            new_order([int(s) % 24 for s in c["lines"][:6]])
        elif k == "rate":
            A.orders_per_min = float(c.get("orders_per_min", rate))
        elif k == "kill" and isinstance(c.get("robot"), int) and 0 <= c["robot"] < len(ROBOTS):
            r = ROBOTS[c["robot"]]
            if r.state != 5:
                r.state = 5; r.down_until = time.monotonic() + random.uniform(1.5, 3.0)
                send("brain", "robot_down", robot=r.id, pid=r.pid)
                trace(r.id, "down", "disconnect pulse from pid %d; restarting the robot process" % r.pid, "restart")
        elif k == "help_answer" and c.get("req") in HELP:
            ct = HELP.pop(c["req"])
            ct.answer = (float(c["x"]), float(c["y"]))
            by = c.get("by", "human")
            send("brain", "help_answer", req=c["req"], by=by)
            send("cell", "help", cell=ct.c, req=c["req"], resolved="answered")
        elif k == "person":
            if c.get("on"):
                wx = 44
                ty = c.get("y") if isinstance(c.get("y"), (int, float)) else 1.5
                PERSON.update(on=True, x=(wx + 0.5) * CM, y=min(max(ty, 1.25), 18.75))
            else:
                PERSON["on"] = False
        elif k == "watch":
            key = ("r", c["robot"]) if isinstance(c.get("robot"), int) else ("c", c["cell"]) if isinstance(c.get("cell"), int) else None
            if key:
                (WATCHED.add if c.get("on", True) else WATCHED.discard)(key)
        elif k == "pause":
            PAUSED = bool(c.get("on"))
        elif k == "scenario":                      # restart this generator with the new floor (the brain would restart its run)
            import sys
            args = [sys.executable, "-I", os.path.realpath(__file__), "--hub", A.hub, "--cmd-port", str(A.cmd_port),
                    "--run-dir", A.run_dir, "--scenario", str(c.get("name", "ecommerce")), "--robots", str(int(c.get("robots", A.robots))),
                    "--seed", str(int(c.get("seed", A.seed))), "--specs", json.dumps(c.get("specs") or {})]
            print("gen_telemetry: scenario", c, flush=True)
            RX.close(); TX.close()
            time.sleep(0.3)                        # let the hub open the new run folder first
            os.execv(sys.executable, args)


def main():
    print("gen_telemetry: SYNTHETIC data -> %s:%d, commands on 127.0.0.1:%d, frames in %s" % (HUB[0], HUB[1], A.cmd_port, A.run_dir), flush=True)
    tick = 0; dt = 1.0 / HZ; nxt = time.monotonic(); last_order = time.monotonic()
    send_map(); send_skus()
    for _ in range(6):
        new_order()
    while True:
        now = time.monotonic()
        if A.seconds and now - T0 > A.seconds:
            break
        handle_cmds()
        if tick % (5 * HZ) == 0:
            send_map(); send_skus(); totes_msgs()
        agent_step(now - T0)
        if not PAUSED:
            if A.orders_per_min > 0 and now - last_order > 60.0 / A.orders_per_min:
                new_order(); last_order = now
            assign()
            for r in ROBOTS:
                step_robot(r, dt, now)
            for c, ct in list(CELL_BUSY.items()):
                if ct:
                    ct.step(dt)
            if PERSON["on"]:
                PERSON["y"] += PERSON["dir"] * 1.2 * dt
                if PERSON["y"] > 18.75 or PERSON["y"] < 1.25:
                    PERSON["dir"] *= -1
        if tick % 3 == 0:
            rows = [[r.id, round(r.x, 3), round(r.y, 3), round(r.h, 3), r.state, r.tote] for r in ROBOTS]
            for i in range(0, len(rows), 20):
                send("brain", "robots", r=rows[i:i + 20])
        if tick % 3 == 0:                          # v1.8 watch: the (simulated) structs, 10 Hz, only while watched
            for kind, i in list(WATCHED):
                if kind == "r" and i < len(ROBOTS):
                    r = ROBOTS[i]; tx, ty = ctr(r.path[0]) if r.path else (r.x, r.y); lu = random.randint(3, 60)
                    send("brain", "watch", robot=i, late_us=lu, msgs=tick * 100 // 3,
                         status={"magic": "VRR1", "id": i, "seq": tick, "x": round(r.x, 3), "y": round(r.y, 3), "heading": round(r.h, 3),
                                 "state": r.state, "tote": r.tote, "t_ns": now_ns(), "late_us": lu},
                         cmd={"magic": "VRB1", "action": r.state, "fx": round(r.x, 2), "fy": round(r.y, 2), "tx": round(tx, 2), "ty": round(ty, 2),
                              "seg_start_ns": now_ns(), "seg_dur_ns": 333000000, "tote": r.tote, "quit": 0})
                elif kind == "c" and i in CELL_BUSY:
                    ct = CELL_BUSY[i]
                    send("cell", "watch", cell=i, status={"magic": "VRC1", "cell": i, "state": 1 if ct else 0, "task": ct.task if ct else 0,
                                                          "layer": ct.layer if ct else 0, "help_req": 0},
                         cmd={"magic": "VRB1", "action": 1 if ct else 0, "task": ct.task if ct else 0}, loop={"late_us_p50": random.randint(2, 9), "late_us_p99": random.randint(15, 60), "late_us_max": random.randint(60, 240)})
        if PERSON["on"] and tick % 6 == 0:
            send("brain", "person", x=round(PERSON["x"], 3), y=round(PERSON["y"], 3))
        if tick % HZ == 0:
            el_h = max(1e-6, (now - T0) / 3600)
            send("brain", "metric", lines_done=M["lines_done"], lines_manual=M["lines_manual"],
                 lines_per_hour=round(M["lines_done"] / el_h, 1), orders_done=M["orders_done"],
                 robots_alive=sum(1 for r in ROBOTS if r.state != 5), restarts=M["restarts"], collisions=M["collisions"],
                 help_open=len(HELP), layer=list(M["layer"]), exceptions=M["lines_manual"], sim_speed=1.0, synthetic=True,
                 robot_speed=SPEC["robot_speed"], arm_speed=SPEC["arm_speed"], robots=A.robots)
        tick += 1; nxt += dt
        time.sleep(max(0.0, nxt - time.monotonic()))
    print("gen_telemetry: sent %d datagrams" % sent)


if __name__ == "__main__":
    main()
