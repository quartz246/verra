#!/bin/sh
cd "${VERRA_PI_DIR:-/data/home/qnxuser/verra}"
for f in cell*.pid brain.pid; do [ -f $f ] && kill $(cat $f) 2>/dev/null; rm -f $f; done
sleep 2; for p in $(pidin -F '%a %N' 2>/dev/null | awk '$2 ~ /vr_robot$/ {print $1}'); do kill $p 2>/dev/null; done
sleep 1; echo "stopped; left: $(pidin -F '%N' | grep -c vr_)"
