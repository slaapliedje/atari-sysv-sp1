#!/usr/bin/env python3
"""asvrun - run an Atari System V image on the desktop, in the patcher's Hatari

    asvrun.py IMAGE                 # run it (a folder or card with HD0.bin will do)
    asvrun.py --shortcut IMAGE      # put a shortcut to that on the desktop
    asvrun.py --print IMAGE         # only show the Hatari command

An emulated TT with an ATW800/2 graphics card, the network through this
computer, and the data disk NAME-data.img if there is one beside it. The
pointer in ASV follows this computer's. From this computer, ASV's ssh is
port 2222, telnet 2323 and ftp is not forwarded (use scp).

ASV writes to the image: shut it down before closing the window, as on a
real machine: init 0 as root, until "System secured for powering down."
"""
import argparse, os, re, shutil, socket, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import asvbuild, asvinspect, asvlib     # noqa: E402

ROM_NAMES = ("tos306us.img", "tos306uk.img", "tos306de.img", "tos306fr.img", "tos306.img")


def find_tos(given, image):
    """a TT's TOS 3.06: the one given, one beside the image, or the system's"""
    if given:
        if not os.path.isfile(given):
            raise SystemExit("%s: no such TOS image" % given)
        return given
    dirs = [os.path.dirname(os.path.abspath(image)), os.path.dirname(HERE), "/usr/share/hatari"]
    for d in dirs:
        for n in ROM_NAMES:
            p = os.path.join(d, n)
            if os.path.isfile(p):
                return p
    raise SystemExit("A TT's TOS 3.06 ROM image is needed: give it with --tos, or put it beside "
                     "the image as tos306us.img. EmuTOS will not do.")


def free_port(first):
    """FIRST, or the next port nothing on this computer listens on"""
    for p in range(first, first + 20):
        s = socket.socket()
        try:
            s.bind(("127.0.0.1", p))
            return p
        except OSError:
            pass
        finally:
            s.close()
    return first


def lock(path):
    """two Hataris writing one image would ruin it: held while one runs"""
    f = open(path, "a+")
    try:
        if os.name == "nt":
            import msvcrt
            f.seek(0)
            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        raise SystemExit("This image is already running.")
    return f


def command(image, a):
    """the Hatari command for IMAGE, and what to tell the user"""
    info = asvinspect.inspect(image)
    have = set(f["name"] for f in info["installed"])
    # 1.1-06 itself cannot start with much more than this; the
    # kernel-ttram feature lifts that
    ttram = a.ttram or (128 if "kernel-ttram" in have else 32)
    cmd = [a.hatari, "--machine", "tt", "--tos", find_tos(a.tos, image),
           "--cpuclock", "32", "--mmu", "on", "--addr24", "off", "--fpu", "68882",
           "--cpu-exact", "off", "--compatible", "off", "--data-cache", "off",
           "--memsize", "4", "--ttram", str(ttram), "--monitor", "vga",
           "--harddrive", "none", "--fast-boot", "on", "--confirm-quit", "yes",
           # no status bar: --mouse-abs takes it for part of the picture, and
           # ASV's pointer would be above the real one
           "--statusbar", "off", "--drive-led", "on", "--mouse-abs", "on",
           # Hatari's own limit would shrink the card's 1024x768; from 1280
           # on it would show the text screen at double size
           "--max-width", a.size.split("x")[0], "--max-height", a.size.split("x")[1], "--sound", "44100",
           "--vme", a.card, "--scsi", "0=" + image]
    stem, ext = os.path.splitext(image)
    for data in (stem + "-data" + ext, os.path.join(os.path.dirname(image), "HD1.bin")):
        if os.path.isfile(data):
            cmd += ["--scsi", "1=" + data]
            break
    ssh = free_port(2222); telnet = free_port(2323)
    cmd += ["--scsi-net", "4=slirp,hostfwd=tcp:%d-:22,hostfwd=tcp:%d-:23" % (ssh, telnet)]
    if a.fast:
        cmd += ["--fast-forward", "on"]
    note = ["TT-RAM %d MB, %s" % (ttram, "ATW800/2 graphics" if a.card == "atw800" else "graphics card: " + a.card)]
    if "ssh" in have:
        note.append("ssh -p %d root@localhost" % ssh)
    if "net" in have:
        note.append("telnet localhost %d" % telnet)
    return cmd, note


def desktop_dir():
    if os.name == "nt":
        r = subprocess.run(["powershell", "-NoProfile", "-Command", "[Environment]::GetFolderPath('Desktop')"],
                           capture_output=True, text=True)
        d = r.stdout.strip()
        return d if os.path.isdir(d) else os.path.join(os.path.expanduser("~"), "Desktop")
    if shutil.which("xdg-user-dir"):
        d = subprocess.run(["xdg-user-dir", "DESKTOP"], capture_output=True, text=True).stdout.strip()
        if os.path.isdir(d):
            return d
    return os.path.join(os.path.expanduser("~"), "Desktop")


def shortcut(image, args, where=None):
    """a shortcut that runs this script on IMAGE; returns its path"""
    d = where or desktop_dir()
    if not os.path.isdir(d):
        raise SystemExit("%s: no such folder (give one with --to)" % d)
    name = "Atari System V (%s)" % os.path.splitext(os.path.basename(image))[0]
    run = [sys.executable, os.path.abspath(__file__)] + args + [image]
    if os.name == "nt":
        p = os.path.join(d, name + ".lnk")
        q = lambda s: "'" + s.replace("'", "''") + "'"
        ps = ("$s = (New-Object -ComObject WScript.Shell).CreateShortcut(%s); $s.TargetPath = %s; "
              "$s.Arguments = %s; $s.WorkingDirectory = %s; $s.IconLocation = %s; $s.Save()") % (
              q(p), q(run[0]), q(subprocess.list2cmdline(run[1:])), q(os.path.dirname(image)),
              q(asvbuild.default_hatari() + ",0"))
        r = subprocess.run(["powershell", "-NoProfile", "-Command", ps], capture_output=True, text=True)
        if r.returncode or not os.path.isfile(p):
            raise SystemExit("the shortcut could not be made: %s" % r.stderr.strip())
    elif sys.platform == "darwin":
        import shlex
        p = os.path.join(d, name + ".command")
        with open(p, "w") as f:
            f.write("#!/bin/sh\nexec %s\n" % " ".join(shlex.quote(x) for x in run))
        os.chmod(p, 0o755)
    else:
        # the desktop entry format's own quoting, inside its string escapes
        def q(s):
            for c in '\\"`$':
                s = s.replace(c, "\\" + c)
            return '"' + s.replace("\\", "\\\\").replace("%", "%%") + '"'
        p = os.path.join(d, name + ".desktop")
        with open(p, "w") as f:
            f.write("[Desktop Entry]\nType=Application\nName=%s\nComment=Runs in Hatari\n"
                    "Exec=%s\nIcon=hatari\nTerminal=false\nCategories=System;Emulator;\n"
                    % (name, " ".join(q(x) for x in run)))
        os.chmod(p, 0o755)
        if shutil.which("gio"):
            subprocess.run(["gio", "set", p, "metadata::trusted", "true"], capture_output=True)
    return p


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("image", help="the image (or a folder with HD0.bin)")
    ap.add_argument("--tos", help="TOS 3.06 ROM image (default: tos306us.img beside the image)")
    ap.add_argument("--hatari", default=asvbuild.default_hatari(), help="the Hatari to use")
    ap.add_argument("--ttram", type=int, help="TT-RAM in MB")
    ap.add_argument("--card", default="atw800", choices=("atw800", "mach64", "et4000", "none"), help="graphics card")
    ap.add_argument("--size", default="1279x1023", metavar="WxH",
                    help="the largest window (1920x1200 if ASV's X is set to a bigger mode)")
    ap.add_argument("--fast", action="store_true", help="as fast as this computer can (the clocks in ASV run fast too)")
    ap.add_argument("--print", action="store_true", dest="show", help="print the command and exit")
    ap.add_argument("--shortcut", action="store_true", help="make a desktop shortcut and exit")
    ap.add_argument("--to", metavar="DIR", help="with --shortcut: put it there")
    ap.add_argument("--box", action="store_true", help=argparse.SUPPRESS)   # from a shortcut: complain in a window
    a = ap.parse_args()
    if not re.match(r"^[0-9]+x[0-9]+$", a.size):
        ap.error("--size: give it as 1920x1200")
    image = os.path.abspath(asvinspect.find_image(a.image))
    if image.endswith(".unfinished"):
        raise SystemExit("This image's build did not finish: build it again.")
    cmd, note = command(image, a)
    if a.show:
        import shlex
        print(subprocess.list2cmdline(cmd) if os.name == "nt" else " ".join(shlex.quote(c) for c in cmd))
        return
    if a.shortcut:
        args = ["--box", "--tos", os.path.abspath(find_tos(a.tos, image))]
        if a.ttram: args += ["--ttram", str(a.ttram)]
        if a.card != "atw800": args += ["--card", a.card]
        if a.size != ap.get_default("size"): args += ["--size", a.size]
        if a.fast: args.append("--fast")
        print("shortcut:", shortcut(image, args, a.to))
        return
    held = lock(image + ".lock")
    # Hatari's settings and the TT's NVRAM belong to this image, not to
    # the user's other Hatari
    home = image + ".hatari"
    os.makedirs(home, exist_ok=True)
    env = asvlib.child_env(HOME=home)
    if sys.platform.startswith("linux") and "XAUTHORITY" not in env:
        x = os.path.join(os.path.expanduser("~"), ".Xauthority")
        if os.path.isfile(x):
            env["XAUTHORITY"] = x
    for l in note:
        print(l)
    sys.stdout.flush()
    with open(os.path.join(home, "hatari.log"), "w") as out:
        r = subprocess.run(cmd, env=env, cwd=home, stdin=subprocess.DEVNULL,
                           stdout=out, stderr=subprocess.STDOUT)
    held.close()
    if r.returncode:
        raise SystemExit("Hatari ended with an error: see %s" % os.path.join(home, "hatari.log"))


def box(text):
    """a message for someone who started this from a shortcut"""
    try:
        from PySide6.QtWidgets import QApplication, QMessageBox
        app = QApplication(sys.argv[:1])
        QMessageBox.warning(None, "Atari System V", text)
    except ImportError:
        if shutil.which("notify-send"):
            subprocess.run(["notify-send", "Atari System V", text])


if __name__ == "__main__":
    if sys.stdout is None:              # a window program on Windows has none
        sys.stdout = open(os.devnull, "w")
    if sys.stderr is None:
        sys.stderr = sys.stdout
    try:
        main()
    except SystemExit as e:
        if "--box" in sys.argv and isinstance(e.code, str):
            box(e.code)
        raise
