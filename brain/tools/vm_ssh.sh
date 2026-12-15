#!/bin/bash
. "$(cd "$(dirname "$0")" && pwd)/qnx_vm_env.sh"
exec ssh "${VM_SSHO[@]}" -p ${VM_SSH_PORT:-2232} root@127.0.0.1 "$@"
