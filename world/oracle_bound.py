#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""oracle_bound.py - upper bound on grasp success per kind under the world's own rules: for each tote state, search
grasp points on a 3 mm x 2 grid over the true top surface (true contact height, so no z error), take the best
expected success p; then take that item and go on (the tote gets picked down). Uses item truth: a ceiling for any
chooser, not a chooser.   oracle_bound.py [--states 20] [--kinds a,b] [--seed 5]"""
import argparse, os, sys, time
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import worldsim as w
ap = argparse.ArgumentParser(); ap.add_argument('--states', type=int, default=20); ap.add_argument('--kinds', default='')
ap.add_argument('--seed', type=int, default=5); a = ap.parse_args()
kinds = [k for k in a.kinds.split(",") if k] or w.KIND_NAMES
for kind in kinds:
    rng = np.random.default_rng([a.seed, w.KIND_NAMES.index(kind)])
    best = []; fresh = []; ns = 0; tid = 0; t0 = time.time()
    while ns < a.states:
        T = w.Tote(1000 + tid, kind, rng); tid += 1
        for step in range(4):
            if not T.items or ns >= a.states: break
            h, idx = w.frame_truth(T)
            js, is_ = np.nonzero(idx >= 0)
            sel = (js % 2 == 0) & (is_ % 2 == 0)
            bp, bk = 0.0, -1
            for j, i in zip(js[sel], is_[sel]):
                r = w.grasp_eval(T, w.GX[j, i], w.GY[j, i], h[j, i])
                if r['reason'] == 'crash':                     # aim at the real first contact instead
                    r = w.grasp_eval(T, w.GX[j, i], w.GY[j, i], r['contact'])
                if r['p'] > bp: bp, bk = r['p'], r['k']
            best.append(bp); ns += 1
            if step == 0: fresh.append(bp)
            T.remove(bk if bk >= 0 else int(rng.integers(len(T.items))))
    b = np.array(best)
    print('%-16s %-7s states %d  best-point p mean %.2f  (p>=0.9 in %.0f%% of states, p<0.1 in %.0f%%)  fresh tote %.2f  %.0fs' % (
        kind, w.KINDS[kind]['set'], ns, b.mean(), 100 * (b >= 0.9).mean(), 100 * (b < 0.1).mean(), np.mean(fresh), time.time() - t0), flush=True)
