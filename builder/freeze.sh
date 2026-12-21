#!/bin/sh
# freeze.sh OUTDIR - build the frozen "ASV Patcher" program (PyInstaller) for
# this system into OUTDIR/ASV Patcher (and OUTDIR/ASV Patcher.app on a Mac).
# Linux: run it in an ubuntu:22.04 container as root (as CI does), so the
# result runs on glibc 2.35 and newer; it installs what it needs.
#   podman run --rm -v "$PWD/..:/sp1" ubuntu:22.04 sh /sp1/builder/freeze.sh /sp1/builder/dist-frozen
set -e
OUT=$(mkdir -p "$1" && cd "$1" && pwd)
HERE=$(cd "$(dirname "$0")" && pwd)
PY=${PYTHON:-python3}
if [ "$(uname -s)" = Linux ] && [ "$(id -u)" = 0 ] && command -v apt-get >/dev/null; then
	export DEBIAN_FRONTEND=noninteractive
	apt-get update -qq
	# Qt's xcb/wayland plugins and what they link, so PyInstaller packs them
	apt-get install -y -qq --no-install-recommends python3 python3-pip python3-venv \
		libpython3-dev binutils libglib2.0-0 libxcb-cursor0 libxkbcommon-x11-0 \
		libxkbcommon0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 \
		libxcb-render-util0 libxcb-shape0 libxcb-xinerama0 libxcb-xkb1 libegl1 libgl1 \
		libfontconfig1 libfreetype6 libdbus-1-3 libwayland-client0 libwayland-cursor0 \
		libwayland-egl1 >/dev/null
fi
VENV=$(mktemp -d)/v
"$PY" -m venv "$VENV"
if [ -x "$VENV/Scripts/python.exe" ]; then VPY=$VENV/Scripts/python.exe; else VPY=$VENV/bin/python; fi
"$VPY" -m pip install -q --upgrade pip
# PySide6 6.9.3: the last whose Mac binaries match their wheel's macOS 12 tag.
# From 6.11 the Python bindings need a newer macOS than the wheel says (6.11:
# 15.0; 6.12: 26.0, so the .app would start only on macOS 26).
"$VPY" -m pip install -q pyinstaller PySide6-Essentials==6.9.3 shiboken6==6.9.3 certifi tzdata
cd "$HERE"
"$VPY" -m PyInstaller --noconfirm --distpath "$OUT" --workpath "$(mktemp -d)" asvpatcher.spec
"$VPY" -c "import PySide6, PyInstaller, sys; print('frozen with Python', sys.version.split()[0], 'PySide6', PySide6.__version__, 'PyInstaller', PyInstaller.__version__)"
