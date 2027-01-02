"""guestrun - the in-ASV half of asvbuild: the payload disk, the rc hook
and one Hatari run that installs the features' guest parts.

The image under construction is SCSI 0. SCSI 2 is a raw disk holding a
tar of rel/... (the features' install scripts and payload, run.sh,
features.list, the original S75rpc); SCSI 3 is a blank disk the hook
writes the build log to, which the PC reads while the TT runs. The hook
replaces /etc/rc2.d/S75rpc in place for the duration of the build; run.sh
puts the original back before it halts, and the PC puts it back again
afterwards whatever happened.
"""
import io, os, shutil, subprocess, sys, tarfile, time

import asvlib

HERE = os.path.dirname(os.path.abspath(__file__))
HOOK = os.path.join(HERE, "guest", "hook.sh")
RUN = os.path.join(HERE, "guest", "run.sh")
RC_HOOK = "/etc/rc2.d/S75rpc"


def payload_tar(path, features, order, work, release="source", used=None, keep=()):
    """rel/run.sh, rel/features.list, rel/S75rpc.orig and
    rel/features/<name>/ (install.sh + payload/*) as a root-owned ustar"""
    def add(tf, arc, data=None, src=None, mode=0o644):
        if src is not None and os.path.isdir(src):
            for n in sorted(os.listdir(src)):
                add(tf, arc + "/" + n, src=os.path.join(src, n), mode=mode)
            return
        ti = tarfile.TarInfo(arc)
        ti.uid = ti.gid = 0; ti.uname = ti.gname = "root"
        ti.mtime = int(time.time())
        if src is not None:
            data = open(src, "rb").read()
            mode = 0o755 if os.access(src, os.X_OK) else mode
        ti.size = len(data); ti.mode = mode
        tf.addfile(ti, io.BytesIO(data))
    with tarfile.open(path, "w", format=tarfile.USTAR_FORMAT) as tf:
        add(tf, "rel/run.sh", src=RUN)
        add(tf, "rel/asvsettings", src=os.path.join(HERE, "guest", "asvsettings"), mode=0o755)
        # the manual: sources and the pages formatted on the PC (man/mkcat.sh)
        for sub in ("man1", "man4", "cat1", "cat4"):
            d = os.path.join(HERE, "man", sub)
            if os.path.isdir(d):
                for n in sorted(os.listdir(d)):
                    add(tf, "rel/man/%s/%s" % (sub, n), open(os.path.join(d, n), "rb").read())
        add(tf, "rel/features.list", ("\n".join(order) + "\n").encode())
        # what this build installs, for /etc/asvfeatures: a later patcher
        # reads it to know what the system has (name version patcher date)
        day = time.strftime("%Y-%m-%d")
        add(tf, "rel/features.new", "".join(
            "%s %s %s %s\n" % (n, features[n].get("version", 1), release, day) for n in order).encode())
        add(tf, "rel/S75rpc.orig", open(os.path.join(work, "S75rpc.orig"), "rb").read(), mode=0o744)
        for n in order:
            f = features[n]
            if not f.get("guest"):
                continue
            add(tf, "rel/features/%s/install.sh" % n, src=os.path.join(f["dir"], f["guest"]))
            if f.get("final"):              # runs after every feature's install.sh
                add(tf, "rel/features/%s/final.sh" % n, src=os.path.join(f["dir"], f["final"]))
            # the options it is installed with (no secrets, no paths on
            # this PC), kept on the system for a later update to start from
            if used is not None:
                skip = set(f.get("secret", [])) | set(f.get("bundle", {})) | set(f.get("host_paths", []))
                keepo = {k: v for k, v in used.get(n, {}).items() if k not in skip and "\n" not in str(v)
                         and not str(f.get("options", {}).get(k, "")).startswith("~")}
                add(tf, "rel/features/%s/options.used" % n,
                    "".join("%s=%s\n" % kv for kv in sorted(keepo.items())).encode())
            # a feature the system has already: its settings files are the owner's
            if n in keep and f.get("settings"):
                add(tf, "rel/features/%s/settings" % n, ("\n".join(f["settings"]) + "\n").encode())
            # files it writes that an owner may have changed: run.sh, "config"
            if f.get("config"):
                add(tf, "rel/features/%s/config" % n, ("\n".join(f["config"]) + "\n").encode())
            if f.get("boot") == "any":     # runs with a reboot still pending
                add(tf, "rel/features/%s/anyboot" % n, b"")
            pay = os.path.join(f["dir"], "payload")
            if os.path.isdir(pay):
                add(tf, "rel/features/%s/payload" % n, src=pay)
            extra = os.path.join(work, n, "payload")      # what the host step prepared
            if os.path.isdir(extra):
                add(tf, "rel/features/%s/payload" % n, src=extra)


def raw_disk(tar, img):
    """the tar on a raw disk image, padded to whole sectors plus some"""
    n = os.path.getsize(tar)
    shutil.copyfile(tar, img)
    with open(img, "ab") as f:
        f.write(b"\0" * ((-n) % 512 + 512 * 64))


def free_display(start=110):
    for n in range(start, start + 40):
        if not os.path.exists("/tmp/.X%d-lock" % n):
            return n
    return start


class Hatari:
    """one emulated TT030, its own process group, headless where possible"""
    def __init__(self, hatari, tos, work, disks, log, display="auto", ttram=32, extra=()):
        self.work = work; self.log_ = log
        os.makedirs(os.path.join(work, "home"), exist_ok=True)
        self.out = open(os.path.join(work, "hatari.log"), "w")
        env = asvlib.child_env(HOME=os.path.join(work, "home"), SDL_AUDIODRIVER="dummy")
        cmd = [hatari, "--machine", "tt", "--tos", tos,
               "--cpuclock", "32", "--mmu", "on", "--addr24", "off", "--fpu", "68882",
               "--cpu-exact", "off", "--compatible", "off", "--data-cache", "off",
               "--memsize", "4096", "--ttram", str(ttram), "--monitor", "mono",
               "--harddrive", "none", "--fast-boot", "on", "--fast-forward", "on",
               "--sound", "off", "--statusbar", "off", "--confirm-quit", "no"]
        for i, d in sorted(disks.items()):
            cmd += ["--scsi", "%d=%s" % (i, d)]
        # a DaynaPORT on SCSI 4 with user-mode NAT: harmless without the
        # driver, the network for the features that fetch things
        cmd += ["--scsi-net", "4=slirp", "--rtc-year", str(time.localtime().tm_year)]
        cmd += list(extra)
        self.display = None; self.xauth = None
        if display == "auto":
            display = "xvfb" if shutil.which("xvfb-run") else ("window" if os.environ.get("DISPLAY") else "dummy")
        if display == "xvfb":
            n = free_display(); self.display = ":%d" % n
            self.xauth = os.path.join(work, "xauth"); open(self.xauth, "w").close()
            cmd = ["xvfb-run", "-n", str(n), "-f", self.xauth, "-s", "-screen 0 1280x1024x24"] + cmd
            # On a Wayland desktop SDL opens its window there, not in the
            # Xvfb: the user's pointer then reaches the guest as IKBD mouse
            # packets, the boot loader drops its autoboot and waits at
            # "Boot:", and the screenshots come out black.
            env.pop("WAYLAND_DISPLAY", None); env["SDL_VIDEODRIVER"] = "x11"
        elif display == "dummy":
            env["SDL_VIDEODRIVER"] = "dummy"
        elif display == "window":
            # shown: Hatari's own status bar, whose HD light tells a step
            # that is writing from one that waits
            cmd[cmd.index("--statusbar") + 1] = "on"
        elif display.startswith(":"):
            env["DISPLAY"] = display; self.display = display
        log("hatari:", " ".join(cmd))
        self.p = subprocess.Popen(cmd, stdout=self.out, stderr=subprocess.STDOUT, env=env,
                                  start_new_session=hasattr(os, "killpg"))

    def alive(self):
        return self.p.poll() is None

    def screenshot(self, name):
        if not self.display or not shutil.which("import"):
            return
        env = asvlib.child_env(DISPLAY=self.display)  # not the frozen patcher's libraries
        if self.xauth:
            env["XAUTHORITY"] = self.xauth
        subprocess.run(["import", "-window", "root", os.path.join(self.work, name)], env=env, timeout=20, check=False)

    def stop(self):
        if self.alive():
            if hasattr(os, "killpg"):
                os.killpg(self.p.pid, 9)    # xvfb-run and the Hatari under it
            else:
                self.p.kill()               # Windows: no process groups, no xvfb-run
        self.p.wait(); self.out.close()


def exchange_text(path):
    with open(path, "rb") as f:
        d = f.read(4 << 20)
    return d.split(b"\0", 1)[0].decode("latin1")


def run_guest(img, features, order, work, log, hatari, tos, display="auto", deadline=3600, ttram=32,
              extra_disks=None, release="source", used=None):
    """install the guest parts of ORDER's features on IMG (asvlib.Image)"""
    gw = os.path.join(work, "guest"); os.makedirs(gw, exist_ok=True)
    orig = img.root.read(RC_HOOK)
    open(os.path.join(work, "S75rpc.orig"), "wb").write(orig)
    hook = open(HOOK, "rb").read()
    if len(hook) > len(orig):
        raise SystemExit("hook.sh is longer than %s (%d > %d bytes)" % (RC_HOOK, len(hook), len(orig)))
    tar = os.path.join(gw, "payload.tar"); payload_tar(tar, features, order, work, release, used=used)
    pay = os.path.join(gw, "payload.img"); raw_disk(tar, pay)
    ex = os.path.join(gw, "exchange.img")
    with open(ex, "wb") as f:
        f.truncate(16 << 20)
    img.root.write(RC_HOOK, hook + b"\n" * (len(orig) - len(hook)))
    log("payload %d KB, hook in place; booting" % (os.path.getsize(tar) >> 10))
    disks = {0: img.path, 2: pay, 3: ex}
    for i, d in (extra_disks or {}).items():
        if i in disks or i == 4:
            raise SystemExit("SCSI ID %d is taken while the image is built" % i)
        disks[i] = d
    h = Hatari(hatari, tos, gw, disks, log, display=display, ttram=ttram)
    ok = False; seen = ""; start = time.time(); n = 0
    try:
        while time.time() - start < deadline:
            if not h.alive():
                raise SystemExit("hatari exited: see %s/hatari.log" % gw)
            t = exchange_text(ex)
            if t != seen:
                sys.stdout.write(t[len(seen):]); sys.stdout.flush(); seen = t
            if "BUILD DONE" in t:
                ok = True; break
            if "BUILD FAILED" in t:
                break
            time.sleep(10); n += 1
            if n % 6 == 0:
                h.screenshot("screen-%03d.png" % (n // 6))
        else:
            log("deadline: no BUILD DONE after %d s" % deadline)
        if ok:
            time.sleep(45)          # init 0: unmounts, halts
        h.screenshot("final.png")
    finally:
        h.stop()
    open(os.path.join(gw, "guest.log"), "w").write(seen)
    # the original rc script back, whatever the run did
    if img.root.read(RC_HOOK) != orig:
        img.root.write(RC_HOOK, orig)
        log("%s restored from the host" % RC_HOOK)
    if not ok:
        raise SystemExit("guest install failed: see %s/guest.log and the screenshots there" % gw)
    log("guest install done")
