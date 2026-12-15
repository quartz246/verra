#!/bin/bash
# restart_world.sh [SCENARIO] [SEED] - restart ONLY the integration worldsim (port 9320, hub 9610, control 9621).
# FINGER_3D=0: the old lenient finger rule (default since Dec 14: pads may only pinch steep faces).
# CAMS=two|one|overhead_pt: angled camera model (default today's overhead frame; see world/PROTOCOL.md).
# FINITE=1: --finite-stock (6 items per stock tote, no silent refill; restock / reset commands on the control port).
# Stops the running world by PID (from runs/integ0_logs/pids or the qnx3-world unit), starts a fresh one in unit
# qnx3-world. Cells (Linux or QNX) reconnect on their next request; nothing else is touched.
# This is the ONLY way the world scenario changes (the control port refuses scenario switches since Dec 13).
V=${VERRA_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}; L=$V/cell/runs/integ0_logs; mkdir -p $L
SC=${1:-ecommerce}; SEED=${2:-1}
for P in $(awk '/^world /{print $2}' $L/pids 2>/dev/null) $(systemctl --user show -p MainPID --value qnx3-world 2>/dev/null); do
  [ "$P" -gt 0 ] 2>/dev/null || continue
  # /proc/PID/cmdline separates arguments with NUL bytes: turn them into spaces before matching
  if tr '\0' ' ' < /proc/$P/cmdline 2>/dev/null | grep -q "worldsim.py --port 9320"; then kill $P && echo "stopped world $P"; fi
done
for i in 1 2 3 4 5; do ss -ltn | grep -q ":9320 " || break; sleep 1; done
if ss -ltn | grep -q ":9320 "; then echo "FAILED: something still holds port 9320:"; ss -ltnp | grep ":9320 "; exit 1; fi
systemctl --user reset-failed qnx3-world 2>/dev/null
systemd-run --user --unit qnx3-world -p MemoryMax=2G ${FINGER_3D:+--setenv=VERRA_FINGER_3D=$FINGER_3D} python3 $V/world/worldsim.py --port 9320 --ctl 127.0.0.1:9621 \
    --hub 127.0.0.1:9610 --scenario $SC --seed $SEED ${FINITE:+--finite-stock} ${CAMS:+--cams $CAMS} --stock-totes ${STOCK_TOTES:-1000-1397}
sleep 3
if ! systemctl --user is-active -q qnx3-world || ! ss -ltn | grep -q ":9320 "; then
  echo "FAILED: qnx3-world is not running / not listening on 9320"; journalctl --user -u qnx3-world --no-pager | tail -5; exit 1
fi
P=$(systemctl --user show -p MainPID --value qnx3-world); echo "world $P" > $L/pids; echo "started world $P ($SC, seed $SEED${FINITE:+, finite stock})"
