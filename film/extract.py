#!/usr/bin/env python3
"""extract.py <run dir> <out.json> [t0_s] [dur_s] - turn a run's telemetry into film data at 30 fps.
Everything is ordered by the hub's receive clock (rx). Nothing is invented: robots are interpolated between their
10 Hz reports, arms are the 30 Hz joint reports, totes and items are the reported states and events."""
import json, sys, math, bisect, collections
run, out = sys.argv[1], sys.argv[2]
T0 = float(sys.argv[3]) if len(sys.argv) > 3 else 0.0
DUR = float(sys.argv[4]) if len(sys.argv) > 4 else 1e9
FPS = 30
L = []
for l in open(run + "/telemetry.jsonl"):
    try: d = json.loads(l)
    except ValueError: continue
    if "rx" in d: L.append(d)
L.sort(key=lambda d: d["rx"])
# keep only the last floor in this folder: everything after the last change of (scenario, size, target)
sig = None; cut = 0
for i, d in enumerate(L):
    if d.get("k") == "map" and d.get("part", 0) == 0 and "w" in d:
        g = (d.get("scenario"), d["w"], d["h"], d.get("target"), d.get("seed"))
        if g != sig: sig = g; cut = i
L = L[cut:]
rx0 = L[0]["rx"]
def ts(d): return (d["rx"] - rx0) / 1e9
# ---- static: map (last complete), zones, skus
maps = collections.defaultdict(dict); meta = {}; zones = []; skus = {}; world = {}
for d in L:
    k = d.get("k")
    if k == "map":
        if d.get("part", 0) == 0: meta = {x: d[x] for x in d if x not in ("rows", "t", "rx", "src", "k")}
        if d.get("rows"): maps[d["t"]][d.get("row0", d.get("part", 0))] = d["rows"]
    elif k == "zones": zones = d["zones"]
    elif k == "skus":
        skus = {s["sku"]: s for s in d["skus"]}; world = {x: d[x] for x in ("tote", "order_tote", "zfloor") if x in d}
rows = []
if maps:
    best = max(maps.values(), key=lambda m: sum(len(v) for v in m.values()))
    for r0 in sorted(best): rows += best[r0]
# ---- window
t1 = T0 + DUR
W = [d for d in L if T0 <= ts(d) <= t1]
nfr = int((min(t1, ts(L[-1])) - T0) * FPS)
# ---- robots: interpolate
rob = collections.defaultdict(list)       # id -> [(t,x,y,h,state,tote)]
for d in L:
    if d.get("k") == "robots":
        for r in d["r"]: rob[r[0]].append((ts(d), r[1], r[2], r[3], r[4], r[5]))
def robot_at(samples, t):
    i = bisect.bisect_right([s[0] for s in samples], t) if False else None
    return None
frames_rob = {}
for rid, s in rob.items():
    tt = [x[0] for x in s]; arr = []
    for f in range(nfr):
        t = T0 + f / FPS; i = bisect.bisect_right(tt, t)
        if i == 0: a = b = s[0]
        elif i >= len(s): a = b = s[-1]
        else: a, b = s[i - 1], s[i]
        u = 0 if b[0] == a[0] else min(1, max(0, (t - a[0]) / (b[0] - a[0])))
        if b[0] - a[0] > 2.0: u = 0                              # a gap (restart): hold
        dh = (b[3] - a[3] + math.pi) % (2 * math.pi) - math.pi
        arr.append([round(a[1] + (b[1] - a[1]) * u, 3), round(a[2] + (b[2] - a[2]) * u, 3), round(a[3] + dh * u, 3), a[4], a[5]])
    frames_rob[rid] = arr
# ---- arms: nearest earlier joints sample per frame
arms = collections.defaultdict(list)
for d in L:
    if d.get("k") == "joints": arms[d["cell"]].append((ts(d), d["q"], d.get("grip", 0), d.get("eff", "suction")))
frames_arm = {}
for c, s in arms.items():
    tt = [x[0] for x in s]; arr = []
    for f in range(nfr):
        t = T0 + f / FPS; i = bisect.bisect_right(tt, t)
        if i == 0: a = b = s[0]
        elif i >= len(s): a = b = s[-1]
        else: a, b = s[i - 1], s[i]
        u = 0 if b[0] == a[0] or b[0] - a[0] > 0.2 else (t - a[0]) / (b[0] - a[0])
        q = [a[1][j] + (b[1][j] - a[1][j]) * u for j in range(4)]
        arr.append([[round(v, 4) for v in q], a[2], a[3]])
    frames_arm[c] = arr
# ---- totes: state at window start + changes inside it
tote = {}; tote_ev = []
for d in L:
    if d.get("k") == "totes":
        for t_ in d["totes"]:
            cur = t_[1:5]
            if ts(d) < T0: tote[t_[0]] = cur
            elif ts(d) <= t1 and tote.get(t_[0]) != cur:
                tote_ev.append([int((ts(d) - T0) * FPS), t_[0]] + cur); tote[t_[0]] = cur
tote0 = {}
for d in L:
    if d.get("k") == "totes" and ts(d) < T0:
        for t_ in d["totes"]: tote0[t_[0]] = t_[1:5]
if not tote0:                                                   # window starts at the run start
    for d in L:
        if d.get("k") == "totes" and d.get("full"):
            for t_ in d["totes"]: tote0.setdefault(t_[0], t_[1:5])
            if ts(d) > T0 + 6: break
# ---- items and events
bins = []; ev = []
for d in W:
    k = d.get("k"); f = int((ts(d) - T0) * FPS)
    if k == "bin": bins.append([f, d["tote"], d.get("sku"), d["items"]])
    elif k in ("attach", "release", "miss", "pick", "tool", "nudge", "order", "trace", "robot_down", "robot_up", "load", "skill", "start", "gate", "deploy", "rollback", "adapt", "person"):
        e = {x: d[x] for x in d if x not in ("t", "rx")}; e["f"] = f; ev.append(e)
bins0 = {}
for d in L:
    if d.get("k") == "bin" and ts(d) < T0: bins0[d["tote"]] = [d.get("sku"), d["items"]]
metric = [[int((ts(d) - T0) * FPS)] + [d.get(x) for x in ("lines_done", "orders_done", "robots_alive", "collisions", "exceptions", "lines_per_hour")] for d in W if d.get("k") == "metric"]
procs = [d for d in W if d.get("k") == "procs"][-2:]
json.dump(dict(fps=FPS, frames=nfr, t0=T0, meta=meta, rows=rows, zones=zones, skus=skus, world=world, robots=frames_rob, arms=frames_arm,
               tote0=tote0, tote_ev=tote_ev, bins0=bins0, bins=bins, events=ev, metric=metric, procs=procs), open(out, "w"))
print("frames", nfr, "robots", len(frames_rob), "arms", len(frames_arm), "rows", len(rows), "totes", len(tote0), "tote changes", len(tote_ev), "bin updates", len(bins), "events", len(ev))
