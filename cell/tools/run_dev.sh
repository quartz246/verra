#!/bin/bash
# run_dev.sh NAME PICKS CELLS "VR_CELL ARGS" [WORLD ARGS]  - qnx3's cell-only dev loop on Linux:
# worldsim + dev_hub + fake_brain + scripted_operator + CELLS vr_cell processes. Dev ports 95xx.
# Output: cell/runs/NAME/{telemetry.jsonl,frames/,*.log,summary.txt}
set -u
NAME=$1; PICKS=$2; CELLS=$3; CARGS=$4; WARGS=${5:-}
V=${VERRA_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}; R=$V/cell/runs/$NAME
rm -rf "$R"; mkdir -p "$R/frames"
OFF=${OFF:-0}
case $OFF in 0|20|40|60) ;; *) echo "run_dev: OFF must be 0, 20, 40 or 60 (qnx3 ports 9510-9581 only)"; exit 2;; esac
#                   port offset so two dev runs can share the machine: 0 -> 9510/9511/9520/9521, 20 -> 9530/9531/9540/9541
HP=$((9510+OFF)); CP=$((9511+OFF)); WP=$((9520+OFF)); XP=$((9521+OFF))
export VERRA_SAVE_FRAMES=${VERRA_SAVE_FRAMES:-0}   # dev runs: no frame files unless asked (vr_cell saves by default on the floor)
export VERRA_RUN=$R VERRA_HUB=127.0.0.1:$HP VERRA_WORLD=127.0.0.1:$WP VERRA_BRAIN_SOCK=/tmp/qnx3-brain$OFF.sock
python3 $V/cell/tools/dev_hub.py --port $HP --run $R $([ -n "${JOINTS_ON:-}" ] || echo --joints-off) > $R/hub.log 2>&1 & P1=$!
python3 $V/world/worldsim.py --port $WP --ctl 127.0.0.1:$XP --hub 127.0.0.1:$HP --run $R $WARGS > $R/world.log 2>&1 & P2=$!
sleep 1.5
python3 $V/cell/tools/scripted_operator.py --run $R --udp 127.0.0.1:$CP --delay 1.0 > $R/op.log 2>&1 & P3=$!
$V/cell/build/linux/fake_brain --picks $PICKS --cmd $CP --report 50 ${BRAIN_SKILL:+--skill $BRAIN_SKILL} > $R/brain.log 2>&1 & P4=$!
sleep 0.3
if [ -n "${SKILL_BIN:-}" ]; then     # optional skill process: SKILL_BIN=path SKILL_NAME=name SKILL_MAP="sku:name,..."
  export VERRA_SKILL_DIR=/tmp/qnx3-skill$OFF VERRA_SKILL_MAP=$SKILL_MAP; mkdir -p $VERRA_SKILL_DIR
  $SKILL_BIN --name $SKILL_NAME > $R/skill.log 2>&1 & P5=$!; sleep 0.3
fi
if [ -n "${SKILL_BINS:-}" ]; then    # several skills at once: SKILL_BINS="path:name path:name" SKILL_MAP="sku:name,..."
  export VERRA_SKILL_DIR=/tmp/qnx3-skill$OFF VERRA_SKILL_MAP=$SKILL_MAP; mkdir -p $VERRA_SKILL_DIR
  for PN in $SKILL_BINS; do ${PN%%:*} --name ${PN##*:} > $R/skill_${PN##*:}.log 2>&1 & P5="${P5:-} $!"; done; sleep 0.3
fi
CELLP=""
for c in $(seq 0 $((CELLS-1))); do ${VR_CELL_BIN:-$V/cell/build/linux/vr_cell} --cell $c --quiet $CARGS > $R/cell$c.log 2>&1 & CELLP="$CELLP $!"; done
echo "pids hub=$P1 world=$P2 op=$P3 brain=$P4 cells=$CELLP" > $R/pids
wait $P4
sleep 1; kill $CELLP $P3 $P2 $P1 ${P5:-} 2>/dev/null
python3 $V/cell/tools/summarize.py $R > $R/summary.txt; cat $R/summary.txt
