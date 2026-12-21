"""frozen.py - entry point of the frozen "ASV Patcher" program (PyInstaller).

The frozen program carries Python and Qt, so a user installs nothing. The
builder's own scripts stay as plain files in the bundle beside it, and this
runs them:

    ASV Patcher                     the window (builder/asvgui.py)
    ASV Patcher [-u] [-I] X.py ...  run X.py as Python would

The second form is how the window starts a build (sys.executable -u
asvbuild.py ...) and how asvlib runs bfs.py (sys.executable -I bfs.py ...):
in the frozen program sys.executable is this program, so both come back here.
"""
import os, runpy, sys

# Every standard module the bundle's scripts import, so PyInstaller packs them
# (the scripts themselves are not analysed: they stay outside the program).
import argparse, hashlib, importlib.util, io, json, lzma, math, mmap, shlex      # noqa: F401,E401
import shutil, ssl, struct, subprocess, tarfile, time, urllib.request, zipfile  # noqa: F401,E401
import zlib, traceback                                                         # noqa: F401,E401
import binascii, ftplib, getpass, signal, socket, tempfile, re                   # noqa: F401,E401  (asvlive)
# (the Qt modules the window uses are listed in asvpatcher.spec)


def ca_certificates():
    """Point SSL_CERT_FILE at the system's CA bundle (or certifi's, packed in the
    program), for the AMIX download. The packed OpenSSL looks where the build
    machine kept them, which another Linux or a Mac may not; Windows uses its
    own certificate store. Child processes (the builds) inherit it."""
    if sys.platform == "win32" or os.environ.get("SSL_CERT_FILE"):
        return
    for f in ("/etc/ssl/certs/ca-certificates.crt",     # Debian, Ubuntu, Arch, Gentoo
              "/etc/pki/tls/certs/ca-bundle.crt",       # Fedora, RHEL
              "/etc/ssl/ca-bundle.pem",                 # openSUSE
              "/etc/ssl/cert.pem"):                     # macOS, Alpine, Arch
        if os.path.isfile(f):
            os.environ["SSL_CERT_FILE"] = f
            return
    try:
        import certifi
        os.environ["SSL_CERT_FILE"] = certifi.where()
    except ImportError:
        pass


def bundle_top():
    """The bundle folder: the one holding builder/asvgui.py, at or above the program
    (a Mac .app keeps its program in ASV Patcher.app/Contents/MacOS)."""
    d = os.path.dirname(os.path.abspath(sys.executable))
    for _ in range(5):
        if os.path.isfile(os.path.join(d, "builder", "asvgui.py")):
            return d
        d = os.path.dirname(d)
    return None


def run_script(path, argv):
    d = os.path.dirname(os.path.abspath(path))
    sys.path.insert(0, d)
    sys.argv = [path] + argv
    runpy.run_path(path, run_name="__main__")


def main():
    ca_certificates()
    args = sys.argv[1:]
    unbuffered = False
    while args and args[0] in ("-u", "-I", "-B", "-E", "-s"):
        unbuffered |= args.pop(0) == "-u"
    if unbuffered or not sys.stdout or not sys.stdout.isatty():
        try:
            sys.stdout.reconfigure(line_buffering=True)
            sys.stderr.reconfigure(line_buffering=True)
        except (AttributeError, ValueError):
            pass
    if args and args[0].endswith(".py"):
        return run_script(args[0], args[1:])
    top = bundle_top()
    if not top:
        msg = ("ASV Patcher: can't find builder/asvgui.py. Keep this program in the "
               "unzipped bundle folder, beside the builder folder.")
        if "/AppTranslocation/" in sys.executable:
            # macOS ran a quarantined copy from a hidden folder, away from the bundle
            msg = ("macOS started ASV Patcher from a hidden copy, because the bundle "
                   "still carries the \"downloaded from the internet\" flag, so it "
                   "can't see the rest of the bundle.\n\n"
                   "Quit, delete the unzipped folder, unzip the download again, and "
                   "before opening anything run this in Terminal (drag the new folder "
                   "onto the Terminal window to fill in its path):\n\n"
                   "    xattr -dr com.apple.quarantine <folder>\n\n"
                   "Then double-click ASV Patcher. See README.txt.")
        try:
            from PySide6.QtWidgets import QApplication, QMessageBox
            QApplication(sys.argv); QMessageBox.critical(None, "ASV Patcher", msg)
        except Exception:
            print(msg, file=sys.stderr)
        return 1
    os.chdir(os.path.join(top, "builder"))
    run_script(os.path.join(top, "builder", "asvgui.py"), args)


if __name__ == "__main__":
    sys.exit(main())
