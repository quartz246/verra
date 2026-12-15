# The Verra floor on a Raspberry Pi 5 (QNX 8.0)

The brain (`vr_brain`), every robot (`vr_robot`, one process each) and every arm (`vr_cell`, one process each) run as
QNX 8.0 processes on one Raspberry Pi 5 and talk only by QNX message passing. The simulated world (`world/worldsim.py`)
and the page server (`hub/hub.py`) run on a Linux machine on the same network.

## Build (on the Linux host, with QNX SDP 8.0)
```
source ~/qnx800/qnxsdp-env.sh
make -C brain qnx-aarch64le      # brain/build/qnx-aarch64le/{vr_brain,vr_robot}
make -C cell qnx-arm             # cell/build/qnx-aarch64le/vr_cell
```

## Install on the Pi
The Pi runs a QNX 8.0 image for the Raspberry Pi 5 (QNX "Quick Start Target Image" for Raspberry Pi, or your own BSP
build) with ssh enabled. Copy the binaries, the floor maps, the taught program and the scripts:
```
PI=qnxuser@<pi address>; D=/data/home/qnxuser/verra
ssh $PI "mkdir -p $D/scenarios"
scp brain/build/qnx-aarch64le/vr_brain brain/build/qnx-aarch64le/vr_robot cell/build/qnx-aarch64le/vr_cell \
    cell/program.txt cell/pi5/start_pi.sh cell/pi5/stop_pi.sh $PI:$D/
scp brain/scenarios/*.map world/scenarios/*.json $PI:$D/scenarios/
```

## Run
On the Linux host (world on UDP 9720, hub and live page on 9710 / http 9700):
```
python3 world/worldsim.py --bind 0.0.0.0 --port 9720 --hub 127.0.0.1:9710 --scenario ecommerce_large --seed 1 &
python3 hub/hub.py --bind 0.0.0.0 --http-port 9700 --udp-bind 0.0.0.0 --udp-port 9710 --cmd <pi address>:9311 --hosts <linux host address>,127.0.0.1,localhost &
```
On the Pi:
```
cd /data/home/qnxuser/verra && WORLD_HOST=<linux host address> ROBOTS=60 CELLS=8 MAP=ecommerce_large SCEN=ecommerce_large ./start_pi.sh
./stop_pi.sh      # stops the brain, the cells and every robot process (by PID)
```
Open http://<linux host>:9700 to watch. `cell/pi5/pi_recorder.py PORT OUT_DIR SECONDS` records the Pi's telemetry
in the hub's run layout when no hub is running.

## What we ran on the Pi (counts, Dec 13-14)
| robots | arms | robots alive | QNX processes | collisions |
|---|---|---|---|---|
| 60 | 8 | 60 | 69 | 0 |
| 256 | 8 | 256 | 265 | 0 |
| 512 | 8 | 512 | 521 | 1 |

Past 256 robots our own route planner is what gives first: most plans fail and the floor stalls. The warehouse,
items and physics are simulated; the control software is real.
