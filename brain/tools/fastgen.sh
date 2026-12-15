#!/bin/bash
# fastgen.sh DIR [--hosts FILE] [--no-setup] - run the generation DIR/gen.json describes (see tools/fastgen.py)
exec python3 "$(cd "$(dirname "$0")" && pwd)/fastgen.py" "$@"
