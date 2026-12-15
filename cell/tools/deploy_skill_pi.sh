#!/bin/bash
# deploy_skill_pi.sh NAME - qnx2 Dec 14: the Pi 5 twin of cell/tools/deploy_skill_qnx.sh. Puts the aarch64 skill
# (cell/build/qnx-aarch64le/skills/NAME, from `make skill SKILL=... TARGET=qnx-arm`) and its tool (skills/NAME.tool.json,
# checked first with the cell's own rules) on the Pi beside the cells, starts its runner, prints "READY NAME" once the runner
# has attached verra/skill/NAME, else "FAILED ...". Run on the Linux host next to the Pi. Send the brain's {"cmd":"skill"} only after READY.
set -u
NAME=${1:?usage: deploy_skill_pi.sh NAME}
case "$NAME" in *[!A-Za-z0-9_]*) echo "FAILED bad name"; exit 2;; esac
V=${VERRA_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}; BIN=$V/cell/build/qnx-aarch64le/skills/$NAME; D=/data/home/qnxuser/verra
[ -x "$BIN" ] || { echo "FAILED no Pi build at $BIN"; exit 1; }
SSHO=(-i "$HOME/.ssh/pi5_key" -o UserKnownHostsFile=/tmp/pi_known -o LogLevel=ERROR -o ConnectTimeout=5)
PI=qnxuser@${PI_HOST:-pi.local}
g() { ssh "${SSHO[@]}" "$PI" "$@" 2>&1 | grep -v -i -e post-quantum -e "store now" -e upgraded; return ${PIPESTATUS[0]}; }
TJ=$V/skills/$NAME.tool.json
if [ -f "$TJ" ]; then
  CHK=$(python3 $V/cell/tools/tool3_check.py "$TJ"); echo "$CHK"
  case "$CHK" in "TOOL OK"*) ;; *) echo "FAILED tool refused, nothing deployed"; exit 1;; esac
  scp -O -q "${SSHO[@]}" "$TJ" "$PI:$D/.$NAME.tool.json.tmp" || { echo "FAILED copy tool"; exit 1; }
  g "mv -f $D/.$NAME.tool.json.tmp $D/$NAME.tool.json" >/dev/null || { echo "FAILED rename tool"; exit 1; }
fi
if g "ls /dev/name/local/verra/skill/$NAME" > /dev/null 2>&1; then echo "READY $NAME (runner already up)"; exit 0; fi
scp -O -q "${SSHO[@]}" "$BIN" "$PI:$D/.$NAME.tmp" || { echo "FAILED copy"; exit 1; }
g "mv -f $D/.$NAME.tmp $D/$NAME && chmod +x $D/$NAME" >/dev/null || { echo "FAILED rename"; exit 1; }
ssh -n -f "${SSHO[@]}" "$PI" "cd $D && env VERRA_WORLD=127.0.0.1:9720 VERRA_HUB=127.0.0.1:9710 nohup ./$NAME --name $NAME > skill_$NAME.log 2>&1 < /dev/null &" > /dev/null 2>&1
for i in $(seq 1 20); do
  g "ls /dev/name/local/verra/skill/$NAME" > /dev/null 2>&1 && { echo "READY $NAME"; exit 0; }
  sleep 0.5
done
echo "FAILED runner did not attach verra/skill/$NAME in 10 s:"; g "tail -5 $D/skill_$NAME.log"; exit 1
