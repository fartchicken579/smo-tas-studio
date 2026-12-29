#!/bin/sh
# Gets the newest TAS Studio: bash update.sh
command -v python3 >/dev/null || { echo "Python 3 is needed, please install it with your package manager."; exit 1; }
exec python3 "$(dirname "$0")/install/update.py" "$@"
