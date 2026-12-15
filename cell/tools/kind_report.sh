#!/bin/bash
# kind_report.sh KIND N [SEED] [OUT] - field data for the engineer agent: what a field engineer would see, no truth.
# Runs N lines of KIND with the shipped vr_cell (Linux build, built-in ladder, net chooser, motion none) on the
# SIMULATED world, saving every camera frame the cell planned on. Writes OUT (default cell/field/KIND_SEED/):
#   frames/*.f32   float32 heights (z up, metres), row-major, row j = y increasing, NaN = no return
#   frames.json    geometry of every frame (w, h, x0, y0, res, zfloor, tote bounds) and which line/attempt used it
#   attempts.jsonl one line per grasp attempt: line, layer, tool, method, x, y, z, yaw, open, held (true/false), frame
#   lines.jsonl    one line per order line: ok, layer finished, tries, tool, nudged, exception
#   README.md      the above in words
# No item truth: no item poses, no miss reasons (a vacuum gauge / gripper does not know why), only held or not.
set -u
KIND=$1; N=$2; SEED=${3:-31}
V=${VERRA_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}; C=$V/cell
OUT=${4:-$C/field/${KIND}_$SEED}
# SKILL=<name>: run with that deployed skill (build/linux/skills/<name>) so the field data shows what still fails
if [ -n "${SKILL:-}" ]; then
  export SKILL_BIN=$C/build/linux/skills/$SKILL SKILL_NAME=$SKILL SKILL_MAP=$(python3 -c "print(','.join(f'{s}:$SKILL' for s in range(24)))")
fi
OFF=${OFF:-40} VERRA_SAVE_FRAMES=1 bash $C/tools/run_dev.sh field_${KIND}_$SEED $N 3 "--grasp net --motion none" "--seed $SEED --kinds $KIND" > /dev/null
python3 $C/tools/kind_report.py $C/runs/field_${KIND}_$SEED "$OUT" "$KIND" "${SKILL:-builtin}"
