#!/usr/bin/env python3
"""visits.py telemetry.jsonl [t0_s] [dur_s] [sim_speed] - tote visits at the arms, from `brain order` line_done events.

A visit = consecutive line_done events at one arm by the same robot (the same tote standing at the bin dock).
Per arm: visits, picks per visit (mean, max), longest stay (first to last pick of a visit, in sim seconds).
Also: lines per minute, and order cycle p50/p95 from `brain order` shipped events (cycle_s, sim seconds).
Times: telemetry clock "t", relative to the first brain record; window [t0, t0+dur] in real seconds.
"""
import json, sys, collections
tel = sys.argv[1]
t0s = float(sys.argv[2]) if len(sys.argv) > 2 else 0
dur = float(sys.argv[3]) if len(sys.argv) > 3 else 1e9
speed = float(sys.argv[4]) if len(sys.argv) > 4 else 1.0
first = None; done = collections.defaultdict(list); cycles = []; nlines = 0; tlast = 0
for l in open(tel):
    if '"src":"brain"' not in l: continue
    if '"k":"order"' not in l:
        if first is None and '"t":' in l:
            try: first = json.loads(l)['t'] / 1e9
            except Exception: pass
        continue
    d = json.loads(l); t = d['t'] / 1e9
    if first is None: first = t
    rel = t - first
    if rel < t0s or rel > t0s + dur: continue
    tlast = max(tlast, rel)
    if d.get('ev') == 'line_done':
        done[d['cell']].append((t, d['robot'])); nlines += 1
    elif d.get('ev') == 'shipped' and 'cycle_s' in d:
        cycles.append(d['cycle_s'])
span = (min(dur, tlast - t0s) if tlast > t0s else 1) / 60.0
print('window %.0f-%.0f s (%.1f min real, sim speed %.1f): %d lines = %.1f lines/min real (%.1f per sim min)' % (t0s, t0s + span * 60, span, speed, nlines, nlines / span, nlines / span / speed))
print('arm | visits | picks/visit mean | max | longest stay s (sim)')
for arm in sorted(done):
    ev = done[arm]; vis = []
    for t, r in ev:
        if vis and vis[-1][0] == r: vis[-1][1] += 1; vis[-1][3] = t
        else: vis.append([r, 1, t, t])
    pk = [v[1] for v in vis]; st = [(v[3] - v[2]) * speed for v in vis]
    print('%3d | %6d | %16.1f | %3d | %6.0f' % (arm, len(vis), sum(pk) / len(pk), max(pk), max(st)))
if cycles:
    c = sorted(cycles)
    print('order cycle (sim s): n %d, p50 %.0f, p95 %.0f, max %.0f' % (len(c), c[len(c) // 2], c[int(0.95 * (len(c) - 1))], c[-1]))
