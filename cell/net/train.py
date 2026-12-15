#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""train.py - trains the grasp net (MLP 326 -> 48 -> 24 -> 1, ReLU, sigmoid) in plain numpy on gen_data.py output
and writes ../src/grasp_net_weights.h (float32 literals) for plain-C inference on QNX.

Split by frame (10% of frames never trained on). Report on those frames, train kinds only (a PROXY; the real test
is vr_cell on held-out kinds, eval_ab.sh): mean success probability of the candidate the net ranks first vs the
rule's first candidate, on the same frames.

  train.py data/part*.npz [--epochs 12] [--out ../src/grasp_net_weights.h]
"""
import argparse, glob, os, sys, time
import numpy as np

ap = argparse.ArgumentParser()
ap.add_argument('data', nargs='+')
ap.add_argument('--epochs', type=int, default=12)
ap.add_argument('--h1', type=int, default=48)
ap.add_argument('--h2', type=int, default=24)
ap.add_argument('--lr', type=float, default=2e-3)
ap.add_argument('--seed', type=int, default=0)
ap.add_argument('--out', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'grasp_net_weights.h'))
a = ap.parse_args()

Xs, ys, fs, rs = [], [], [], []; off = 0
for p in sorted(sum((glob.glob(d) for d in a.data), [])):
    d = np.load(p); Xs.append(d['X']); ys.append(d['y']); fs.append(d['frame'] + off); rs.append(d['rule_patch'])
    off = fs[-1].max() + 1
X = np.concatenate(Xs); y = np.concatenate(ys); fr = np.concatenate(fs); rp = np.concatenate(rs).astype(np.int64)
print('samples', len(y), 'frames', off, 'mean label %.3f' % y.mean(), flush=True)
rng = np.random.default_rng(a.seed)
val_frames = rng.random(off) < 0.10
va = val_frames[fr]; tr = ~va
Xt, yt = X[tr], y[tr]

D = X.shape[1]
def init(i, o): return (rng.normal(0, np.sqrt(2.0 / i), (o, i))).astype(np.float32), np.zeros(o, np.float32)
W1, b1 = init(D, a.h1); W2, b2 = init(a.h1, a.h2); W3, b3 = init(a.h2, 1)
P = [W1, b1, W2, b2, W3, b3]
M = [np.zeros_like(p) for p in P]; V = [np.zeros_like(p) for p in P]; step = 0

def forward(x):
    a1 = x @ W1.T + b1; h1 = np.maximum(a1, 0)
    a2 = h1 @ W2.T + b2; h2 = np.maximum(a2, 0)
    s = (h2 @ W3.T + b3)[:, 0]
    return s, (x, a1, h1, a2, h2)

def sig(s): return 1 / (1 + np.exp(-np.clip(s, -30, 30)))

def frame_report(mask):
    """per frame: label of the net's first choice vs the rule's first candidate (lowest patch number)"""
    s, _ = forward(X[mask]); f = fr[mask]; lab = y[mask]; r = rp[mask]
    order = np.lexsort((-s, f)); f_o = f[order]
    first = order[np.r_[True, f_o[1:] != f_o[:-1]]]
    net = lab[first].mean()
    rule_vals = []; oracle = []
    for ff in np.unique(f):
        m = f == ff; rr = r[m]
        if (rr >= 0).any(): rule_vals.append(lab[m][rr >= 0][np.argmin(np.where(rr >= 0, rr, 10 ** 6)[rr >= 0])])
        else: rule_vals.append(0.0)
        oracle.append(lab[m].max())
    return net, np.mean(rule_vals), np.mean(oracle)

bs = 1024; t0 = time.time()
for ep in range(a.epochs):
    perm = rng.permutation(len(yt)); lossacc = 0
    lr = a.lr * (0.5 if ep >= a.epochs * 0.6 else 1) * (0.5 if ep >= a.epochs * 0.85 else 1)
    for i in range(0, len(perm), bs):
        idx = perm[i:i + bs]; x = Xt[idx]; t = yt[idx]
        s, (x0, a1, h1, a2, h2) = forward(x)
        p = sig(s)
        lossacc += -np.sum(t * np.log(p + 1e-7) + (1 - t) * np.log(1 - p + 1e-7))
        g = ((p - t) / len(idx)).astype(np.float32)[:, None]
        gW3 = g.T @ h2; gb3 = g.sum(0)
        gh2 = g @ W3; ga2 = gh2 * (a2 > 0)
        gW2 = ga2.T @ h1; gb2 = ga2.sum(0)
        gh1 = ga2 @ W2; ga1 = gh1 * (a1 > 0)
        gW1 = ga1.T @ x0; gb1 = ga1.sum(0)
        G = [gW1 + 1e-5 * W1, gb1, gW2 + 1e-5 * W2, gb2, gW3, gb3]
        step += 1
        for k in range(6):
            M[k] = 0.9 * M[k] + 0.1 * G[k]; V[k] = 0.999 * V[k] + 0.001 * G[k] ** 2
            P[k] -= (lr * (M[k] / (1 - 0.9 ** step)) / (np.sqrt(V[k] / (1 - 0.999 ** step)) + 1e-8)).astype(np.float32)
    net, rule, orc = frame_report(va)
    print('epoch %d loss %.4f  val frames (train kinds): net-first p %.3f  rule-first p %.3f  best-sampled p %.3f  %.0fs' % (
        ep, lossacc / len(yt), net, rule, orc, time.time() - t0), flush=True)

def arr(name, v):
    v = np.asarray(v, np.float32).ravel()
    body = ',\n'.join(', '.join('%.8ef' % x for x in v[i:i + 8]) for i in range(0, len(v), 8))
    return 'static const float %s[%d] = {\n%s\n};\n' % (name, len(v), body)

with open(a.out, 'w') as o:
    o.write('/* Grasp net weights - written by cell/net/train.py from simulated picks on TRAIN kinds only.\n'
            ' * samples %d, frames %d, epochs %d. MLP %d -> %d -> %d -> 1. Do not edit by hand. */\n' % (len(y), off, a.epochs, D, a.h1, a.h2))
    o.write('#define GRN_TRAINED 1\n#define GRN_H1 %d\n#define GRN_H2 %d\n' % (a.h1, a.h2))
    o.write(arr('grn_w1', W1) + arr('grn_b1', b1) + arr('grn_w2', W2) + arr('grn_b2', b2) + arr('grn_w3', W3))
    o.write('static const float grn_b3 = %.8ef;\n' % float(b3[0]))
np.savez(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'weights.npz'), W1=W1, b1=b1, W2=W2, b2=b2, W3=W3, b3=b3)
# check: numpy scores of 2000 samples, saved for the C-vs-numpy equality test (check_c.py)
s, _ = forward(X[:2000]); np.savez(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'check.npz'), X=X[:2000], p=sig(s))
print('wrote', a.out)
