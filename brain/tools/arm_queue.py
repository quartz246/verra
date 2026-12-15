#!/usr/bin/env python3
"""arm_queue.py telemetry.jsonl floor.map [arm] [t0_s] [dur_s] - queue at one arm's bin dock from `brain robots`.

Queue length = robots standing on the arm's bin dock or on its lane cells (up to 5 cells in front of the dock),
counted on every full `brain robots` set (all parts share one "t").
Wait per tote = time a robot spends on the lane cells before it reaches the dock.
Picks = successful cell pick events of that arm in the window. Times use the telemetry clock "t" (seconds from
the first record in the file).
"""
import json, sys, collections

tel, mp = sys.argv[1], sys.argv[2]
arm = int(sys.argv[3]) if len(sys.argv) > 3 else 4
t0s = float(sys.argv[4]) if len(sys.argv) > 4 else 0
dur = float(sys.argv[5]) if len(sys.argv) > 5 else 300
CELL = 0.75
txt = open(mp).read()
W = H = 0; dock = None
for l in txt.split('\n'):
    if l.startswith('size '): W, H = int(l.split()[1]), int(l.split()[2])
    if l.startswith('cell %d ' % arm): p = l.split(); dock = (int(p[3]), int(p[4]))
rows = txt.split('\ngrid\n')[1].split('\n')[:H]
flip = rows[dock[1]][dock[0]] != 'C'
def at(x, y): return rows[H - 1 - y][x] if flip else rows[y][x]
assert at(*dock) == 'C', 'bin dock not found'
up, down = ('v', '^') if flip else ('^', 'v')
lane = []; x, y = dock
for _ in range(5):
    for dx, dy, arrow in ((-1, 0, '>'), (1, 0, '<'), (0, -1, up), (0, 1, down)):
        c = at(x + dx, y + dy)
        if c == arrow:
            x, y = x + dx, y + dy; lane.append((x, y)); break
    else:
        break
laneset = set(lane); qcells = laneset | {dock}
frames = collections.OrderedDict(); picks = []; tfirst = None
for l in open(tel):
    if '"k":"robots"' not in l and ('"k":"pick"' not in l):
        continue
    try: d = json.loads(l)
    except Exception: continue
    t = d.get('rx', d['t']) / 1e9
    if d['k'] == 'robots' and d.get('src') == 'brain':
        if tfirst is None: tfirst = t
        frames.setdefault(d.get('rx', d['t']) // 50000000, []).extend(d['r'])
    elif d['k'] == 'pick' and d.get('cell') == arm and d.get('ok'):
        picks.append(t)
hist = collections.Counter(); inlane = {}; waits = []
for tk, rs in frames.items():
    t = tk * 0.05; rel = t - tfirst
    if rel < t0s or rel > t0s + dur: continue
    cnt = 0
    for rr in rs:
        rid = rr[0]; c = (int(rr[1] / CELL), int(rr[2] / CELL))
        if c in qcells: cnt += 1
        if c in laneset: inlane.setdefault(rid, t)
        elif rid in inlane:
            if c == dock: waits.append(t - inlane[rid])
            del inlane[rid]
    hist[cnt] += 1
np_ = sum(1 for t in picks if t0s <= t - tfirst <= t0s + dur)
tot = sum(hist.values()) or 1
print('arm %d, bin dock %s, lane %s, window %.0f-%.0f s, %d samples' % (arm, dock, lane, t0s, t0s + dur, tot))
print('queue (robots on dock + lane): ' + ', '.join('%d: %.0f%%' % (k, 100.0 * v / tot) for k, v in sorted(hist.items())))
if waits:
    w = sorted(waits)
    print('wait on the lane before the dock: n %d, mean %.1f s, median %.1f s, max %.1f s' % (len(w), sum(w) / len(w), w[len(w) // 2], w[-1]))
else:
    print('wait on the lane before the dock: no robot waited on the lane')
print('picks at arm %d: %d (%.1f/min)' % (arm, np_, np_ / (dur / 60.0)))
