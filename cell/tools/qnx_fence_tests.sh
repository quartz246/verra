#!/bin/bash
# QNX 8.0 (own virtual machine) skill path + fence tests, rt motion, 1 cell, gear shafts:
# no skill / the agent-written shaft_v1 / a CPU-burning skill / a crashing skill / an out-of-range skill.
V=${VERRA_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}
MAP=$(python3 -c "print(\",\".join(f\"{s}:X\" for s in range(24)))")
bash $V/cell/tools/run_qnx.sh qfence4_none 10 1 "--grasp net --motion rt" "--seed 41 --kinds shaft"
for SK in shaft_v2 bad_sleep bad_crash bad_range; do
  SKILL_NAME=$SK SKILL_MAP=${MAP//X/$SK} bash $V/cell/tools/run_qnx.sh qfence4_$SK 10 1 "--grasp net --motion rt" "--seed 41 --kinds shaft"
done
