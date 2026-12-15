#!/bin/bash
# floor_test.sh - end-to-end test of the brain and robot processes on Linux, no QNX needed (about 2 minutes).
# Builds brain/, runs a 12-robot floor with stand-in arms (--fake-cells) for 120 s, kills one robot process half way,
# and checks: orders get picked, no collisions, no person-rule violations, and the killed robot was restarted.
# On QNX the same code uses native message passing and the kernel's disconnect pulse; on Linux, UNIX sockets.
set -eu
cd "$(dirname "$0")/../brain"
make -s linux >/dev/null 2>&1
OUT=$(mktemp -d)
./build/linux/vr_brain --robots 12 --cells 3 --fake-cells 0.1 --scenario ecommerce --map scenarios/ecommerce.map \
    --rate 30 --stock 6 --duration 120 --summary "$OUT/summary.json" --hub 127.0.0.1:9 --cmd-port 9399 \
    --motion 0 --hold-start-s 2 > "$OUT/brain.out" 2>&1 &
BRAIN=$!
sleep 50
python3 -c 'import socket; socket.socket(socket.AF_INET, socket.SOCK_DGRAM).sendto(b"{\"cmd\":\"kill\",\"robot\":3}", ("127.0.0.1", 9399))'
wait $BRAIN
python3 - "$OUT/summary.json" <<'PY'
import json, sys
s = json.load(open(sys.argv[1]))
checks = [("orders picked", s["lines_done"] > 0), ("no collisions", s["collisions"] == 0),
          ("no person-rule violations", s["person_violations"] == 0), ("killed robot restarted", s["restarts"] >= 1)]
for name, ok in checks: print(("PASS " if ok else "FAIL ") + name)
print("lines %d, orders %d, collisions %d, restarts %d" % (s["lines_done"], s["orders_done"], s["collisions"], s["restarts"]))
sys.exit(0 if all(ok for _, ok in checks) else 1)
PY
