#!/usr/bin/env python3
# check_c.py - the C inference (libgrasp.so, built with the exported header) must equal numpy on 2000 samples
import os, sys, ctypes, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gr
d = np.load(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'check.npz'))
assert gr.L.gr_net_loaded() == 1, 'libgrasp.so has no trained weights: rebuild (make)'
c = np.array([gr.L.gr_net_eval(np.ascontiguousarray(x).ctypes.data_as(ctypes.POINTER(ctypes.c_float))) for x in d['X']])
err = np.abs(c - d['p']).max()
print('C vs numpy, 2000 samples: max |diff| = %.2e' % err, 'OK' if err < 1e-4 else 'MISMATCH')
