#!/bin/bash
# deploy_skill_qnx.sh NAME - put a QNX-built skill (cell/build/qnx-x86_64/skills/NAME, from `make skill SKILL=... TARGET=qnx`)
# into the RUNNING floor guest and start its runner, so the running vr_cell processes can use it with no restart.
# Prints "READY NAME" once the runner has attached verra/skill/NAME (QNX name_attach), else "FAILED ..." and exit 1.
# Call this BEFORE sending the brain's {"cmd":"skill"}: a cell asked to use a skill whose runner is not up counts a
# "no_answer" strike per line and switches the skill off for good after 3 (the fence's rollback).
# env: SSH_PORT (default 2240, the int1 guest), WORLD_PORT 9320, HUB_PORT 9610. Never touches the VM on port 2223.
set -u
NAME=${1:?usage: deploy_skill_qnx.sh NAME}
case "$NAME" in *[!A-Za-z0-9_]*) echo "FAILED bad name"; exit 2;; esac
SSH_PORT=${SSH_PORT:-2240}; WORLD_PORT=${WORLD_PORT:-9320}; HUB_PORT=${HUB_PORT:-9610}
[ "$SSH_PORT" = 2223 ] && { echo "FAILED refusing: port 2223 belongs to the shared VM"; exit 2; }
V=${VERRA_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}; BIN=$V/cell/build/qnx-x86_64/skills/$NAME
[ -x "$BIN" ] || { echo "FAILED no QNX build at $BIN"; exit 1; }
: "${VERRA_VM_KEY:?set VERRA_VM_KEY to the ssh key given to mkqnximage --ssh-ident (docs/QNX_BUILD_AND_RUN.md)}"; KEY=$VERRA_VM_KEY
SSHO=(-i "$KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=5)
g() { ssh "${SSHO[@]}" -p "$SSH_PORT" root@127.0.0.1 "$@"; }
gbg() { ssh -n -f "${SSHO[@]}" -p "$SSH_PORT" root@127.0.0.1 "$@" > /dev/null 2>&1; }
# v1.1: the program's own tool (skills/NAME.tool.json) is checked with the cell's own rules first; a refused tool
# deploys NOTHING. Then it goes into the guest beside the runner (the cells read it from /data/vr_cell when they first
# plan with NAME, fence it again, and confirm with a `cell tool3` event).
TJ=$V/skills/$NAME.tool.json
if [ -f "$TJ" ]; then
  CHK=$(python3 $V/cell/tools/tool3_check.py "$TJ"); echo "$CHK"
  case "$CHK" in "TOOL OK"*) ;; *) echo "FAILED tool refused, nothing deployed"; exit 1;; esac
  scp -O -q "${SSHO[@]}" -P "$SSH_PORT" "$TJ" root@127.0.0.1:/data/vr_cell/.$NAME.tool.json.tmp || { echo "FAILED copy tool into guest"; exit 1; }
  g "mv -f /data/vr_cell/.$NAME.tool.json.tmp /data/vr_cell/$NAME.tool.json" || { echo "FAILED rename tool in guest"; exit 1; }
fi
if g "ls /dev/name/local/verra/skill/$NAME" > /dev/null 2>&1; then echo "READY $NAME (runner already up)"; exit 0; fi
# copy under a temporary name, then rename inside the guest: a half-copied binary is never started
scp -O -q "${SSHO[@]}" -P "$SSH_PORT" "$BIN" root@127.0.0.1:/data/vr_cell/.$NAME.tmp || { echo "FAILED copy into guest"; exit 1; }
g "mv -f /data/vr_cell/.$NAME.tmp /data/vr_cell/$NAME && chmod +x /data/vr_cell/$NAME" || { echo "FAILED rename in guest"; exit 1; }
ENVS="VERRA_WORLD=10.0.2.2:$WORLD_PORT VERRA_HUB=10.0.2.2:$HUB_PORT"
gbg "cd /data/vr_cell && env $ENVS nohup ./$NAME --name $NAME > skill_$NAME.log 2>&1 < /dev/null &"
for i in $(seq 1 20); do
  g "ls /dev/name/local/verra/skill/$NAME" > /dev/null 2>&1 && { echo "READY $NAME"; exit 0; }
  sleep 0.5
done
echo "FAILED runner did not attach verra/skill/$NAME in 10 s:"; g "tail -5 /data/vr_cell/skill_$NAME.log" 2>/dev/null; exit 1
