#!/bin/sh
# Live scripts: bash live.sh your_script.tsv   or a Google Sheets link in quotes
command -v python3 >/dev/null || { echo "Python 3 is needed, please install it with your package manager."; exit 1; }
exec python3 "$(dirname "$0")/live/live.py" "$@"
