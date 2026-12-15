#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""eval_choosers.py - expected first-grasp success (world's p, no draw noise) of three choosers on the SAME tote
states: the rule (C), the net (C), the scripted operator policy. Frames with camera noise; choosers see only the
frame; the world's truth scores the choice. Tote states: fresh totes picked down 4 times by the oracle's choice
is NOT used - each state advances by removing the item the rule would have taken if it held, else a random one.
  eval_choosers.py --kinds a,b --states 60 --seed 9"""
import argparse, os, sys
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'world')); sys.path.insert(0, HERE); sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
import worldsim as w, gr
from scripted_operator import choose_point
import ctypes
ap = argparse.ArgumentParser(); ap.add_argument('--kinds', required=True); ap.add_argument('--states', type=int, default=60)
ap.add_argument('--seed', type=int, default=9); a = ap.parse_args()
G = gr.Grasp(w.FW, w.FH)
def net_first(cs):
    best, bs = None, -1
    for c in cs:
        f = G.features(c[4], c[5], c[2]); s = gr.L.gr_net_eval(f.ctypes.data_as(ctypes.POINTER(ctypes.c_float)))
        if s > bs: bs, best = s, c
    return best
for kind in a.kinds.split(','):
    rng = np.random.default_rng([a.seed, w.KIND_NAMES.index(kind)]); res = {'rule': [], 'rule2': [], 'net': [], 'scripted': []}; ns = tid = 0
    while ns < a.states:
        T = w.Tote(1000 + tid, kind, np.random.default_rng([a.seed, 7, tid])); tid += 1
        for step in range(4):
            if not T.items or ns >= a.states: break
            f = w.frame(T, rng); G.load(f, w.X0, w.Y0, w.RES, w.ZFLOOR)
            rc = G.rule(16); nc = G.net_cands(3)
            r_rule = w.grasp_eval(T, *rc[0][:3]) if rc else {'p': 0.0, 'k': -1}
            nb = net_first(nc) if nc else None
            r_net = w.grasp_eval(T, *nb[:3]) if nb else {'p': 0.0}
            r2 = G.rule2(16); res['rule2'].append(w.grasp_eval(T, *r2[0][:3])['p'] if r2 else 0.0)
            x, y = choose_point(f, w.X0, w.Y0, w.RES, w.ZFLOOR, rng)
            r_s = w.grasp_eval(T, x, y, G.cup_z(x, y))
            res['rule'].append(r_rule['p']); res['net'].append(r_net['p']); res['scripted'].append(r_s['p'])
            ns += 1
            T.remove(r_rule['k'] if r_rule['k'] >= 0 else int(rng.integers(len(T.items))))
    print('%-16s %-7s n=%d  expected first-grasp success: rule %.2f  rule2 %.2f  net %.2f  scripted %.2f' % (
        kind, w.KINDS[kind]['set'], ns, np.mean(res['rule']), np.mean(res['rule2']), np.mean(res['net']), np.mean(res['scripted'])), flush=True)
