#!/bin/sh
# Double-click in Finder to start the ASV patcher.
cd "$(dirname "$0")" || exit 1
# Files unpacked from a downloaded zip are quarantined; clear it for the bundle
xattr -dr com.apple.quarantine . 2>/dev/null
# The window needs Python 3.10 or newer; macOS's own /usr/bin/python3 is 3.9,
# so look for python.org's and Homebrew's first.
PY=
for c in python3.15 python3.14 python3.13 python3.12 python3.11 python3.10 \
	/Library/Frameworks/Python.framework/Versions/Current/bin/python3 \
	/opt/homebrew/bin/python3 /usr/local/bin/python3 python3; do
	p=$(command -v "$c" 2>/dev/null) || continue
	if "$p" -c 'import sys; sys.exit(sys.version_info < (3, 10))' 2>/dev/null; then PY=$p; break; fi
done
if [ -z "$PY" ]; then
	echo "The ASV patcher needs Python 3.10 or newer. The python3 that comes with"
	echo "macOS is 3.9, which is too old. Install Python from"
	echo "    https://www.python.org/downloads/macos/"
	echo "then double-click this again."
	echo "Press Enter to close this window."; read -r _; exit 1
fi
exec "$PY" builder/launch.py
