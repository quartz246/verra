#!/bin/bash
# repro_cells.sh <brain binary> <out dir> : real vr_cell processes (qnx3's Linux build) + a private worldsim on
# qnx2 ports (hub 9410, world 9420/9421, cmd 9412); 70 s on ecommerce, then a scenario switch to car_factory
# while picks are in progress, then 120 s more. Prints lines done before/after the switch.
set -u
BIN=$1; R=$2; V=${VERRA_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}
rm -rf "$R"; mkdir -p "$R/frames"
export VERRA_IPC_NAME=verra/brain-qnx2 VERRA_BRAIN_SOCK=/tmp/verra-brain-qnx2.sock VERRA_HUB=127.0.0.1:9410 VERRA_WORLD=127.0.0.1:9420 VERRA_RUN=$R
export VERRA_MAP_DIR=$V/brain/scenarios VERRA_WORLD_DIR=$V/world/scenarios
python3 $V/brain/tools/udp_sink.py 9410 $R 200 & PS=$!
python3 $V/world/worldsim.py --port 9420 --ctl 127.0.0.1:9421 --hub 127.0.0.1:9410 --run $R > $R/world.log 2>&1 & PW=$!
sleep 1.5
$BIN --robots 12 --cells 3 --rate 30 --hub 127.0.0.1:9410 --cmd-port 9412 > $R/brain.out 2> $R/brain.log & PB=$!
sleep 1
CP=""; for c in 0 1 2; do $V/cell/build/linux/vr_cell --cell $c --quiet --grasp net --motion rt --program $V/cell/program.txt > $R/cell$c.log 2>&1 & CP="$CP $!"; done
sleep 70
python3 $V/brain/tools/send_cmd.py 127.0.0.1:9412 '{"cmd":"scenario","name":"car_factory","robots":12,"seed":3,"specs":{"cells":3,"orders_per_min":30}}'
sleep 120
kill $CP $PW 2>/dev/null; kill -TERM $PB 2>/dev/null; sleep 3; kill $PS 2>/dev/null   # by PID (exec keeps the PID)
python3 - "$R" <<'PY'
import json, sys
R = sys.argv[1]; before = after = None; switched = False; picks = 0
for l in open(R + "/telemetry.jsonl"):
    o = json.loads(l)
    if o.get("k") == "scenario" and o.get("ok"): switched = True
    if o.get("k") == "metric":
        if not switched: before = o["lines_done"]
        else: after = o["lines_done"]
    if o.get("k") == "pick" and o.get("src") == "cell": picks += 1
print(f"lines_done before switch {before}, after switch (new brain) {after}, cell picks total {picks}")
PY
