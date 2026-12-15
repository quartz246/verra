# SPDX-License-Identifier: MIT
"""gr.py - ctypes binding to cell/build/linux/libgrasp.so: the SAME C code that vr_cell runs on QNX
computes candidates and features for training, so the net never sees features the cell cannot compute."""
import ctypes, os
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
L = ctypes.CDLL(os.path.join(HERE, '..', 'build', 'linux', 'libgrasp.so'))
NFEAT = 16 * 16 + 8 * 8 + 10


class Frame(ctypes.Structure):
    _fields_ = [('w', ctypes.c_int), ('h', ctypes.c_int), ('x0', ctypes.c_float), ('y0', ctypes.c_float),
                ('res', ctypes.c_float), ('zfloor', ctypes.c_float), ('z', ctypes.POINTER(ctypes.c_float))]


class Cand(ctypes.Structure):
    _fields_ = [('x', ctypes.c_float), ('y', ctypes.c_float), ('z', ctypes.c_float), ('score', ctypes.c_float),
                ('px', ctypes.c_int), ('py', ctypes.c_int), ('patch', ctypes.c_int)]


L.gr_rule_scratch_bytes.restype = ctypes.c_long
L.gr_net_eval.restype = ctypes.c_float
L.gr_net_eval.argtypes = [ctypes.POINTER(ctypes.c_float)]
L.gr_features.argtypes = [ctypes.POINTER(Frame), ctypes.c_int, ctypes.c_int, ctypes.c_float, ctypes.POINTER(ctypes.c_float)]


class FCand(ctypes.Structure):
    _fields_ = [('x', ctypes.c_float), ('y', ctypes.c_float), ('z', ctypes.c_float), ('yaw', ctypes.c_float),
                ('open', ctypes.c_float), ('score', ctypes.c_float)]


class Grasp:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.scr = ctypes.create_string_buffer(L.gr_rule_scratch_bytes(w, h))
        self.sf = (ctypes.c_float * (w * h))()
        self.out = (Cand * 4096)()
        self.feat = (ctypes.c_float * NFEAT)()

    def load(self, z, x0, y0, res, zfloor):
        """z: float32 HxW frame (NaN = no return). Fills NaN like the cell does. Returns the filled array."""
        self.z = np.ascontiguousarray(z, dtype=np.float32).copy()
        self.fr = Frame(self.w, self.h, x0, y0, res, zfloor, self.z.ctypes.data_as(ctypes.POINTER(ctypes.c_float)))
        L.gr_frame_fill(ctypes.byref(self.fr), self.sf)
        return self.z

    def _cands(self, n):
        return [(c.x, c.y, c.z, c.score, c.px, c.py, c.patch) for c in self.out[:n]]

    def rule(self, maxn=16):
        return self._cands(L.gr_rule(ctypes.byref(self.fr), self.out, maxn, self.scr))

    def rule2(self, maxn=16):
        return self._cands(L.gr_rule2(ctypes.byref(self.fr), self.out, maxn, self.scr))

    def net_cands(self, stride=3):
        return self._cands(L.gr_net_cands(ctypes.byref(self.fr), stride, self.out, 4096, self.scr))

    def fingers(self, maxn=32):
        out = (FCand * maxn)()
        n = L.gr_fingers(ctypes.byref(self.fr), out, maxn)
        return [(c.x, c.y, c.z, c.yaw, c.open, c.score) for c in out[:n]]

    def features(self, px, py, zc):
        L.gr_features(ctypes.byref(self.fr), px, py, ctypes.c_float(zc), self.feat)
        return np.frombuffer(self.feat, dtype=np.float32, count=NFEAT).copy()

    def cup_z(self, x, y):
        L.gr_cup_z.restype = ctypes.c_float
        L.gr_cup_z.argtypes = [ctypes.POINTER(Frame), ctypes.c_float, ctypes.c_float]
        return L.gr_cup_z(ctypes.byref(self.fr), x, y)
