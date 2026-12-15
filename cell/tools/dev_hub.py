#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""dev_hub - minimal telemetry sink for qnx3's cell-only dev loop (NOT qnx4's hub): appends every UDP JSON
datagram to <run>/telemetry.jsonl with "rx" stamped. Optional --joints-off drops `cell joints` to keep big runs small.

  dev_hub.py --port 9510 --run DIR [--joints-off]
"""
import argparse, json, os, socket, time

ap = argparse.ArgumentParser()
ap.add_argument('--port', type=int, default=9510)
ap.add_argument('--run', required=True)
ap.add_argument('--joints-off', action='store_true')
a = ap.parse_args()
os.makedirs(os.path.join(a.run, 'frames'), exist_ok=True)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 << 20)
s.bind(('127.0.0.1', a.port))
out = open(os.path.join(a.run, 'telemetry.jsonl'), 'a', buffering=1)
print('dev_hub on 127.0.0.1:%d -> %s' % (a.port, out.name), flush=True)
while True:
    b, _ = s.recvfrom(65536)
    try: m = json.loads(b)
    except ValueError: continue
    if a.joints_off and m.get('k') == 'joints': continue
    m['rx'] = time.monotonic_ns()
    out.write(json.dumps(m, separators=(',', ':')) + '\n')
