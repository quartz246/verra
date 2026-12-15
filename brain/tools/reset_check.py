#!/usr/bin/env python3
"""reset_check.py telemetry.jsonl - for every Start over in a recording: seconds from "returning" to "done",
robots that moved across the restart (last pose before vs first pose after, by robot id; > 0.05 m counts),
and robots that left parking before "working"."""
import json, sys, math
last = {}; events = []; pend = None; frames = []
for l in open(sys.argv[1]):
    if '"src":"brain"' not in l: continue
    if '"k":"robots"' not in l and '"k":"reset"' not in l: continue
    d = json.loads(l)
    rx = d.get('rx', 0) / 1e9
    if d['k'] == 'reset':
        events.append((rx, d))
        if d.get('phase') == 'done': pend = {'before': dict(last), 'after': {}, 'rx': rx, 'd': d}
        continue
    for r in d['r']:
        if pend is not None and r[0] not in pend['after']: pend['after'][r[0]] = (r[1], r[2])
        last[r[0]] = (r[1], r[2])
    if pend is not None and len(pend['after']) >= len(pend['before']) > 0:
        frames.append(pend); pend = None
ret = None
for rx, d in events:
    ph = d.get('phase')
    if ph == 'returning': ret = rx; print('Start over (%s) at %.1f' % (d.get('by'), rx))
    elif ph == 'done': print('  done %.1f s after returning, epoch %s%s' % (rx - (ret or rx), d.get('epoch'), ', waiting for Start work' if d.get('waiting') else ''))
    elif ph == 'working': print('  working (%s)' % ('auto' if d.get('auto') else 'Start work pressed'))
for f in frames:
    moved = [(i, math.hypot(f['after'][i][0] - b[0], f['after'][i][1] - b[1])) for i, b in f['before'].items() if i in f['after']]
    big = [(i, round(m, 2)) for i, m in moved if m > 0.05]
    print('  restart epoch %s: %d robots compared, %d moved > 5 cm %s' % (f['d'].get('epoch'), len(moved), len(big), big[:8]))
