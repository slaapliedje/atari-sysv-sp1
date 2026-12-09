#!/bin/sh
# Double-click in Finder to start the ASV patcher.
cd "$(dirname "$0")" || exit 1
# Files unpacked from a downloaded zip are quarantined; clear it for the bundle
xattr -dr com.apple.quarantine . 2>/dev/null
if ! command -v python3 >/dev/null 2>&1 || ! python3 -c 'import sys' >/dev/null 2>&1; then
	echo "Python 3 is not installed. Get it from https://www.python.org/downloads/macos/"
	echo "then double-click this again."
	read -r _; exit 1
fi
exec python3 builder/launch.py
