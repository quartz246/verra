#!/bin/bash
# eval_ab.sh NAME PICKS KINDS SEED  - A/B of the grasp choice on the shipped vr_cell binary (Linux build):
# same world seed (same initial totes), held-out kinds only, rule arm then net arm, no help (ladder L1, L2, L4),
# no motion (--motion none: grasp evaluation only, said in every pick record).
V=${VERRA_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}; NAME=$1; PICKS=$2; KINDS=$3; SEED=$4
for ARM in ${ARMS:-rule net}; do
  bash $V/cell/tools/run_dev.sh ${NAME}_$ARM $PICKS 3 "--grasp $ARM --motion none --no-help" "--seed $SEED --kinds $KINDS" > /dev/null
  python3 $V/cell/tools/ab_report.py $V/cell/runs/${NAME}_$ARM
done | tee $V/cell/runs/${NAME}_report.txt
