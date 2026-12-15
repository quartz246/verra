#!/usr/bin/env python3
# gate_report.py NAME KIND RUN... - control vs skill table + "GATE {json}" line (pairs: ctl, skl per seed)
import collections, json, math, sys
name, kind, runs = sys.argv[1], sys.argv[2], sys.argv[3:]
def wil(k, n):
    if n == 0: return (0.0, 0.0, 0.0)
    p = k / n; z = 1.96; d = 1 + z * z / n; c = (p + z * z / (2 * n)) / d; h = z * math.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / d
    return p, c - h, c + h
agg = {'control': collections.Counter(), 'skill': collections.Counter()}
ev = collections.Counter(); ms = []; skill_ms = []; late_ms = []
for i, r in enumerate(runs):
    arm = 'control' if i % 2 == 0 else 'skill'
    for l in open(r + '/telemetry.jsonl'):
        m = json.loads(l)
        if m.get('src') == 'cell' and m.get('k') == 'pick':
            a = agg[arm]; a['n'] += 1; a['ok'] += bool(m['ok']); a['first'] += bool(m['ok']) and m['tries'] == 1
            a['tries'] += m['tries']; a['exc'] += not m['ok']; a['L%d' % m['layer']] += bool(m['ok'])
            a['by_skill'] += m.get('skill', 'builtin') != 'builtin'
        elif m.get('src') == 'cell' and m.get('k') == 'skill' and arm == 'skill':
            ev[m['ev'] + (':' + m['why'] if m.get('why') and m['ev'] == 'strike' else '')] += 1
            if m['ev'] == 'plan':
                ms.append(m['ms']); skill_ms.append(m.get('skill_ms', m['ms']))
                ev['dropped_attempts'] += m.get('dropped', 0); ev['clamped_values'] += m.get('clamped', 0)
            if m['ev'] == 'late_answer': late_ms.append(m['ms'] if m.get('answered') else 1e9)
import os
out = {'name': name, 'kind': kind, 'build': True, 'control_program': os.environ.get('CONTROL_SKILL') or 'builtin'}
print('gate %s on %s vs %s (SIMULATED world, vr_cell Linux build, motion none, fully automated)' % (name, kind, out['control_program']))
for arm in ('control', 'skill'):
    a = agg[arm]; n = a['n']
    ok = wil(a['ok'], n); ft = wil(a['first'], n)
    print('  %-8s lines %4d  done %5.1f%% [%4.1f,%4.1f]  first try %5.1f%% [%4.1f,%4.1f]  tries/line %.2f  exceptions %d  by layer L1 %d L2 %d L3 %d L4 %d' % (
        arm, n, 100 * ok[0], 100 * ok[1], 100 * ok[2], 100 * ft[0], 100 * ft[1], 100 * ft[2], a['tries'] / max(n, 1), a['exc'], a['L1'], a['L2'], a['L3'], a['L4']))
    out[arm] = dict(lines=n, done=round(ok[0], 4), done_ci=[round(ok[1], 4), round(ok[2], 4)], first_try=round(ft[0], 4),
                    tries_per_line=round(a['tries'] / max(n, 1), 3), exceptions=a['exc'])
out['skill_lines_planned'] = agg['skill']['by_skill']
out['fence'] = dict(ev); out['plan_ms_max'] = round(max(ms), 3) if ms else None
print('  fence: %s  plan round trip max %s ms' % (dict(ev), out['plan_ms_max']))
# timing: the skill's own answer time over every call (runner-measured), plus answers that came back after the
# cell gave up (late_answer); a skill whose worst call exceeds the budget fails the gate
# The floor's budget is 50 ms per answer on the QNX build. The gate runs on the Linux workstation, which is faster:
# measured Dec 13 (same programs, same kinds; live QNX guest under the floor's load vs the workstation gate):
# lean_panel_v11 p50 17.3 vs 5.6 ms (3.1x), p99 50.0 vs 15.9 (3.1x), max 55.7 vs 16.5 (3.4x); parts_bag_v5 p50 14.2 vs 3.4
# (4.2x), p99 33.8 vs 8.8 (3.8x). Ratio taken as the worst seen, 4.2, with a 1.2 margin: gate budget = 50 / 4.2 / 1.2.
FLOOR_MS = 50.0; RATIO = float(os.environ.get('SKILL_QNX_RATIO', '4.2')); MARGIN = 1.2
budget = float(os.environ.get('SKILL_BUDGET_MS', str(round(FLOOR_MS / RATIO / MARGIN, 1))))
allt = sorted(skill_ms + late_ms)
worst = allt[-1] if allt else None; p99 = allt[min(len(allt) - 1, int(0.99 * len(allt)))] if allt else None
late = ev.get('strike:late', 0) + ev.get('strike:busy', 0)
tpass = bool(allt) and worst <= budget and late == 0
out['timing'] = dict(worst_ms=None if worst is None else (round(worst, 2) if worst < 1e8 else 'never answered'), p99_ms=None if p99 is None else round(min(p99, 1e8), 2),
                     calls=len(allt), late=late, budget_ms=budget, floor_budget_ms=FLOOR_MS, qnx_ratio=RATIO, margin=MARGIN, platform='Linux build (gate)', **{'pass': tpass})
print('TIMING skill worst %s ms p99 %s ms over %d calls, %d late (gate budget %.1f ms = floor %.0f ms / QNX-to-Linux ratio %.1f / margin %.1f; Linux build) %s' % (
      out['timing']['worst_ms'], out['timing']['p99_ms'], len(allt), late, budget, FLOOR_MS, RATIO, MARGIN, 'PASS' if tpass else 'FAIL'))
print('GATE ' + json.dumps(out, separators=(',', ':')))
