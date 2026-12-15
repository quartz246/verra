#!/usr/bin/env python3
# summarize.py RUN_DIR - per-layer counts, success, miss reasons (world), loop lateness, from telemetry.jsonl
import collections, json, sys
R = sys.argv[1]
picks = []; miss = collections.Counter(); loops = []; help_res = collections.Counter(); vis = collections.Counter()
for l in open(R + '/telemetry.jsonl'):
    m = json.loads(l)
    k = (m.get('src'), m.get('k'))
    if k == ('cell', 'pick'): picks.append(m)
    elif k == ('world', 'miss'): miss[m['reason']] += 1
    elif k == ('cell', 'loop'): loops.append(m)
    elif k == ('cell', 'help') and 'resolved' in m: help_res[m['resolved']] += 1
    elif k == ('cell', 'vision'): vis[m['method']] += 1
n = len(picks); ok = sum(p['ok'] for p in picks)
lay = collections.Counter(p['layer'] for p in picks)
tg = collections.Counter(p.get('target', 'linux') for p in picks)
print('run %s (SIMULATED world; cells on %s)' % (R, ', '.join(tg)))
print('picks %d  ok %d (%.1f%%)  finished by layer: L1 %d  L2 %d  L3 %d  L4 %d' % (n, ok, 100.0 * ok / max(n, 1), lay[1], lay[2], lay[3], lay[4]))
print('grasp tries by method:', dict(vis), ' tries/pick %.2f' % (sum(p['tries'] for p in picks) / max(n, 1)))
print('help requests resolved:', dict(help_res))
print('world miss reasons:', dict(miss.most_common()))
if picks: print('motion:', collections.Counter(p.get('motion') for p in picks), ' mean task ms %.0f' % (sum(p['ms'] for p in picks) / n))
if loops:
    p99 = sorted(x['late_us_p99'] for x in loops); mx = max(x['late_us_max'] for x in loops)
    print('arm loop (%s, %s):' % ('/'.join(tg), loops[0].get('rt')) + ' tasks %d, ticks %d, per-task p99 median %d us, worst max %d us, missed ticks %d' % (
        len(loops), sum(x['ticks'] for x in loops), p99[len(p99) // 2], mx, sum(x['missed'] for x in loops)))
