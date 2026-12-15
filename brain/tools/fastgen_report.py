#!/usr/bin/env python3
"""fastgen_report.py GEN_DIR - one generation of fast shifts: shifts.csv, summary.json (means with 95% intervals
over seeds) and failures.json (failure classes ranked by lines lost, with example shifts and times).
Every number here is a fast simulation, development build, not the QNX floor."""
import json, os, sys, math, csv, collections
G = sys.argv[1]
rows = []
for seed in sorted(os.listdir(os.path.join(G, 'shifts')), key=lambda s: int(s) if s.isdigit() else 1e9):
    d = os.path.join(G, 'shifts', seed)
    try: s = json.load(open(os.path.join(d, 'summary.json'))); r = json.load(open(os.path.join(d, 'run.json')))
    except Exception: continue
    s['seed'] = int(seed); s['wall_s'] = r.get('wall_s'); s['speed_x'] = r.get('speed_x'); rows.append(s)
def stat(vals):
    v = [x for x in vals if x is not None]
    if not v: return None
    m = sum(v) / len(v); sd = (sum((x - m) ** 2 for x in v) / max(1, len(v) - 1)) ** 0.5
    return {'mean': round(m, 2), 'ci95': round(1.96 * sd / max(1, len(v)) ** 0.5, 2), 'n': len(v), 'min': min(v), 'max': max(v)}
kinds = sorted({k for s in rows for k in s.get('kinds', {})})
with open(os.path.join(G, 'shifts.csv'), 'w', newline='') as f:
    w = csv.writer(f)
    w.writerow(['seed', 'lines', 'lines_to_shelf', 'orders_shipped', 'cycle_p50_s', 'cycle_p95_s', 'contacts', 'min_sep_m', 'n_stuck', 'floor_idle_s', 'longest_idle_s', 'restocks_down_s', 'lane_robot_s', 'stockout_lines',
                'kills', 'restocks', 'retries_picked', 'retries_failed', 'errors', 'wall_s', 'speed_x'] + ['shelf_' + k for k in kinds])
    for s in rows:
        w.writerow([s['seed'], s['lines'], s['lines_to_shelf'], s['orders_shipped'], s['cycle_p50_s'], s['cycle_p95_s'], s['contacts'], s['min_sep_m'],
                    s['n_stuck'], s.get('floor_idle_s'), s.get('longest_idle_s'), s.get('restocks_down_s'), s.get('lane_robot_s'), s.get('stockout_lines'), s['kills'], s['resets'].get('restock', 0), s['retries'].get('picked', 0), s['retries'].get('failed', 0),
                    sum(s['errors'].values()), s['wall_s'], s['speed_x']] + [s['kinds'].get(k, {}).get('shelved', 0) for k in kinds])
summary = {'kind': 'fast simulation, development build, not the QNX floor', 'shifts': len(rows), 'gen': json.load(open(os.path.join(G, 'gen.json')))}
try: summary['build'] = json.load(open(os.path.join(G, 'tools', 'build.json')))   # brain md5 + harness version
except Exception: summary['build'] = {'brain_md5': None, 'harness': 'unknown (before 2026-12-14a: brain cwd shared between shifts)'}
for key in ('lines', 'lines_to_shelf', 'orders_shipped', 'cycle_p50_s', 'cycle_p95_s', 'contacts', 'n_stuck', 'speed_x', 'wall_s'):
    summary[key] = stat([s.get(key) for s in rows])
for key in ('floor_idle_s', 'longest_idle_s', 'restocks_down_s', 'lane_robot_s', 'stockout_lines'):
    summary[key] = stat([s.get(key) for s in rows])
nh = max([len(s.get('lines_per_hour', [])) for s in rows] or [0])
summary['lines_per_hour'] = [stat([s['lines_per_hour'][h] for s in rows if len(s.get('lines_per_hour', [])) > h]) for h in range(nh)]
summary['restocks'] = stat([s['resets'].get('restock', 0) for s in rows])
summary['retries_picked'] = stat([s['retries'].get('picked', 0) for s in rows])
summary['min_sep_m'] = min([s['min_sep_m'] for s in rows if s.get('min_sep_m')] or [None]) if rows else None
summary['shelf_by_kind'] = {k: stat([s['kinds'].get(k, {}).get('shelved', 0) for s in rows]) for k in kinds}
summary['first_try_by_kind'] = {k: round(sum(s['kinds'].get(k, {}).get('first_try', 0) for s in rows) / max(1, sum(s['kinds'].get(k, {}).get('picks', 0) for s in rows)), 3) for k in kinds}
json.dump(summary, open(os.path.join(G, 'summary.json.tmp'), 'w'), indent=1)   # renamed last, after failures.json (a learner waits for both)
# failure classes, ranked by lines lost (shelf = 1 line each; a stuck robot = its minutes; errors and contacts by count)
cls = collections.defaultdict(lambda: {'lines_lost': 0, 'events': 0, 'shifts': set(), 'examples': []})
for s in rows:
    for name, ex in s.get('examples', {}).items():
        c = cls[name]
        n = s['kinds'].get(name[6:], {}).get('shelved', len(ex)) if name.startswith('shelf:') else s['errors'].get(name[6:], len(ex)) if name.startswith('error:') else s['contacts'] if name == 'contact' else len(ex)
        c['events'] += n; c['shifts'].add(s['seed'])
        if name.startswith('shelf:'): c['lines_lost'] += n
        for e in ex[:2]:
            if len(c['examples']) < 8: c['examples'].append(dict(e, seed=s['seed']))
    for name, L in s.get('losses', {}).items():
        c = cls[name]; c['lines_lost'] += L.get('lines_lost', 0); c['events'] += L.get('events', 0)
        if L.get('lines_lost', 0) or L.get('events', 0): c['shifts'].add(s['seed'])
        for e in L.get('examples', [])[:2]:
            if len(c['examples']) < 8: c['examples'].append(dict(e, seed=s['seed']))
    if s.get('n_stuck'):
        c = cls['stuck robot (no move 120 s with a job, off docks and queues)']; c['events'] += s['n_stuck']; c['shifts'].add(s['seed'])
        for e in s['stuck_robots'][:2]:
            if len(c['examples']) < 8: c['examples'].append(dict(e, seed=s['seed']))
out = sorted(({'class': k, 'lines_lost': v['lines_lost'], 'events': v['events'], 'shifts_with_it': len(v['shifts']), 'examples': v['examples']}
              for k, v in cls.items()), key=lambda x: (-x['lines_lost'], -x['events']))
json.dump({'kind': summary['kind'], 'classes': out}, open(os.path.join(G, 'failures.json.tmp'), 'w'), indent=1)
os.replace(os.path.join(G, 'failures.json.tmp'), os.path.join(G, 'failures.json')); os.replace(os.path.join(G, 'summary.json.tmp'), os.path.join(G, 'summary.json'))
print('%d shifts: lines %s, shelf %s, contacts %s, speed %sx' % (len(rows), summary['lines'], summary['lines_to_shelf'], summary['contacts'], summary['speed_x']))
for c in out[:8]: print('  %-60s lines lost %5d  events %5d  in %d shifts' % (c['class'], c['lines_lost'], c['events'], c['shifts_with_it']))
