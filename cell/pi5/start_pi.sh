#!/bin/sh
# start_pi.sh - the Verra floor on a Raspberry Pi 5 running QNX 8.0. Brain, robots and arms run here as QNX
# processes; the simulated world + telemetry recorder run on WORLD_HOST. Env: ROBOTS CELLS MAP SCEN RATE STATS_S. Stop: ./stop_pi.sh
cd "${VERRA_PI_DIR:-/data/home/qnxuser/verra}"
WH=${WORLD_HOST:?set WORLD_HOST to the Linux machine running the world and hub}; ROBOTS=${ROBOTS:-12}; CELLS=${CELLS:-3}; SCEN=${SCEN:-car_lean}; MAP=${MAP:-car_lean}; RATE=${RATE:-8}
export VERRA_WORLD=$WH:9720 VERRA_HUB=$WH:9710 VERRA_WORLD_DIR=${VERRA_PI_DIR:-/data/home/qnxuser/verra}/scenarios VERRA_SAVE_FRAMES=0
export VR_ROBOT_STATS_S=${STATS_S:-30}
nohup ./vr_brain --robots $ROBOTS --cells $CELLS --scenario $SCEN --map scenarios/$MAP.map --rate $RATE --stock 6 \
   --hub $WH:9710 --cmd-port 9311 --target qnx-pi5 --robot-prio 20 --ipc-prio 21 --main-prio 15 --motion 1 --hold-start-s 15 \
   --cell-cap 2 --lane-keep 2 > brain.out 2> brain.log < /dev/null &
echo $! > brain.pid
i=0; while [ $i -lt 30 ] && [ ! -e /dev/name/local/verra/brain ]; do sleep 1; i=$((i+1)); done
c=0; while [ $c -lt $CELLS ]; do
  nohup ./vr_cell --cell $c --grasp net --motion rt --program program.txt ${SERVO:+--servo-out dry} > cell$c.log 2>&1 < /dev/null &
  echo $! > cell$c.pid; c=$((c+1))
done
echo "started: brain $(cat brain.pid), $CELLS cells, $ROBOTS robots, $MAP"
