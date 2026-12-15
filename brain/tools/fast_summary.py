#!/usr/bin/env python3
"""fast_summary.py tel.jsonl [--from S] [--to S] [--json out.json] - one shift's numbers from its telemetry.

Works on a fast-shift log (brain lines stamped "t" = shift clock, cell/world lines stamped "vt") and on a hub
recording of the real-time floor (uses "rx"). Times are seconds from the brain's first "start" event.
Counts: lines done, orders shipped, order cycle p50/p95, picks / first-try picks / problem shelf per kind,
retries and results, kills and detours, restocks, contacts and smallest distance, lease holds, brain errors,
stuck robots (no move for 120 s while it has a job) and totes at a dock without a pick for 60 s (brain self-check).
"""
import json, sys, collections, math

args = sys.argv[1:]
path = args[0]
t_from = float(args[args.index('--from') + 1]) if '--from' in args else 0.0
t_to = float(args[args.index('--to') + 1]) if '--to' in args else 1e12
out_json = args[args.index('--json') + 1] if '--json' in args else None
fast = None
t0 = None
S = collections.Counter(); kinds = collections.defaultdict(collections.Counter); cycles = []; errors = collections.Counter()
skus = {}; docks = set(); examples = {}; detours = []; retries = collections.Counter(); minsep = 9.9; last = {}; moved = {}; stuck = set(); stuck_ex = []
first_try_task = {}
restart_pending = False; restart_min = 9.9; restart_ex = []
line_starts = []; line_hours = collections.Counter(); lane_robot_s = 0.0; last_robots_t = None; resets_open = None; restock_down = []
stockout = 0; t_last = 0.0; reset_open_by = None; repl_t0 = {}; repl_s = 0.0; refills = 0; refill_items = 0
def tsec(d):
    global fast
    if fast is None: fast = 'vt' in d or d.get('src') == 'brain' and 'rx' not in d
    if d.get('src') == 'brain' and 't' in d and (fast or 'rx' not in d): return d['t'] / 1e9
    if 'vt' in d: return d['vt'] / 1e9
    return d.get('rx', d.get('t', 0)) / 1e9
for line in open(path):
    try: d = json.loads(line)
    except Exception: continue
    k = d.get('k'); src = d.get('src')
    if src == 'world' and k == 'skus':
        for s in d.get('skus', []): skus[s['sku']] = s.get('kind')
        continue
    if src == 'brain' and k == 'map' and d.get('cells'):
        for c in d['cells']: docks.add((round(c['bin'][0], 2), round(c['bin'][1], 2))); docks.add((round(c['order'][0], 2), round(c['order'][1], 2)))
    t = tsec(d)
    if t0 is None:
        if src == 'brain' and k == 'start': t0 = t
        continue
    rel = t - t0
    if src == 'brain' and k == 'start' and d.get('epoch', 0) > 0: restart_pending = True    # check the first robot snapshot after a restart
    if src == 'brain' and k == 'robots' and restart_pending and t0 is not None:
        if restart_pending is True: restart_pending = (t, {})          # the snapshot comes in parts with the same time stamp
        if t == restart_pending[0]:
            for r in d['r']: restart_pending[1][r[0]] = (r[0], r[1], r[2])
    if restart_pending and restart_pending is not True and (t != restart_pending[0] or k != 'robots'):
        P = list(restart_pending[1].values()); restart_pending = False
        for i in range(len(P)):
            for j in range(i + 1, len(P)):
                dd = math.hypot(P[i][1] - P[j][1], P[i][2] - P[j][2])
                if dd < restart_min: restart_min = dd
                if dd < 0.5 and len(restart_ex) < 5: restart_ex.append({'t_s': round(t - t0), 'a': P[i][0], 'b': P[j][0], 'd': round(dd, 3)})
    if src == 'brain' and k == 'start' and fast and rel < t_last - 5:      # a restarted brain must continue the shift clock
        errors['shift clock went backwards at a restart'] += 1
        examples.setdefault('error:shift clock went backwards at a restart', []).append({'t_s': round(rel), 'from_s': round(t_last)})
    t_last = max(t_last, rel)
    if rel < t_from or rel > t_to: continue
    if src == 'brain':
        if k == 'order':
            ev = d.get('ev')
            if ev == 'new': S['orders_new'] += 1
            if ev == 'new' and d.get('names'):
                for sk, nm in zip(d.get('lines', []), d['names']): skus.setdefault(sk, nm)
            if ev == 'line_done': S['lines'] += 1; line_hours[int(rel // 3600)] += 1
            elif ev == 'line_assigned': line_starts.append(rel)
            elif ev == 'line_exception': S['lines_to_shelf'] += 1
            elif ev == 'shipped': S['orders_shipped'] += 1; cycles.append(d.get('cycle_s', 0))
        elif k == 'collision':
            S['contacts'] += 1; minsep = min(minsep, d.get('d', 9))
            ex = examples.setdefault('contact', [])
            if len(ex) < 5: ex.append({'t_s': round(rel), 'a': d.get('a'), 'b': d.get('b'), 'd': d.get('d')})
        elif k == 'safety': minsep = min(minsep, d.get('min_sep_m', 9) if d.get('min_sep_m', 9) > 0 else 9); S['lease_holds'] = d.get('lease_holds', S['lease_holds'])
        elif k == 'exception':
            kinds[d.get('kind', '?')]['shelved'] += 1
            ex = examples.setdefault('shelf:' + str(d.get('kind', '?')), [])
            if len(ex) < 5: ex.append({'t_s': round(rel), 'tote': d.get('tote'), 'arm': d.get('arm'), 'order': d.get('order')})
        elif k == 'retry': retries[d.get('state')] += 1
        elif k == 'robot_down': S['kills'] += 1
        elif k == 'detour': detours.append({a: d[a] for a in ('around', 'replanned', 'went_around', 'waited', 'contacts') if a in d})
        elif k == 'reset' and d.get('phase') == 'returning':
            S['resets_' + str(d.get('by'))] += 1; resets_open = rel - d.get('starved_s', 0); reset_open_by = d.get('by')   # downtime starts when the floor first had nothing to order
        elif k == 'reset' and d.get('phase') in ('done', 'working') and resets_open is not None and not d.get('waiting'):
            restock_down.append({'by': reset_open_by, 't_s': round(resets_open), 'down_s': round(rel - resets_open, 1)}); resets_open = None
        elif k == 'stockout': stockout = max(stockout, d.get('lines_total', 0))
        elif k == 'backlog':
            if d.get('ev') == 'saved': S['bl_saved'] = (d.get('orders'), d.get('lines'))
            elif d.get('ev') == 'restored' and S.get('bl_saved') not in (0, None) and S['bl_saved'] != (d.get('orders'), d.get('lines')):
                errors['carried orders changed across a restart'] += 1
                examples.setdefault('error:carried orders changed across a restart', []).append({'t_s': round(rel), 'saved': S['bl_saved'], 'restored': [d.get('orders'), d.get('lines')]})
        elif k == 'replenish':
            ev = d.get('ev'); rb = d.get('robot')
            if ev == 'assigned': repl_t0[rb] = rel
            elif ev == 'refilled': refills += 1; refill_items += d.get('items', 0) - d.get('items_before', 0)
            elif ev == 'back' and rb in repl_t0: repl_s += rel - repl_t0.pop(rb)
        elif k == 'error':
            errors[d.get('what', '?')] += 1
            ex = examples.setdefault('error:' + str(d.get('what', '?')), [])
            if len(ex) < 5: ex.append({'t_s': round(rel), 'robot': d.get('robot'), 'arm': d.get('arm')})
        elif k == 'robots':
            dt = rel - last_robots_t if last_robots_t is not None else 0; last_robots_t = rel
            if 0 < dt < 5: lane_robot_s += dt * sum(1 for r in d['r'] if len(r) > 6 and r[6] == 'lane')
            for r in d['r']:
                rid, x, y, st, tote = r[0], r[1], r[2], r[4], r[5]
                p = last.get(rid)
                if p is None or math.hypot(x - p[0], y - p[1]) > 0.05: last[rid] = (x, y); moved[rid] = rel
                elif st != 0 and tote and rel - moved.get(rid, rel) > 120 and rid not in stuck and not any(abs(y - dy) < 0.1 and abs(x - dx) < 3.8 for dx, dy in docks) and (len(r) < 7 or r[6] not in ('lane', 'person', 'operator', 'down')):
                    stuck.add(rid); stuck_ex.append({'robot': rid, 't_s': round(rel), 'x': x, 'y': y, 'why': r[6] if len(r) > 6 else ''})
                if rid in stuck and p is not None and math.hypot(x - p[0], y - p[1]) > 0.05: stuck.discard(rid)
    elif src == 'cell' and k == 'pick':
        kind = skus.get(d.get('sku'), str(d.get('sku')))
        kinds[kind]['picks'] += 1
        if d.get('ok'): kinds[kind]['ok'] += 1
        if d.get('ok') and d.get('tries') == 1: kinds[kind]['first_try'] += 1
cycles.sort()
# floor idle: any stretch over 300 s of shift time with no line started (start, every line start, end of the log)
idle = []; prev = max(t_from, 0.0)
for t in line_starts + [min(t_last, t_to)]:
    if t - prev > 300: idle.append({'from_s': round(prev), 'to_s': round(t), 'idle_s': round(t - prev)})
    prev = t
idle_s = sum(x['idle_s'] for x in idle)
span = max(1.0, min(t_last, t_to) - max(t_from, 0.0))
rate = S['lines'] / max(1.0, span - idle_s)        # lines per second while the floor works (the currency for time losses)
down_s = sum(x['down_s'] for x in restock_down)
n_robots = 60
lost = {
    'floor idle (no line started for over 5 shift-minutes)': {'lines_lost': round(idle_s * rate), 'events': len(idle), 'seconds': idle_s, 'examples': idle[:5]},
    'restock downtime (no new orders possible + robots driving home + restart)': {'lines_lost': round(down_s * rate), 'events': len(restock_down), 'seconds': round(down_s), 'examples': restock_down[:5]},
    'lines not ordered: stock ran out for the SKU': {'lines_lost': stockout, 'events': stockout, 'examples': []},
    'robots waiting in arm lanes (robot-seconds; lines lost = share of fleet time x lines)': {'lines_lost': round(lane_robot_s / (n_robots * span) * S['lines']), 'events': 0, 'seconds': round(lane_robot_s), 'examples': []},
    'long order cycles (orders over 30 min; no lines lost, minutes late)': {'lines_lost': 0, 'events': sum(1 for c in cycles if c > 1800), 'minutes_late': round(sum(c - 1800 for c in cycles if c > 1800) / 60), 'examples': []},
}
pct = lambda a, q: a[min(len(a) - 1, int(q * (len(a) - 1)))] if a else None
summary = {
    'lines': S['lines'], 'lines_to_shelf': S['lines_to_shelf'], 'orders_shipped': S['orders_shipped'],
    'orders_new': S['orders_new'], 'orders_unshipped': S['orders_new'] - S['orders_shipped'],   # an overloaded floor: the backlog; a restock drops it
    'cycle_p50_s': pct(cycles, 0.5), 'cycle_p95_s': pct(cycles, 0.95),
    'contacts': S['contacts'], 'min_sep_m': round(minsep, 3) if minsep < 9 else None, 'lease_holds': S['lease_holds'],
    'kills': S['kills'], 'detours': detours, 'retries': dict(retries),
    'resets': {a[7:]: b for a, b in S.items() if a.startswith('resets_')},
    'errors': dict(errors), 'stuck_robots': stuck_ex[:20], 'n_stuck': len(stuck_ex),
    'lines_per_hour': [line_hours.get(h, 0) for h in range(int(span // 3600) + (1 if span % 3600 > 60 else 0))],
    'floor_idle_s': idle_s, 'longest_idle_s': max([x['idle_s'] for x in idle] or [0]), 'restocks_down_s': round(down_s), 'lane_robot_s': round(lane_robot_s),
    'stockout_lines': stockout, 'refills': refills, 'refill_items': refill_items, 'repl_robot_s': round(repl_s), 'losses': lost,
    'kinds': {k: dict(v) for k, v in sorted(kinds.items())}, 'examples': examples,
    'restart_min_sep_m': round(restart_min, 3) if restart_min < 9 else None, 'restart_close': restart_ex,
    'span_s': round(span), 'window_s': [t_from, t_to if t_to < 1e11 else None], 'source': 'fast' if fast else 'floor',
}
if out_json: json.dump(summary, open(out_json, 'w'), indent=1)
print(json.dumps(summary, indent=1))
