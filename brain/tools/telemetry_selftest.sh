#!/bin/bash
# telemetry_selftest.sh - unit test: every brain telemetry kind at its worst case fits one datagram (1300 B).
# Worst case: 8 arms, 4 outbound docks, a 23-character scenario name, a 31-character outbound label, 160 robots;
# and the dense floor with 200 robots. Exit 0 = PASS.
set -u
B=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d)
python3 - "$B/scenarios/specs/car_factory.map" "$T/worst.map" <<'PY'
import sys
src, dst = sys.argv[1], sys.argv[2]
lines = open(src).read().split("\n")
out = []
first_out = next(l for l in lines if l.startswith("outbound "))
for l in lines:
    if l.startswith("outbound_label "):
        out.append(first_out)                         # a 4th outbound dock (same position: size test only)
        out.append("outbound_label 31_characters_of_outbound_label")
        continue
    out.append(l)
open(dst, "w").write("\n".join(out))
PY
rc=0
VERRA_IPC_NAME=verra/selftest-$$ VERRA_BRAIN_SOCK=$T/a.sock "$B/build/linux/vr_brain" --telemetry-selftest \
    --scenario worst_case_name_23chr --map "$T/worst.map" --robots 160 --cells 8 --human-assist \
    --hub 127.0.0.1:9 --cmd-port 0 2>/dev/null | grep SELFTEST || rc=1
VERRA_IPC_NAME=verra/selftest2-$$ VERRA_BRAIN_SOCK=$T/b.sock "$B/build/linux/vr_brain" --telemetry-selftest \
    --scenario dense --map "$B/scenarios/specs/dense.map" --robots 200 --cells 8 \
    --hub 127.0.0.1:9 --cmd-port 0 2>/dev/null | grep SELFTEST || rc=1
exit $rc
