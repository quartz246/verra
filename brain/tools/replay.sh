#!/bin/bash
# replay.sh <telemetry.jsonl> <host:port> [speed]  - play a recorded telemetry file to a hub address
exec python3 "$(dirname "$0")/replay.py" "$@"
