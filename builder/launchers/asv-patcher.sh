#!/bin/sh
# Start the ASV patcher (run it, or double-click it if your file manager runs scripts).
cd "$(dirname "$0")" || exit 1
command -v python3 >/dev/null 2>&1 || { echo "Install Python 3 first (your system's python3 package)."; exit 1; }
exec python3 builder/launch.py
