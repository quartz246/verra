#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gen_data.py - simulated grasp attempts for training the grasp net. TRAIN KINDS ONLY (the 4 held-out kinds
and every car-factory part are refused here). Seeds start at 10^6 so no training tote equals an evaluation tote.

For each tote state: the camera frame (with noise), all net candidates (C code, stride 3 px), up to --per
sampled candidates (all rule candidates + random others), features (C code), label = the world's success
probability for a grasp there (worldsim.grasp_eval: seal x hold). Then one item is taken (the best candidate's)
and the next state follows.

  gen_data.py --out data/part0.npz --frames 1500 --seed 0 [--per 120]
"""
import argparse, os, sys, time
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'world'))
sys.path.insert(0, HERE)
import worldsim as w
import gr

ap = argparse.ArgumentParser()
ap.add_argument('--out', required=True)
ap.add_argument('--frames', type=int, default=1500)
ap.add_argument('--seed', type=int, default=0)
ap.add_argument('--per', type=int, default=120)
ap.add_argument('--cams', default='overhead', help='camera set for the frames (worldsim.frame_cams): overhead | two | ...')
a = ap.parse_args()
for k in w.TRAIN_KINDS: assert not w.KINDS[k]['held']
rng = np.random.default_rng(10 ** 6 + a.seed)
G = gr.Grasp(w.FW, w.FH)
X, Y, K, FID, RULE = [], [], [], [], []
nf = 0; t0 = time.time(); tote_id = 0
while nf < a.frames:
    kind = w.TRAIN_KINDS[int(rng.integers(len(w.TRAIN_KINDS)))]
    T = w.Tote(1000 + tote_id, kind, np.random.default_rng([10 ** 6 + a.seed, tote_id])); tote_id += 1
    for step in range(int(rng.integers(3, 8))):
        if not T.items or nf >= a.frames: break
        f = w.frame(T, rng) if a.cams == 'overhead' else w.frame_cams(T, rng, a.cams)[0]
        G.load(f, w.X0, w.Y0, w.RES, w.ZFLOOR)
        cs = G.net_cands(3)
        nrule = sum(1 for c in cs if c[6] >= 0)
        idx = list(range(nrule))
        rest = np.arange(nrule, len(cs))
        if len(rest): idx += list(rng.choice(rest, size=min(len(rest), a.per - nrule), replace=False))
        best = (-1, None)
        for i in idx:
            x, y, z, s, px, py, patch = cs[i]
            p = w.grasp_eval(T, x, y, z)['p']
            X.append(G.features(px, py, z)); Y.append(p); K.append(w.KIND_NAMES.index(kind)); FID.append(nf)
            RULE.append(patch)
            if p > best[0]: best = (p, i)
        nf += 1
        # take an item: the one under the best candidate if it would hold, else a random one
        bx = cs[best[1]] if best[1] is not None else None
        r = w.grasp_eval(T, bx[0], bx[1], bx[2]) if bx is not None else {'k': -1}
        T.remove(r['k'] if r['k'] >= 0 else int(rng.integers(len(T.items))))
    if nf % 100 == 0:
        print('%d frames %d samples %.0fs' % (nf, len(Y), time.time() - t0), flush=True)
os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
np.savez_compressed(a.out, X=np.array(X, np.float32), y=np.array(Y, np.float32), kind=np.array(K, np.int8),
                    frame=np.array(FID, np.int32), rule_patch=np.array(RULE, np.int16))
print('wrote', a.out, len(Y), 'samples', nf, 'frames', '%.0fs' % (time.time() - t0))
