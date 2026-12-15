#!/bin/bash
# sweep.sh <out_dir> : robots x cells sweep on Linux, fake cells at the measured real pick time.
# Assumptions (printed in every summary json): robot speed 1.5 m/s, constant speed (accel not modelled),
# pick 7.0 s per attempt +-20 % (median of qnx3's real cells, run int0: 7.07 s), p_fail 0.07 per attempt
# (int0: 4 of 58), load/unload 2 s, demand 600 orders/min of 1-4 lines (never the limit), sim speed 4x.
# Floors: ecommerce_large (64x40, 160 pockets, generated from specs/ecommerce_large.json) for 53 and 100 robots;
# dense (96x48, 300 pockets) for 200 robots. Grid 0.75 m.
OUT=$1; mkdir -p $OUT
B=$(dirname $0)/../build/linux/vr_brain
export VERRA_IPC_NAME=verra/brain-qnx2-sweep VERRA_BRAIN_SOCK=/tmp/verra-brain-qnx2-sweep.sock
for c in 3 6 8; do for n in 53 100 200; do
  sc=ecommerce_large; [ $n -gt 150 ] && sc=dense
  $B --scenario $sc --robots $n --cells $c --fake-cells 0.07 --pick-s 7.0 --rate 600 --sim-speed 4 ${SWEEP_ARGS:-} --duration ${DUR:-240} \
     --hub 127.0.0.1:9419 --cmd-port 9418 --quiet --quiet --summary $OUT/r${n}_c${c}.json > $OUT/r${n}_c${c}.out 2> $OUT/r${n}_c${c}.err
  echo "r$n c$c $sc rc=$?"
done; done
