#!/bin/bash
# int1_sync.sh - runs on the host next to an int1 guest (started by run_int1_qnx.sh):
#  1. every second: copy new/changed brain/scenarios/*.map (and world/scenarios/*.json) into the guest's /tmp/int1/
#     so a floor drawn in the layout builder is there before the hub sends the scenario command
#  2. watch the brain's log: when a scenario restart changes the number of cells, restart qnx3's vr_cell processes
#     in the guest with the new count (killed by PID, started with qnx3's own line)
# env: SSH_PORT R B V WORLD_PORT HUB_PORT GRASP CELLS FAKE
set -u
: "${VERRA_VM_KEY:?set VERRA_VM_KEY to the ssh key given to mkqnximage --ssh-ident (docs/QNX_BUILD_AND_RUN.md)}"; KEY=$VERRA_VM_KEY
SSHO=(-i "$KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=5)
g() { ssh "${SSHO[@]}" -p "$SSH_PORT" root@127.0.0.1 "$@"; }
gbg() { ssh -n -f "${SSHO[@]}" -p "$SSH_PORT" root@127.0.0.1 "$@" > /dev/null 2>&1; }
put() { scp -O -q "${SSHO[@]}" -P "$SSH_PORT" "$@"; }
declare -A SEEN
cells_now=$CELLS
start_cells() {
    local n=$1
    ENVS="VERRA_WORLD=10.0.2.2:$WORLD_PORT VERRA_HUB=10.0.2.2:$HUB_PORT VERRA_GRASP=$GRASP"
    for pid in $(g "pidin -F '%a %N' 2>/dev/null" | awk '$2 ~ /vr_cell/ {print $1}' | sort -u); do g "kill $pid" 2>/dev/null; done
    sleep 1
    for c in $(seq 0 $((n - 1))); do
        gbg "cd /data/vr_cell && env $ENVS nohup ./vr_cell --cell $c --grasp $GRASP --motion rt --program /data/vr_cell/program.txt > cell$c.log 2>&1 < /dev/null &"
    done
    echo "$(date +%T) cells restarted: $n" >> "$R/sync.log"
}
while true; do
    for f in "$B"/scenarios/*.map "$V"/world/scenarios/*.json; do
        [ -f "$f" ] || continue
        m=$(stat -c %Y "$f")
        if [ "${SEEN[$f]:-}" != "$m" ]; then
            if put "$f" root@127.0.0.1:/tmp/int1/ 2>/dev/null; then SEEN[$f]=$m; echo "$(date +%T) synced $(basename "$f")" >> "$R/sync.log"; fi
        fi
    done
    if [ "$FAKE" = 0 ]; then
        line=$(grep "scenario: restarting in place" "$R/brain.log" 2>/dev/null | tail -1)
        if [ -n "$line" ]; then
            n=$(echo "$line" | sed -n 's/.* \([0-9]*\) cells$/\1/p')
            if [ -n "$n" ] && [ "$n" != "$cells_now" ]; then start_cells "$n"; cells_now=$n; fi
        fi
    fi
    sleep 1
done
