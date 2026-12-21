# PyInstaller spec for the frozen "ASV Patcher" program:  pyinstaller asvpatcher.spec
# One folder (program + _internal/), and on the Mac an .app. The builder's
# scripts are NOT packed: they stay in the bundle beside the program (frozen.py).
import sys

a = Analysis(
    ["frozen.py"],
    # zoneinfo + tzdata: the clock feature's named time zones (host steps are
    # loaded at run time, so PyInstaller never sees their imports; Windows
    # has no zone database of its own, tzdata brings one)
    hiddenimports=["PySide6.QtCore", "PySide6.QtGui", "PySide6.QtWidgets", "certifi",
                   "zoneinfo", "tzdata", "calendar", "datetime"],
    excludes=["tkinter", "PySide6.QtNetwork", "PySide6.QtQml", "PySide6.QtQuick",
              "PySide6.QtWebEngineCore", "PySide6.QtMultimedia", "PySide6.QtPdf",
              "PySide6.QtOpenGL", "PySide6.QtSvg", "PySide6.Qt3DCore"],
    noarchive=False,
)
if sys.platform.startswith("linux"):
    # Use the system's fontconfig and freetype: an older packed copy can't read
    # a newer system's font config. And drop the GTK3 theme plugin, whose GTK
    # libraries aren't packed (Qt falls back to its own Fusion look).
    drop = ("libfontconfig.so", "libfreetype.so", "libqgtk3.so")
    a.binaries = [b for b in a.binaries if not any(d in b[0].rsplit("/", 1)[-1] for d in drop)]
pyz = PYZ(a.pure)
exe = EXE(pyz, a.scripts, [], exclude_binaries=True, name="ASV Patcher",
          console=False if sys.platform in ("win32", "darwin") else True,
          upx=False)
coll = COLLECT(exe, a.binaries, a.datas, name="ASV Patcher", upx=False)
if sys.platform == "darwin":
    app = BUNDLE(coll, name="ASV Patcher.app", bundle_identifier="io.github.slaapliedje.asvpatcher",
                 info_plist={"NSHighResolutionCapable": True})
