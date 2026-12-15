#!/bin/bash
# run_int1_qnx.sh - integration 1: the live floor on QNX 8.0 (QEMU TCG emulator).
# One private QNX guest runs vr_brain, the robot processes and the vr_cell processes, all talking by QNX
# native message passing (name_attach "verra/brain" is local to one OS, so they share the guest).
# worldsim and the hub stay on this Linux host; the guest reaches them at 10.0.2.2.
#
#   tools/run_int1_qnx.sh start      boot + copy + launch (idempotent: refuses if already up)
#   tools/run_int1_qnx.sh stop       stop the guest (writes are discarded: -snapshot)
#   tools/run_int1_qnx.sh status     processes in the guest + last log lines
# env (defaults): ROBOTS=12 CELLS=3 HUB_PORT=9610 WORLD_PORT=9320 CMD_PORT=9611 SSH_PORT=2240 SMP=4 MEM=2G
#                 SCENARIO=ecommerce RATE=30 FAKE=0 (1 = brain's --fake-cells instead of qnx3's vr_cell) GRASP=net
set -u
B=$(cd "$(dirname "$0")/.." && pwd); V=$(cd "$B/.." && pwd)
ROBOTS=${ROBOTS:-12} CELLS=${CELLS:-3} HUB_PORT=${HUB_PORT:-9610} WORLD_PORT=${WORLD_PORT:-9320} CMD_PORT=${CMD_PORT:-9611}
SSH_PORT=${SSH_PORT:-2240} SMP=${SMP:-4} MEM=${MEM:-2G} ACCEL=${ACCEL:-tcg} SCENARIO=${SCENARIO:-ecommerce} RATE=${RATE:-30} FAKE=${FAKE:-0} GRASP=${GRASP:-net}
RUN=${RUN:-int1}; R=$B/runs/$RUN; mkdir -p "$R"
[ "$SSH_PORT" = 2223 ] && { echo "refusing: port 2223 belongs to the shared VM"; exit 2; }
. "$B/tools/qnx_vm_env.sh"          # VERRA_QNX_IMG, VERRA_VM_KEY, VERRA_QEMU (see docs/QNX_BUILD_AND_RUN.md)
SSHO=("${VM_SSHO[@]}")
g() { ssh "${SSHO[@]}" -p "$SSH_PORT" root@127.0.0.1 "$@"; }
gbg() { ssh -n -f "${SSHO[@]}" -p "$SSH_PORT" root@127.0.0.1 "$@" > /dev/null 2>&1; }      # start a guest process and return
put() { scp -O -q "${SSHO[@]}" -P "$SSH_PORT" "$@"; }

case "${1:-start}" in
stop)
    VP=$(cat "$R/vm.pid" 2>/dev/null); [ -n "$VP" ] && kill "$VP" 2>/dev/null && echo "stopped guest pid $VP"
    [ -f "$R/tails.pid" ] && kill $(cat "$R/tails.pid") 2>/dev/null; rm -f "$R/vm.pid" "$R/tails.pid"; exit 0 ;;
status)
    g "pidin -F '%a %b %N %p %J' 2>/dev/null | egrep 'vr_|shaft|PID' | head -40; tail -3 /tmp/int1/brain.log" ; exit 0 ;;
esac

if [ -f "$R/vm.pid" ] && kill -0 "$(cat "$R/vm.pid")" 2>/dev/null; then echo "int1 guest already up (pid $(cat "$R/vm.pid"))"; exit 1; fi
if ss -lun | grep -q "127.0.0.1:$CMD_PORT \|0.0.0.0:$CMD_PORT \|\*:$CMD_PORT "; then
    echo "UDP $CMD_PORT is in use on the host (another brain?): stop it first or set CMD_PORT"; exit 1; fi
if [ "$ACCEL" = kvm ]; then
    [ -r /dev/kvm ] && [ -w /dev/kvm ] || { echo "ACCEL=kvm but /dev/kvm is not read/write for $(id -un)"; exit 1; }
    ACCEL_ARGS="-accel kvm -cpu host"; EMU="QEMU KVM (hardware virtualisation) -smp $SMP -m $MEM"
else
    ACCEL_ARGS="-accel tcg,thread=multi -cpu max"; EMU="QEMU TCG -smp $SMP -m $MEM (no KVM); timing is emulator timing, not QNX quality"
fi
# v2.1: the world runs the same scenario and seed as the brain, with finite stock (qnx3's script; stops it by PID)
if [ "${WORLD_RESTART:-1}" = 1 ]; then
    FINITE=${FINITE:-1} bash "$V/cell/tools/restart_world.sh" "$SCENARIO" "${SEED:-1}" || { echo "world restart failed"; exit 1; }
fi
echo "$(date +%T) booting QNX guest ($ACCEL): smp $SMP, $MEM, ssh $SSH_PORT, hub 10.0.2.2:$HUB_PORT, world 10.0.2.2:$WORLD_PORT, cmd 127.0.0.1:$CMD_PORT -> guest 9311"
$QEMU $ACCEL_ARGS -smp "$SMP" -m "$MEM" -snapshot \
  -drive file="$VERRA_QNX_DISK",if=ide,id=drv0 -kernel "$VERRA_QNX_IFS" \
  -netdev user,id=net0,hostfwd=tcp:127.0.0.1:$SSH_PORT-:22,hostfwd=udp:127.0.0.1:$CMD_PORT-:9311 -device virtio-net-pci,netdev=net0 \
  -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 -display none -vga none \
  -serial file:"$R/serial.log" -monitor none -pidfile "$R/vm.pid" -daemonize || { echo "qemu failed"; exit 1; }
for i in $(seq 1 90); do g true 2>/dev/null && break; sleep 2; done
g true || { echo "guest ssh did not come up in 180 s"; exit 1; }
echo "$(date +%T) guest up: $(g uname -a)"
g "mkdir -p /tmp/int1/skills"
put "$B/build/qnx-x86_64/vr_brain" "$B/build/qnx-x86_64/vr_robot" "$B/scenarios/$SCENARIO.map" root@127.0.0.1:/tmp/int1/
put "$B"/scenarios/*.map root@127.0.0.1:/tmp/int1/
ls "$V"/world/scenarios/*.json >/dev/null 2>&1 && put "$V"/world/scenarios/*.json root@127.0.0.1:/tmp/int1/
if [ "$FAKE" = 0 ]; then                       # qnx3's files, where qnx3 runs them
    g "mkdir -p /data/vr_cell"
    put "$V/cell/build/qnx-x86_64/vr_cell" "$V/cell/program.txt" root@127.0.0.1:/data/vr_cell/
    ls "$V/cell/build/qnx-x86_64/skills/"* >/dev/null 2>&1 && put "$V/cell/build/qnx-x86_64/skills/"* root@127.0.0.1:/data/vr_cell/
fi
CELLARG=""; [ "$FAKE" = 1 ] && CELLARG="--fake-cells 0.07 --pick-s 7"
KINDS=""
echo "$(date +%T) starting vr_brain ($ROBOTS robots, $CELLS cells, scenario $SCENARIO)"
gbg "cd /tmp/int1 && VERRA_WORLD_DIR=/tmp/int1 nohup ./vr_brain --robots $ROBOTS --cells $CELLS --scenario $SCENARIO --map $SCENARIO.map $KINDS $CELLARG ${BRAIN_EXTRA:-} \
   --rate $RATE --hub 10.0.2.2:$HUB_PORT --cmd-port 9311 --target $( [ "$ACCEL" = kvm ] && echo qnx-kvm || echo qnx-qemu ) --robot-prio 20 --ipc-prio 21 --main-prio 15 --motion ${MOTION:-1} --hold-start-s ${HOLD:-35} \
   > brain.out 2> brain.log < /dev/null &"
for i in $(seq 1 30); do g "ls /dev/name/local/verra/brain" >/dev/null 2>&1 && break; sleep 1; done
g "ls /dev/name/local/verra/brain" >/dev/null 2>&1 && echo "$(date +%T) verra/brain is attached (name_attach)" || echo "WARNING: verra/brain not attached yet"
if [ "$FAKE" = 0 ]; then
    # qnx3's launch line (arm loop SCHED_FIFO 50; robots 20, brain IPC thread 21, brain main thread default 10)
    ENVS="VERRA_WORLD=10.0.2.2:$WORLD_PORT VERRA_HUB=10.0.2.2:$HUB_PORT VERRA_GRASP=$GRASP"
    for sk in $(g "cd /data/vr_cell && ls" | grep -v -e vr_cell -e program.txt -e '\.log$' -e '\.out$'); do
        gbg "cd /data/vr_cell && env $ENVS nohup ./$sk --name $sk > skill_$sk.log 2>&1 < /dev/null &"
        echo "$(date +%T) started skill runner $sk"
    done
    for c in $(seq 0 $((CELLS - 1))); do
        gbg "cd /data/vr_cell && env $ENVS nohup ./vr_cell --cell $c --grasp $GRASP --motion rt --program /data/vr_cell/program.txt > cell$c.log 2>&1 < /dev/null &"
        echo "$(date +%T) started vr_cell $c"
    done
fi
# stream the guest logs to the host run folder
for f in /tmp/int1/brain.log /tmp/int1/brain.out $( [ "$FAKE" = 0 ] && for c in $(seq 0 $((CELLS - 1))); do echo /data/vr_cell/cell$c.log; done ); do
    nohup ssh -n "${SSHO[@]}" -p "$SSH_PORT" root@127.0.0.1 "tail -F $f" >> "$R/$(basename $f)" 2>/dev/null &
    echo $! >> "$R/tails.pid"                  # stopped by PID, never by name
done
# keep the guest's floors in step with the host's, restart cells when a scenario changes their number
SSH_PORT=$SSH_PORT R=$R B=$B V=$V WORLD_PORT=$WORLD_PORT HUB_PORT=$HUB_PORT GRASP=$GRASP CELLS=$CELLS FAKE=$FAKE \
    nohup bash "$B/tools/int1_sync.sh" > /dev/null 2>&1 < /dev/null &
echo $! >> "$R/tails.pid"
cat > "$R/meta.json" <<META
{"run":"$RUN","started":"$(date -Is)","target":"$( [ "$ACCEL" = kvm ] && echo qnx-kvm || echo qnx-qemu )","emulator":"$EMU","motion":${MOTION:-1},
 "robots":$ROBOTS,"cells":$CELLS,"fake_cells":$FAKE,"scenario":"$SCENARIO","hub":"10.0.2.2:$HUB_PORT","world":"10.0.2.2:$WORLD_PORT","cmd":"127.0.0.1:$CMD_PORT",
 "brain_sha256":"$(sha256sum "$B/build/qnx-x86_64/vr_brain" | cut -c1-16)","cell_sha256":"$( [ "$FAKE" = 0 ] && sha256sum "$V/cell/build/qnx-x86_64/vr_cell" | cut -c1-16)"}
META
sleep 5
g "pidin -F '%a %b %N %p %J' 2>/dev/null | egrep 'vr_' | head -5; echo ...; pidin -F '%N' | grep -c vr_robot" 
echo "$(date +%T) int1 running; logs in $R; stop with: $0 stop"
