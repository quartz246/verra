#!/bin/bash
# qnx_vm_env.sh - sourced by the QNX VM scripts. Every machine-specific path is a setting; nothing is hard-coded.
#
#   VERRA_QNX_IMG   folder made by mkqnximage (QNX SDP 8.0) that holds ifs.bin and disk-qemu.vmdk   (required)
#   VERRA_QNX_IFS   boot image             (default: $VERRA_QNX_IMG/ifs.bin)
#   VERRA_QNX_DISK  guest disk             (default: $VERRA_QNX_IMG/disk-qemu.vmdk)
#   VERRA_VM_KEY    ssh private key whose public half was given to mkqnximage --ssh-ident   (required)
#   VERRA_QEMU      qemu binary and flags  (default: qemu-system-x86_64 from your PATH)
# See docs/QNX_BUILD_AND_RUN.md for how to make the image. The QNX images are not part of this repository.
_verra_die() { echo "qnx_vm_env: $*" >&2; echo "qnx_vm_env: see docs/QNX_BUILD_AND_RUN.md" >&2; exit 2; }
[ -n "${VERRA_QNX_IMG:-}${VERRA_QNX_IFS:-}" ] || _verra_die "set VERRA_QNX_IMG to the mkqnximage output folder (it holds ifs.bin and disk-qemu.vmdk)"
VERRA_QNX_IFS=${VERRA_QNX_IFS:-$VERRA_QNX_IMG/ifs.bin}
VERRA_QNX_DISK=${VERRA_QNX_DISK:-$VERRA_QNX_IMG/disk-qemu.vmdk}
[ -f "$VERRA_QNX_IFS" ]  || _verra_die "boot image not found: $VERRA_QNX_IFS"
[ -f "$VERRA_QNX_DISK" ] || _verra_die "guest disk not found: $VERRA_QNX_DISK"
[ -n "${VERRA_VM_KEY:-}" ] && [ -f "$VERRA_VM_KEY" ] || _verra_die "set VERRA_VM_KEY to the ssh private key given to mkqnximage --ssh-ident"
QEMU=${VERRA_QEMU:-qemu-system-x86_64}
command -v ${QEMU%% *} >/dev/null 2>&1 || _verra_die "qemu not found ($QEMU): install qemu-system-x86 or set VERRA_QEMU"
VM_SSHO=(-i "$VERRA_VM_KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10)
