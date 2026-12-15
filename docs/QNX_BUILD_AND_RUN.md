# Build and run Verra on QNX 8.0

Verra's control software (brain, robots, arms, pick programs) is plain C that builds for Linux with gcc and for
QNX 8.0 with `qcc` from the **QNX Software Development Platform (SDP) 8.0**. It was run on two QNX 8.0 targets:

| Target | QNX | Architecture | Toolchain |
|---|---|---|---|
| Virtual machine (QEMU, KVM or TCG) on a Linux PC | QNX 8.0 | x86_64 | `qcc -Vgcc_ntox86_64` (gcc 12.2.0 in SDP 8.0) |
| Raspberry Pi 5 | QNX 8.0 | aarch64le | `qcc -Vgcc_ntoaarch64le` (gcc 12.2.0 in SDP 8.0) |

The simulated world (`world/worldsim.py`) and the page server (`hub/hub.py`) run on Linux with Python 3 (standard
library only). **No QNX image or SDP file is part of this repository**: you build your own image with your SDP licence.

## 1. Build

```sh
git clone https://github.com/quartz246/verra && cd verra

# Linux (gcc, make): development build and the simulator side
make -C brain linux
make -C cell

# QNX 8.0 (install SDP 8.0 first; the default install path is ~/qnx800)
source ~/qnx800/qnxsdp-env.sh
make -C brain qnx              # brain/build/qnx-x86_64/{vr_brain,vr_robot}
make -C cell qnx               # cell/build/qnx-x86_64/{vr_cell,fake_brain,burn}
make -C brain qnx-aarch64le    # brain/build/qnx-aarch64le/{vr_brain,vr_robot}   (Raspberry Pi 5)
make -C cell qnx-arm           # cell/build/qnx-aarch64le/{vr_cell,...}          (Raspberry Pi 5)
```

QNX APIs used (see `brain/src/vr_ipc.c`, `brain/src/vr_brain.c`, `cell/src/ipc.c`, `cell/src/skill_ipc.c`,
`cell/src/arm.c`): `name_attach` / `name_open`, `MsgSend` / `MsgReceive` / `MsgReply`, `_PULSE_CODE_DISCONNECT`
(a process that dies is reported to the brain), `posix_spawn` (the brain restarts a
robot process), `SCHED_FIFO` priorities via `pthread_setschedparam`, and `clock_nanosleep(TIMER_ABSTIME)` for the
1 kHz arm loop. Every robot, arm and pick program is its own QNX process.

## 2. Make a QNX 8.0 x86_64 virtual machine image

`mkqnximage` ships with SDP 8.0. In an empty folder:

```sh
source ~/qnx800/qnxsdp-env.sh
ssh-keygen -t ed25519 -N "" -f ~/.ssh/verra_qnx_vm          # the key the scripts log in with
mkdir -p ~/verra-qnx-image && cd ~/verra-qnx-image
mkqnximage --type=qemu --arch=x86_64 --ssh-ident=$HOME/.ssh/verra_qnx_vm.pub --data-size=200 --build
ls output/ifs.bin output/disk-qemu.vmdk                      # the boot image and the guest disk
```

## 3. Run the floor in the QNX virtual machine

Settings (read by `brain/tools/qnx_vm_env.sh`; the scripts stop with a clear message if one is missing):

```sh
export VERRA_QNX_IMG=~/verra-qnx-image/output    # holds ifs.bin and disk-qemu.vmdk
export VERRA_VM_KEY=~/.ssh/verra_qnx_vm          # private half of the --ssh-ident key
export VERRA_QEMU=qemu-system-x86_64             # optional; any QEMU with -accel kvm or tcg
```

Then, from the repository root:

```sh
python3 -I hub/hub.py --bind 127.0.0.1 --http-port 9600 --udp-bind 127.0.0.1 --udp-port 9610 \
    --cmd 127.0.0.1:9611 --world-ctl 127.0.0.1:9621 &                 # page server and recorder
ACCEL=kvm ROBOTS=60 CELLS=8 SCENARIO=ecommerce_large bash brain/tools/run_int1_qnx.sh start
# boots the guest (writes are discarded at exit), starts the simulated world on the host, copies the QNX builds in,
# starts vr_brain (which spawns one vr_robot per robot) and one vr_cell per arm
xdg-open http://127.0.0.1:9600/                                         # watch it
bash brain/tools/run_int1_qnx.sh status                                 # QNX processes in the guest (pidin)
bash brain/tools/run_int1_qnx.sh stop
```

Use `ACCEL=tcg` (the default) if `/dev/kvm` is not available; it is slower but works anywhere.

## 4. Run on a Raspberry Pi 5

See `cell/PI5.md`: the SDP ships a QNX 8.0 quick-start image for the Raspberry Pi 5 (`~/qnx800/images/rpi5/`);
copy the aarch64le builds and `cell/pi5/start_pi.sh` to the Pi and start it with `WORLD_HOST=<linux host>`.

## 5. Linux only (no QNX), for a quick look

```sh
make -C brain linux && make -C cell
python3 world/worldsim.py --scenario ecommerce_large --seed 1 --hub 127.0.0.1:9610 &
python3 -I hub/hub.py --bind 127.0.0.1 --http-port 9600 --udp-port 9610 &
brain/build/linux/vr_brain --robots 12 --cells 3 --scenario ecommerce_large --map brain/scenarios/ecommerce_large.map --hub 127.0.0.1:9610 &
```

The warehouse, items and physics are simulated (rules, not a physics engine); the control software is real.
