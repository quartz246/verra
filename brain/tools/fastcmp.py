#!/usr/bin/env python3
"""fastcmp.py DIR_A DIR_B [--out FILE] - paired comparison of two fast-shift generations, seed by seed.
For each metric: mean of (B - A) over the seeds both have, its 95% interval (t, paired), and a verdict:
better / worse when the interval excludes 0 (in the metric's good direction), else same.
Same seed = same orders, totes and kills, so the paired difference removes the seed-to-seed spread.
Fast simulation, development build, NOT the QNX floor."""
import json, os, sys, math
T95 = {1: 12.71, 2: 4.30, 3: 3.18, 4: 2.78, 5: 2.57, 6: 2.45, 7: 2.36, 8: 2.31, 9: 2.26, 10: 2.23, 12: 2.18, 15: 2.13, 20: 2.09, 25: 2.06, 30: 2.04, 40: 2.02, 60: 2.00, 120: 1.98}
def t95(df):
    if df <= 0: return float('inf')
    k = max(x for x in T95 if x <= df); return T95[k] if df < 120 else 1.96
def load(G):
    out = {}
    for s in os.listdir(os.path.join(G, 'shifts')):
        try: out[int(s)] = json.load(open(os.path.join(G, 'shifts', s, 'summary.json')))
        except Exception: pass
    return out
# metric -> (getter, +1 if higher is better, -1 if lower is better)
M = {
    'lines': (lambda s: s['lines'], 1),
    'lines_to_shelf': (lambda s: s['lines_to_shelf'], -1),
    'orders': (lambda s: s['orders_shipped'], 1),
    'orders_unshipped': (lambda s: s.get('orders_unshipped'), -1),
    'cycle_p50_s': (lambda s: s['cycle_p50_s'], -1),
    'cycle_p95_s': (lambda s: s['cycle_p95_s'], -1),
    'contacts': (lambda s: s['contacts'], -1),
    'stuck': (lambda s: s['n_stuck'], -1),
    'floor_idle_s': (lambda s: s.get('floor_idle_s'), -1),
    'restocks_down_s': (lambda s: s.get('restocks_down_s'), -1),
    'lane_robot_s': (lambda s: s.get('lane_robot_s'), -1),
    'stockout_lines': (lambda s: s.get('stockout_lines'), -1),
    'restocks': (lambda s: s.get('resets', {}).get('restock', 0), -1),
    'repl_robot_s': (lambda s: s.get('repl_robot_s', 0), -1),
    'lines_lost_stock': (lambda s: sum(v.get('lines_lost', 0) for k, v in s.get('losses', {}).items() if 'restock' in k or 'stock ran out' in k or 'idle' in k), -1),
}
def main():
    a, b = sys.argv[1], sys.argv[2]; A, Bd = load(a), load(b)
    common = sorted(set(A) & set(Bd))
    kinds = sorted({k for s in common for d in (A[s], Bd[s]) for k in d.get('kinds', {})})
    for k in kinds: M['shelf:' + k] = ((lambda k: lambda s: s.get('kinds', {}).get(k, {}).get('shelved', 0))(k), -1)
    res = {'kind': 'fast simulation, development build, not the QNX floor', 'A': os.path.abspath(a), 'B': os.path.abspath(b),
           'seeds_paired': len(common), 'seeds_only_A': sorted(set(A) - set(Bd)), 'seeds_only_B': sorted(set(Bd) - set(A)), 'metrics': {}}
    for name, (g, good) in M.items():
        diffs = []
        for s in common:
            try: va, vb = g(A[s]), g(Bd[s])
            except Exception: continue
            if va is None or vb is None: continue
            diffs.append(vb - va)
        if not diffs: continue
        n = len(diffs); m = sum(diffs) / n; sd = math.sqrt(sum((d - m) ** 2 for d in diffs) / (n - 1)) if n > 1 else 0.0
        h = t95(n - 1) * sd / math.sqrt(n) if n > 1 else float('inf')
        lo, hi = m - h, m + h
        verdict = 'same'
        if n > 1 and (lo > 0 or hi < 0): verdict = 'better' if m * good > 0 else 'worse'
        res['metrics'][name] = {'mean_diff_B_minus_A': round(m, 2), 'ci95': [round(lo, 2), round(hi, 2)] if h != float('inf') else None,
                                'n': n, 'mean_A': round(sum(g(A[s]) or 0 for s in common) / len(common), 2), 'verdict': verdict}
    js = json.dumps(res, indent=1)
    if '--out' in sys.argv: open(sys.argv[sys.argv.index('--out') + 1], 'w').write(js)
    print(js)
main()
