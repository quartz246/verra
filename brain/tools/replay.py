#!/usr/bin/env python3
"""replay.py telemetry.jsonl host:port [speed] - play a recorded run to a hub at its recorded pace.
Each line is sent as recorded, minus the hub's "rx" stamp, timed by the sender clock "t" (divided by speed)."""
import json, socket, sys, time
path, addr = sys.argv[1], sys.argv[2]
speed = float(sys.argv[3]) if len(sys.argv) > 3 else 1.0
host, port = addr.rsplit(':', 1)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
t0 = None; w0 = time.monotonic(); n = 0
for line in open(path):
    try:
        o = json.loads(line)
    except ValueError:
        continue
    o.pop("rx", None)
    t = o.get("t")
    if isinstance(t, int):
        if t0 is None: t0 = t
        wait = (t - t0) / 1e9 / speed - (time.monotonic() - w0)
        if wait > 0: time.sleep(wait)
    s.sendto(json.dumps(o, separators=(",", ":")).encode(), (host, int(port)))
    n += 1
print(f"replayed {n} lines from {path} to {addr} at {speed}x", file=sys.stderr)
