#!/bin/sh
# TAS Studio for Eden on Linux and macOS: bash uninstall.sh [--eden /folder/of/a/portable/eden]
command -v python3 >/dev/null || { echo "Python 3 is needed, please install it with your package manager."; exit 1; }
exec python3 "$(dirname "$0")/install/install.py" --remove "$@"
