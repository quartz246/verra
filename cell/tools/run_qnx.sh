#!/bin/bash
# run_qnx.sh NAME PICKS CELLS "VR_CELL ARGS" [WORLD ARGS] - cells on QNX (own QNX 8.0 virtual machine, ssh 2233), world/hub/operator
# on the Linux host (hub 9513, world 9522, ctl 9523). Guest reaches the host at 10.0.2.2; help answers go host:9512 -> guest:9511.
set -u
NAME=$1; PICKS=$2; CELLS=$3; CARGS=$4; WARGS=${5:-}
V=${VERRA_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}; R=$V/cell/runs/$NAME
S="ssh -n -i ${VERRA_VM_KEY:?set VERRA_VM_KEY (docs/QNX_BUILD_AND_RUN.md)} -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -p 2233 root@127.0.0.1"
rm -rf "$R"; mkdir -p "$R/frames"
# leftovers from an earlier run in the guest: stop them by PID (this VM runs only our processes)
for P in $($S "pidin -f an | grep -E 'vr_cell|fake_brain|skills|_v1|bad_' | grep -v grep" | awk '{print $1}'); do $S "kill $P" ; done
sleep 1
scp -q -i ${VERRA_VM_KEY:?set VERRA_VM_KEY (docs/QNX_BUILD_AND_RUN.md)} -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -P 2233 \
    $V/cell/build/qnx-x86_64/vr_cell $V/cell/build/qnx-x86_64/fake_brain $V/cell/program.txt root@127.0.0.1:/data/vr_cell/
SK=""
if [ -n "${SKILL_NAME:-}" ]; then      # optional: SKILL_NAME=name SKILL_MAP="sku:name,..." (QNX build of the skill)
  scp -q -i ${VERRA_VM_KEY:?set VERRA_VM_KEY (docs/QNX_BUILD_AND_RUN.md)} -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -P 2233 \
      $V/cell/build/qnx-x86_64/skills/$SKILL_NAME root@127.0.0.1:/data/vr_cell/
  SK="(./$SKILL_NAME --name $SKILL_NAME > skill.log 2>&1 &); sleep 0.5; export VERRA_SKILL_MAP=$SKILL_MAP;"
fi
python3 $V/cell/tools/dev_hub.py --port 9513 --run $R > $R/hub.log 2>&1 & P1=$!
python3 $V/world/worldsim.py --port 9522 --ctl 127.0.0.1:9523 --hub 127.0.0.1:9513 --run $R $WARGS > $R/world.log 2>&1 & P2=$!
sleep 1.5
python3 $V/cell/tools/scripted_operator.py --run $R --udp 127.0.0.1:9512 --delay 1.0 > $R/op.log 2>&1 & P3=$!
$S "cd /data/vr_cell && $SK (./fake_brain --picks $PICKS --cmd 9511 --report 10 > fb.log 2>&1 &); sleep 1; \
    for c in \$(seq 0 $((CELLS-1))); do (VERRA_WORLD=10.0.2.2:9522 VERRA_HUB=10.0.2.2:9513 ./vr_cell --cell \$c --quiet --program program.txt $CARGS > cell\$c.log 2>&1 &); done; echo started"
while $S "pidin | grep -q '[f]ake_brain'"; do sleep 5; done
sleep 2
$S "cat /data/vr_cell/fb.log; cat /data/vr_cell/cell0.log; cat /data/vr_cell/skill.log 2>/dev/null; pidin | grep -E 'vr_cell|${SKILL_NAME:-none}|fake_brain'" > $R/qnx.log
sleep 2; kill $P3 $P2 $P1 2>/dev/null
python3 $V/cell/tools/summarize.py $R > $R/summary.txt; cat $R/qnx.log $R/summary.txt
