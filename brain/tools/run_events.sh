#!/bin/bash
# run_events.sh <cmd host:port> : the standard e+f script (kills + person) used on Linux and QNX
T=$1
python3 $(dirname $0)/send_cmd.py $T 40 '{"cmd":"kill","robot":3}' 30 '{"cmd":"kill","robot":7}' 20 '{"cmd":"person","on":true}' 60 '{"cmd":"person","on":false}'
