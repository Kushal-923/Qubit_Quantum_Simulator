#!/usr/bin/env bash
# run.sh - start Qubit Project with the whole pipeline (Layer 4 -> 1 -> 2 -> 3 -> 4).
# Extra options are passed to app.py, e.g.  ./run.sh --host 0.0.0.0   (other laptops on the Wi-Fi)
set -e
cd "$(dirname "$0")/backend"
exec python3 app.py "$@"
