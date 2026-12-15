#!/usr/bin/env python3
"""pi_recorder.py PORT OUT_DIR SECONDS - record the Pi floor's telemetry in the hub's run layout (telemetry.jsonl with
"rx" = receive CLOCK_MONOTONIC ns, meta.json), so a second hub or the capture server can replay it. Binds 0.0.0.0."""
import json, os, socket, sys, time
port, out, secs = int(sys.argv[1]), sys.argv[2], float(sys.argv[3])
os.makedirs(out, exist_ok=True)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("0.0.0.0", port)); s.settimeout(0.5)
meta = dict(run_id=os.path.basename(out.rstrip('/')), started_utc=time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), hub="pi_recorder",
            target="QNX 8.0 on a Raspberry Pi 5", targets=["qnx-pi5"], scenario="car_lean", udp="0.0.0.0:%d" % port,
            note="rx = recorder CLOCK_MONOTONIC ns at receive; t = sender clock. Brain, robots and arms ran on the Pi; the simulated world ran on a Linux machine.")
json.dump(meta, open(os.path.join(out, "meta.json"), "w"), indent=1)
end = time.time() + secs; n = 0
with open(os.path.join(out, "telemetry.jsonl"), "w") as f:
    while time.time() < end:
        try: d, _ = s.recvfrom(65535)
        except socket.timeout: continue
        for line in d.decode(errors="replace").splitlines():
            try: o = json.loads(line)
            except Exception: o = {"bad": line[:200]}
            o["rx"] = time.monotonic_ns(); f.write(json.dumps(o, separators=(",", ":")) + "\n"); n += 1
        if n % 2000 == 0: f.flush()
meta.update(lines=n, updated_utc=time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())); json.dump(meta, open(os.path.join(out, "meta.json"), "w"), indent=1)
