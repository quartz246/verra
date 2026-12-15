#!/bin/bash
# Boot a throwaway QNX 8.0 VM (writes discarded at exit). ssh 2232, udp 9411 -> guest 9311. Settings: tools/qnx_vm_env.sh
set -e
D=$(cd "$(dirname "$0")/.." && pwd)
. "$D/tools/qnx_vm_env.sh"
SMP=${SMP:-2}
ACCEL=${ACCEL:-tcg}   # kvm = hardware virtualisation (needs rw on /dev/kvm), tcg = software emulator
if [ "$ACCEL" = kvm ]; then ACCEL_ARGS="-accel kvm -cpu host"; else ACCEL_ARGS="-accel tcg,thread=multi -cpu max"; fi
$QEMU $ACCEL_ARGS -smp $SMP -m ${MEM:-1G} -snapshot \
  -drive file="$VERRA_QNX_DISK",if=ide,id=drv0 -kernel "$VERRA_QNX_IFS" \
  -netdev user,id=net0,hostfwd=tcp:127.0.0.1:2232-:22,hostfwd=udp:127.0.0.1:9411-:9311 -device virtio-net-pci,netdev=net0 \
  -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 -display none -vga none \
  -serial file:$D/vm_serial.log -monitor none -pidfile $D/vm.pid -daemonize
echo "vm pid $(cat $D/vm.pid)"
