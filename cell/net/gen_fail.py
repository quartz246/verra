#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gen_fail.py - training samples for the grasp net from the frames of FAILED lines in fast shifts (qnx3, Dec 13).

Each failed line left, per frame the cell planned on, <run>/fail/c<cell>_t<task>_<k>.f32 (the camera frame the cell saw)
and .json (seed, tote, fill, kind and every item's true pose at that moment; worldsim --keep-fail). Here the tote is
rebuilt exactly (same seed / tote / fill gives the same items; poses set from the record), the net's candidates are
taken from the SAVED frame (what the cell really saw), and each sampled candidate is labelled with the world's success
chance (worldsim.grasp_eval: seal x hold) on the true tote - the same labels as gen_data.py, on the situations where the
floor failed. Output: the gen_data.py npz format, so train.py takes it together with ordinary data.

  gen_fail.py --out data_gNN/fail.npz DIR [DIR ...] [--per 120] [--max 20000]
"""
import argparse, glob, json, os, sys
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'world'))
sys.path.insert(0, HERE)
ap = argparse.ArgumentParser()
ap.add_argument('dirs', nargs='+'); ap.add_argument('--out', required=True)
ap.add_argument('--per', type=int, default=120); ap.add_argument('--max', type=int, default=20000); ap.add_argument('--seed', type=int, default=0)
a = ap.parse_args()
recs = sorted(sum((glob.glob(os.path.join(d, '**', 'c*_t*_*.json'), recursive=True) for d in a.dirs), []))
if not recs: sys.exit('no failure records under ' + ' '.join(a.dirs))
first = json.load(open(recs[0]))
os.environ['VERRA_DOCK_Y'] = str(first.get('dock_y', -0.70))    # the world geometry those frames came from
import worldsim as w
import gr
rng = np.random.default_rng(a.seed)
if len(recs) > a.max: recs = list(rng.choice(recs, a.max, replace=False))
G = gr.Grasp(w.FW, w.FH)
X, Y, K, FID, RULE = [], [], [], [], []
nf = skipped = 0
for path in recs:
    r = json.load(open(path))
    if r.get('fill') is None or r.get('kind') not in w.KINDS: skipped += 1; continue
    if r.get('scenario'): w.SCEN = w.load_scenario(r['scenario'])
    T = w.Tote(r['tote'], r['kind'], np.random.default_rng([r['seed'], r['tote'], r['fill']]), n=w.World.STOCK if r.get('finite') else None)
    want = {row[0]: row for row in r['items']}
    T.items = [it for it in T.items if it.id in want]
    if len(T.items) != len(want): skipped += 1; continue          # could not rebuild this tote exactly
    for it in T.items:
        row = want[it.id]
        it.c = np.array(row[2:5], float); it.R = np.array(row[5:14], float).reshape(3, 3)
    f = np.fromfile(path[:-5] + '.f32', dtype='<f4').reshape(w.FH, w.FW)
    G.load(f, w.X0, w.Y0, w.RES, w.ZFLOOR)
    cs = G.net_cands(3)
    if not cs: continue
    nrule = sum(1 for c in cs if c[6] >= 0)
    idx = list(range(nrule)); rest = np.arange(nrule, len(cs))
    if len(rest): idx += list(rng.choice(rest, size=min(len(rest), max(0, a.per - nrule)), replace=False))
    for i in idx:
        x, y, z, s, px, py, patch = cs[i]
        X.append(G.features(px, py, z)); Y.append(w.grasp_eval(T, x, y, z)['p'])
        K.append(w.KIND_NAMES.index(r['kind'])); FID.append(nf); RULE.append(patch)
    nf += 1
os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
np.savez_compressed(a.out, X=np.array(X, np.float32), y=np.array(Y, np.float32), kind=np.array(K, np.int8),
                    frame=np.array(FID, np.int32), rule_patch=np.array(RULE, np.int16))
print('wrote %s: %d samples from %d failed-line frames (%d records skipped)' % (a.out, len(Y), nf, skipped))
