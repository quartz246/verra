#!/usr/bin/env python3
"""tool3_check.py FILE.tool.json - the same checks the cell makes when it loads a program's own tool (src/vr_cell.c
tool3_load). Prints "TOOL OK <name> <family>" and exits 0, or "TOOL REFUSED: <reason>" and exits 1."""
import json, sys
def refuse(why): print('TOOL REFUSED: ' + why); sys.exit(1)
try: t = json.load(open(sys.argv[1]))
except Exception as e: refuse('cannot read %s: %s' % (sys.argv[1], e))
def num(k, lo, hi):
    if k not in t: refuse('%s missing' % k)
    try: v = float(t[k])
    except Exception: refuse('%s not a number' % k)
    if not (lo <= v <= hi): refuse('%s %g outside %g..%g' % (k, v, lo, hi))
    return v
num('mass_kg', 0.05, 1.5)
fam = t.get('family')
if fam == 'suction':
    cups = t.get('cups', 1)
    if cups not in (1, 2): refuse('cups %s: 1 or 2' % cups)
    d = num('cup_d_mm', 20, 60); num('bellows_mm', 5, 25)
    if cups == 2:
        sp = num('spacing_mm', 40, 150)
        if sp < d + 5: refuse('spacing %.0f mm too small for two %.0f mm cups' % (sp, d))
elif fam == 'fingers':
    num('finger_len_mm', 40, 160); num('max_open_mm', 30, 180); num('pad_w_mm', 10, 40); num('grip_n', 10, 80)
elif fam == 'magnet':
    num('face_w_mm', 20, 120); num('face_l_mm', 20, 200); num('pull_n', 50, 600)
else: refuse("family '%s': suction, fingers or magnet" % fam)
print('TOOL OK %s %s' % (t.get('name', '?'), fam))
