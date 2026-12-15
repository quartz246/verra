#!/bin/bash
# vm_put.sh <local files...>  -> /tmp/verra/ in the guest
. "$(cd "$(dirname "$0")" && pwd)/qnx_vm_env.sh"
ssh "${VM_SSHO[@]}" -p ${VM_SSH_PORT:-2232} root@127.0.0.1 "mkdir -p /tmp/verra"
exec scp -O "${VM_SSHO[@]}" -P ${VM_SSH_PORT:-2232} "$@" root@127.0.0.1:/tmp/verra/
