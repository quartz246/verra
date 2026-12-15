#!/bin/bash
# skill_gate.sh SKILL.c KIND PICKS SEEDS [GRASP]  - the gate for a skill (engineer agent or person).
# Builds SKILL.c into its own vr_skill process (Linux), then for every seed runs PICKS lines of KIND twice on the
# SIMULATED world with the shipped vr_cell (Linux build, motion none, 3 cells, fully automated): once with the
# built-in ladder only (control), once with the skill fenced in. Same seeds = same totes. Prints a table and one
# JSON line "GATE {...}" for the harness. Exit 0 if the skill ran (whatever it scored), 2 build failure.
#   e.g. skill_gate.sh skills/hose_coil_v1.c hose_coil 200 11,12
#   CONTROL_SKILL=<name>: the control arm runs that deployed skill (build/linux/skills/<name>) instead of the built-in
set -u
SRC=$1; KIND=$2; PICKS=$3; SEEDS=$4; GRASP=${5:-net}
V=${VERRA_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}; C=$V/cell
NAME=$(basename "$SRC" .c)
OFF=${OFF:-60}; export OFF   # allowed: 0, 20, 40, 60 (stays inside qnx3 ports 9510-9581)
TAG=gate_${NAME}_$$
if ! make -s -C $C skill SKILL=$(realpath "$SRC") > $C/runs/${TAG}_build.log 2>&1; then
  echo "BUILD FAILED"; cat $C/runs/${TAG}_build.log; echo "GATE {\"name\":\"$NAME\",\"build\":false}"; exit 2
fi
# v1.1: a program may ship its own tool, <NAME>.tool.json beside <NAME>.c; the cells read it from here (the control
# arm never uses it: its program has its own name)
export VERRA_TOOL3_DIR=$(dirname "$(realpath "$SRC")")
if [ -f "$VERRA_TOOL3_DIR/$NAME.tool.json" ]; then
  echo "tool: $NAME.tool.json ($(tr -d '\n' < "$VERRA_TOOL3_DIR/$NAME.tool.json" | cut -c1-160))"
  CHK=$(python3 $C/tools/tool3_check.py "$VERRA_TOOL3_DIR/$NAME.tool.json"); echo "$CHK"
  case "$CHK" in "TOOL OK"*) ;; *) R=${CHK#TOOL REFUSED: }; echo "GATE {\"name\":\"$NAME\",\"build\":true,\"tool_refused\":\"${R//\"/}\"}"; exit 3;; esac
fi
MAP=$(python3 -c "print(','.join(f'{s}:$NAME' for s in range(24)))")
RUNS=""
for S in ${SEEDS//,/ }; do
  if [ -n "${CONTROL_SKILL:-}" ]; then        # control = an already deployed skill (self-improvement rounds), not the built-in
    CMAP=$(python3 -c "print(','.join(f'{s}:$CONTROL_SKILL' for s in range(24)))")
    SKILL_BIN=$C/build/linux/skills/$CONTROL_SKILL SKILL_NAME=$CONTROL_SKILL SKILL_MAP=$CMAP \
      bash $C/tools/run_dev.sh ${TAG}_ctl_$S $PICKS 3 "--grasp $GRASP --motion none" "--seed $S --kinds $KIND" > /dev/null
  else
    bash $C/tools/run_dev.sh ${TAG}_ctl_$S $PICKS 3 "--grasp $GRASP --motion none" "--seed $S --kinds $KIND" > /dev/null
  fi
  SKILL_BIN=$C/build/linux/skills/$NAME SKILL_NAME=$NAME SKILL_MAP=$MAP \
    bash $C/tools/run_dev.sh ${TAG}_skl_$S $PICKS 3 "--grasp $GRASP --motion none" "--seed $S --kinds $KIND" > /dev/null
  RUNS="$RUNS $C/runs/${TAG}_ctl_$S $C/runs/${TAG}_skl_$S"
done
CONTROL_SKILL=${CONTROL_SKILL:-} python3 $C/tools/gate_report.py $NAME $KIND $RUNS
