#!/usr/bin/env python3
"""udp_sink.py port out_dir seconds - record telemetry like the hub does (adds "rx"), for checking a dev run."""
import json, os, socket, sys, time
port, out, secs = int(sys.argv[1]), sys.argv[2], float(sys.argv[3])
os.makedirs(out, exist_ok=True)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", port)); s.settimeout(0.5)
end = time.time() + secs
with open(os.path.join(out, "telemetry.jsonl"), "w") as f:
    while time.time() < end:
        try: d, _ = s.recvfrom(65535)
        except socket.timeout: continue
        try: o = json.loads(d)
        except Exception: f.write(json.dumps({"bad": d.decode(errors="replace")}) + "\n"); continue
        o["rx"] = time.monotonic_ns(); f.write(json.dumps(o, separators=(",", ":")) + "\n")
