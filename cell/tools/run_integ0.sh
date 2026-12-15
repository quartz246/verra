#!/bin/bash
# integration (Linux builds): worldsim + CELLS vr_cell against qnx2's vr_brain (/tmp/verra-brain.sock) and qnx4's hub.
# Optional: SCEN=car_factory (world start scenario; the hub can still switch it), SKILL_NAME=shaft_v1
#           SKILL_MAP="7:shaft_v1,15:shaft_v1,23:shaft_v1" (until the brain passes skills), CELLS=3
V=${VERRA_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}; L=$V/cell/runs/integ0_logs; mkdir -p $L
export VERRA_HUB=127.0.0.1:9610 VERRA_WORLD=127.0.0.1:9320 VERRA_BRAIN_SOCK=/tmp/verra-brain.sock VERRA_GRASP=net
python3 $V/world/worldsim.py --port 9320 --ctl 127.0.0.1:9621 --hub 127.0.0.1:9610 --scenario ${SCEN:-ecommerce} --seed 1 > $L/world.log 2>&1 &
echo "world $!" > $L/pids
if [ -n "${SKILL_NAME:-}" ]; then
  export VERRA_SKILL_DIR=/tmp/verra-skills VERRA_SKILL_MAP=$SKILL_MAP; mkdir -p $VERRA_SKILL_DIR
  $V/cell/build/linux/skills/$SKILL_NAME --name $SKILL_NAME > $L/skill.log 2>&1 &
  echo "skill $!" >> $L/pids
fi
sleep 1.5
for c in $(seq 0 $((${CELLS:-3}-1))); do
  $V/cell/build/integ_v20b/vr_cell --cell $c --grasp net --motion rt --program $V/cell/program.txt > $L/cell$c.log 2>&1 &
  echo "cell$c $!" >> $L/pids
done
wait
