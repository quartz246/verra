#!/usr/bin/env python3
# ab_report.py RUN - per pick and per kind: first-try success, success within L1+L2, grasp attempts held, miss reasons
# (world telemetry), Wilson 95% intervals. A pick whose frame gave no candidate counts as a failure with 0 tries.
import collections, json, math, sys
R = sys.argv[1]
tote_kind = {}; picks = []; last = {}; seq = collections.defaultdict(list); task_tote = {}
for l in open(R + '/telemetry.jsonl'):
    m = json.loads(l)
    src, k = m.get('src'), m.get('k')
    if src == 'world' and k == 'bin' and m.get('items'): tote_kind[m['tote']] = m['items'][0][1]
    elif src == 'world' and k == 'skus': pass
    elif src == 'cell' and k == 'vision': last[m['cell']] = m
    elif src == 'world' and k in ('attach', 'miss'):
        v = last.get(m['cell'], {}); task_tote[v.get('task')] = m.get('tote')
        seq[v.get('task')].append(m.get('reason', 'HELD'))
    elif src == 'cell' and k == 'pick': picks.append(m)
def wil(k, n):
    if n == 0: return (0, 0, 0)
    p = k / n; z = 1.96; d = 1 + z * z / n; c = (p + z * z / (2 * n)) / d; h = z * math.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / d
    return p, c - h, c + h
def line(name, ps):
    n = len(ps); f = sum(1 for p in ps if p['ok'] and p['layer'] == 1); o = sum(p['ok'] for p in ps)
    a = wil(f, n); b = wil(o, n); z = sum(1 for p in ps if p['tries'] == 0)
    return '%-16s picks %5d  first-try %5.1f%% [%4.1f,%4.1f]  within 3 tries %5.1f%% [%4.1f,%4.1f]  no candidate %d' % (
        name, n, 100 * a[0], 100 * a[1], 100 * a[2], 100 * b[0], 100 * b[1], 100 * b[2], z)
meth = picks[0]['method'] if picks else '?'
print('== %s  method=%s  (SIMULATED world, vr_cell Linux build, motion=none, no help)' % (R.rsplit('/', 1)[-1], meth))
print(line('ALL', picks))
byk = collections.defaultdict(list)
for p in picks:
    t = p.get('tote', task_tote.get(p['task']))
    byk[tote_kind.get(t, 'unknown (no try)')].append(p)
for k in sorted(byk): print(line(k, byk[k]))
reasons = collections.Counter()
for p in picks:
    t = p.get('tote', task_tote.get(p['task'])); kk = tote_kind.get(t, '?')
    for r in seq.get(p['task'], []):
        if r != 'HELD': reasons[(kk, r)] += 1
na = sum(len(v) for v in seq.values()); ha = sum(v.count('HELD') for v in seq.values()); a = wil(ha, na)
print('grasp attempts %d  held %.1f%% [%.1f, %.1f]' % (na, 100 * a[0], 100 * a[1], 100 * a[2]))
print('failures (kind/reason):', ', '.join('%s/%s %d' % (k, r, c) for (k, r), c in reasons.most_common(14)))
