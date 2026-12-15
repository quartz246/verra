#!/usr/bin/env python3
# fingers_check.py - two-finger grasps per kind on the same tote states: expected success of the C generator's
# first candidate, and the best of its candidate list (a bound within the generator; uses truth to pick).
import os, sys, numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'world')); sys.path.insert(0, HERE)
import worldsim as w, gr
import collections
G = gr.Grasp(w.FW, w.FH)
kinds = sys.argv[1].split(',') if len(sys.argv) > 1 else w.KIND_NAMES
n_states = int(sys.argv[2]) if len(sys.argv) > 2 else 20
for kind in kinds:
    rng = np.random.default_rng([9, w.KIND_NAMES.index(kind)]); first = []; best = []; reasons = collections.Counter(); ns = tid = 0; nc = []
    while ns < n_states:
        T = w.Tote(1000 + tid, kind, np.random.default_rng([9, 7, tid])); tid += 1
        for step in range(4):
            if not T.items or ns >= n_states: break
            f = w.frame(T, rng); G.load(f, w.X0, w.Y0, w.RES, w.ZFLOOR)
            fc = G.fingers(32); nc.append(len(fc))
            ps = [w.finger_eval(T, *c[:5]) for c in fc]
            first.append(ps[0]['p'] if ps else 0.0); best.append(max([p['p'] for p in ps], default=0.0))
            if ps: reasons[ps[0]['reason']] += 1
            ns += 1
            k = max(ps, key=lambda p: p['p'])['k'] if ps and max(p['p'] for p in ps) > 0 else -1
            T.remove(k if k >= 0 else int(rng.integers(len(T.items))))
    print('%-16s %-7s fingers: first cand %.2f  best of list %.2f  cands/frame %.0f  first-cand outcome %s' % (
        kind, w.KINDS[kind]['set'], np.mean(first), np.mean(best), np.mean(nc), dict(reasons.most_common(4))), flush=True)
