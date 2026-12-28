#!/usr/bin/env python3
"""asvlive.py - add or update the patcher's features on a running Atari
System V over the network, without building a new image.

    asvlive.py --host TT [--password PW] --list [--json]
    asvlive.py --host TT [--password PW] --features clock,rsync [--set clock.zone=auto]
               [--reboot]

It logs in as root by telnet, reads the system's record of what the
patcher installed (/etc/opt/sp1/features), runs the features' host steps
here (anything they read from the system is fetched by FTP), sends the
same payload a build would put on its payload disk, and runs the same
in-ASV runner there in its live mode, in the background, with its log in
/var/opt/sp1/update/log. A feature that asks for a reboot before the next
one stops the run: with --reboot the system is rebooted, waited for, and
the run picks up where it stopped; without it you reboot and run this
again. Features that change the disk itself (its slices, the boot
sectors, the kernel files) are marked "live": false and can only come
with a new image.

The root password comes from --password or $ASV_LIVE_PASSWORD; with
neither, an empty one is tried. Telnet and FTP send it in the clear: use
this on your own network.
"""
import argparse, getpass, json, os, re, shutil, signal, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import asvbuild, asvremote, guestrun          # noqa: E402

UPD = "/var/opt/sp1/update"
REL = UPD + "/rel"


class LiveFS:
    """the part of asvlib's image a host step may use on a live system:
    reading files, by FTP"""

    def __init__(self, ftp, top):
        self.ftp, self.top = ftp, top

    def read(self, name):
        p = name if name.startswith("/") else self.top.rstrip("/") + "/" + name
        return self.ftp.get(p)

    def write(self, name, data):
        raise SystemExit("a host step tried to write %s on the live system; this feature "
                         "should be marked \"live\": false" % name)


class LiveImage:
    def __init__(self, ftp, have=None):
        self.root = LiveFS(ftp, "/")
        self.stand = LiveFS(ftp, "/stand")
        self.path = None
        self.live = True
        self.installed = dict(have or {})   # the features already there: {name: version}

    def describe(self):
        return "a running system"


def installed(tn):
    """{name: version} from the system's record, and the record's lines"""
    rc, out = tn.run("cat /etc/opt/sp1/features 2>/dev/null || cat /etc/asvfeatures 2>/dev/null")
    have = {}
    lines = []
    for l in out.splitlines():
        if not l.strip() or l.startswith("#"):
            continue
        f = l.split()
        if len(f) >= 2 and re.match(r"^[a-z0-9-]+$", f[0]):
            try:
                have[f[0]] = int(f[1])
            except ValueError:
                have[f[0]] = 0
            lines.append(l.strip())
    return have, lines


def changes_since(f, ver):
    ch = f.get("changes", {})
    return [(int(k), v) for k, v in sorted(ch.items(), key=lambda kv: int(kv[0])) if int(k) > ver]


def plan(features, have, picked):
    """the features to run, in order: the picked ones, and what they need
    that the system does not have or has an older version of"""
    order = asvbuild.resolve(features, picked)
    out = []
    for n in order:
        v = features[n].get("version", 1)
        if n in picked or have.get(n, 0) < v:
            out.append(n)
    blocked = [n for n in out if features[n].get("live") is False]
    return out, blocked


def main():
    signal.signal(signal.SIGTERM, lambda *a: sys.exit("stopped"))
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--host", required=True, help="the running ASV's name or address")
    ap.add_argument("--port", type=int, default=23, help="its telnet port")
    ap.add_argument("--ftp-port", type=int, default=21, help="its FTP port")
    ap.add_argument("--password", help="root's password (or $ASV_LIVE_PASSWORD)")
    ap.add_argument("--ask-password", action="store_true", help="ask for root's password")
    ap.add_argument("--list", action="store_true", help="what is installed and what is newer")
    ap.add_argument("--json", action="store_true", help="with --list: as JSON")
    ap.add_argument("--features", default="", help="features to add or update")
    ap.add_argument("--set", action="append", default=[], metavar="FEATURE.OPTION=VALUE")
    ap.add_argument("--settings", choices=("ask", "keep", "defaults"), default=None,
                    help="settings changed on the system since a feature was installed: keep them "
                         "(the patcher's are put beside them), set the patcher's defaults, or ask "
                         "after the update (default: ask at a terminal, else keep)")
    ap.add_argument("--reboot", action="store_true",
                    help="reboot the system when a feature needs it, and carry on")
    ap.add_argument("--scp", action="store_true",
                    help="send the files with scp instead of FTP (root must be able to log in with your SSH "
                         "key: the ssh feature with a root key); for networks where FTP's data connection "
                         "does not get through. $ASVLIVE_SCP_OPTS adds scp options")
    ap.add_argument("--work", help="scratch directory (default: a temporary one)")
    ap.add_argument("--deadline", type=int, default=3600, help="seconds for the in-ASV steps")
    a = ap.parse_args()
    if re.match(r"^[^:\[\]]+:\d+$", a.host):        # NAME:PORT, the telnet port
        a.host, port = a.host.rsplit(":", 1); a.port = int(port)
    pw = a.password if a.password is not None else os.environ.get("ASV_LIVE_PASSWORD", "")
    if a.ask_password:
        pw = getpass.getpass("root's password on %s: " % a.host)

    def log(*m):
        print(time.strftime("%H:%M:%S ") + " ".join(str(x) for x in m)); sys.stdout.flush()

    features = asvbuild.load_features()
    log("connecting to", a.host)
    try:
        tn = asvremote.Telnet(a.host, a.port, "root", pw, log=log)
    except (OSError, asvremote.LoginError) as e:
        sys.exit("could not log in to %s: %s" % (a.host, e))
    rc, un = tn.run("uname -a")
    if "UNIX_System_V" not in un and "4.0" not in un:
        sys.exit("%s does not look like Atari System V: %s" % (a.host, un.strip()))
    have, lines = installed(tn)
    if a.list:
        rows = []
        for n, f in features.items():
            v = f.get("version", 1)
            rows.append({"name": n, "title": f["title"], "available": v, "installed": have.get(n),
                         "live": f.get("live", True) is not False,
                         "changes": [{"version": k, "text": t} for k, t in changes_since(f, have.get(n, 0))]
                         if n in have else []})
        if a.json:
            print(json.dumps({"host": a.host, "system": un.strip(), "features": rows}, indent=1))
        else:
            print("%s: %s" % (a.host, un.strip()))
            for r in rows:
                state = ("version %d" % r["installed"]) if r["installed"] is not None else "not installed"
                newer = r["installed"] is not None and r["installed"] < r["available"]
                mark = "  NEWER: %d" % r["available"] if newer else ""
                only = "" if r["live"] else "  (new image only)"
                print("  %-13s %-14s%s%s" % (r["name"], state, mark, only))
                for c in r["changes"]:
                    print("      %d: %s" % (c["version"], c["text"]))
        tn.close()
        return
    picked = [n for n in a.features.split(",") if n]
    if not picked:
        sys.exit("give --features (or --list)")
    for n in picked:
        if n not in features:
            sys.exit("no such feature: %s" % n)
    order, blocked = plan(features, have, picked)
    if blocked:
        sys.exit("these can only come with a new image, not on a running system: %s"
                 % ", ".join(blocked))
    log("installed:", ", ".join("%s %d" % kv for kv in sorted(have.items())) or "(no record)")
    log("to run:", ", ".join("%s %s->%d" % (n, have.get(n, "-"), features[n].get("version", 1))
                             for n in order))
    opts = {}
    for s in a.set:
        k, v = s.split("=", 1)
        feat, opt = k.split(".", 1)
        opts.setdefault(feat, {})[opt] = v
    for n in order:
        for k in features[n].get("secret", []):
            ev = asvbuild.secret_env(n, k)
            if os.environ.get(ev) and k not in opts.get(n, {}):
                opts.setdefault(n, {})[k] = os.environ[ev]
    if a.settings is None:
        a.settings = "ask" if sys.stdin.isatty() else "keep"
    # the options each feature was last installed with on this system (the
    # runner records them): an update starts from those, not from the
    # patcher's defaults, for every option not given here
    # (no cd: where the directory is missing, on a system from before 1.8, a
    # failed cd makes the old sh drop the rest of the line, end mark included)
    rc, out = tn.run("for f in /etc/opt/sp1/options/*; do [ -f $f ] && echo \"== `basename $f`\" && cat $f; done")
    stored = {}; cur = None
    for l in out.splitlines():
        if l.startswith("== "):
            cur = stored.setdefault(l[3:].strip(), {})
        elif cur is not None and "=" in l:
            k, v = l.split("=", 1); cur[k] = v
    for n in order:
        f = features[n]
        skip = set(f.get("secret", [])) | set(f.get("bundle", {}))
        took = {k: v for k, v in stored.get(n, {}).items()
                if k in f.get("options", {}) and k not in skip and k not in opts.get(n, {})}
        if took:
            for k, v in took.items():
                opts.setdefault(n, {})[k] = v
            diff = {k: v for k, v in took.items() if str(f["options"][k]) != v}
            if diff:
                log("%s: as last installed here: %s" % (n, ", ".join("%s=%s" % kv for kv in sorted(diff.items()))))
    work = a.work or tempfile.mkdtemp(prefix="asv-live-")
    os.makedirs(work, exist_ok=True)
    ftp = asvremote.Ftp(a.host, a.ftp_port, "root", pw, log=log, telnet=tn)
    try:
        img = LiveImage(ftp, have)
        # a host step may use another feature's host-step output (amx
        # builds its module against the drivers step's kernel exports):
        # where that feature is installed already and not in this run, its
        # host step runs for its output alone; its payload is not sent
        extra = []
        used = {n: dict(features[n].get("options", {}), **opts.get(n, {})) for n in order}
        for n in order:
            for u in features[n].get("host_uses", []):
                if u not in order and u not in extra:
                    extra.append(u)
        for n in extra + order:
            f = features[n]
            if not f.get("host"):
                continue
            log("== %s: host step%s" % (n, " (its output only, for %s)" % ", ".join(
                m for m in order if n in features[m].get("host_uses", [])) if n in extra else ""))
            import importlib.util
            spec = importlib.util.spec_from_file_location("feat_" + n.replace("-", "_"),
                                                          os.path.join(f["dir"], f["host"]))
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            o = dict(f.get("options", {})); o.update(opts.get(n, {}))
            if n in order:
                used[n] = o
            fw = os.path.join(work, n); os.makedirs(fw, exist_ok=True)
            r = mod.run(img, fw, log, **o)
            if isinstance(r, dict) and (r.get("guest_disks") or r.get("outputs")):
                sys.exit("%s's host step makes disks; it cannot run on a live system" % n)
        open(os.path.join(work, "S75rpc.orig"), "wb").close()
        release = "source"
        if asvbuild.bundle_dir():
            m = json.load(open(os.path.join(asvbuild.bundle_dir(), "MANIFEST.json")))
            release = re.sub(r"[^A-Za-z0-9._-]", "_", m.get("name", "bundle"))
        tar = os.path.join(work, "payload.tar")
        guestrun.payload_tar(tar, features, order, work, release, used=used, keep=set(have))
        size = os.path.getsize(tar)
        log("payload %d KB" % (size >> 10))

        def room(d):
            rc, out2 = tn.run("df -k %s 2>/dev/null" % d)
            m = re.findall(r"\s(\d+)\s+(\d+)\s+(\d+)\s+\d+%", out2)
            return int(m[-1][2]) if rc == 0 and m else None

        # the payload is staged in UPD (on /var, a small slice); when it
        # does not fit there, UPD is a link to a place on /opt, which on a
        # patcher system has a slice of its own
        tn.run("[ -h %s ] && rm -f %s; mkdir -p %s" % (UPD, UPD, UPD))
        need = size * 3 >> 10
        free = room("/var/opt")
        if free is not None and free < need:
            big = room("/opt/.")
            if big is None or big < need:
                sys.exit("not enough room under /var/opt (%s KB free) or /opt (%s KB), about %d KB needed"
                         % (free, big, need))
            log("/var/opt has %d KB free: staging on /opt (%d KB free)" % (free, big))
            tn.run("rm -rf %s /opt/.sp1-update; mkdir -p /opt/.sp1-update && ln -s /opt/.sp1-update %s"
                   % (UPD, UPD))
        tn.run("rm -rf %s/rel %s/payload.tar" % (UPD, UPD))
        t0 = time.time()
        if a.scp:
            import shlex, subprocess
            log("sending the payload with scp")
            cmd = (["scp", "-O", "-q", "-o", "BatchMode=yes", "-o", "ConnectTimeout=30"]
                   + shlex.split(os.environ.get("ASVLIVE_SCP_OPTS", ""))
                   + [tar, "root@%s:%s/payload.tar" % (a.host, UPD)])
            r = subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            if r.returncode:
                sys.exit("scp failed: %s" % r.stdout.decode("latin1").strip())
        else:
            log("sending the payload by FTP")
            ftp.put(tar, UPD + "/payload.tar")
        log("sent in %d s" % (time.time() - t0))
        rc, out = tn.run("ls -l %s/payload.tar" % UPD)
        if str(size) not in out:
            sys.exit("the payload did not arrive whole: %s" % out.strip())
        rc, out = tn.run("cd %s && tar xf payload.tar && rm payload.tar && ls rel" % UPD, timeout=600)
        if rc:
            sys.exit("unpacking the payload failed: %s" % out.strip())
        # X stays up while its files change: run.sh's cp replaces a program
        # file, so the running copy goes on.  (Up to 1.8 this went to run
        # level 3 and back; on a system whose network does not survive
        # that switch the update was cut off there.)
        x_changed = False
        if any(features[n].get("live_stop_x") for n in order):
            rc, out = tn.run("who -r")
            x_changed = bool(re.search(r"run-level\s+4", out))
        result = run_live(a, tn, log, pw)
        if isinstance(result, asvremote.Telnet):
            settings(a, result, log, order)
            if x_changed and a.reboot:
                log("rebooting so that X starts from the new files")
                result.run("sync; sync")
                result.send("/sbin/init 6"); time.sleep(2); result.s.close()
                wait_up(a, log, pw).close()
                log("back up")
            elif x_changed:
                log("X still runs the programs from before the update: reboot the system "
                    "(init 6) to start the new ones")
        elif result is None and a.settings != "defaults":
            log("settings that were kept, if any: asvsettings on the system lists them")
    finally:
        ftp.close()
        if not a.work:
            shutil.rmtree(work, ignore_errors=True)


def start(tn, settings="keep"):
    tn.run("(cd /; LIVE=1 SETTINGS=%s REL=%s nohup sh %s/run.sh > %s/log 2>&1 < /dev/null &)" % (
        "defaults" if settings == "defaults" else "keep", REL, REL, UPD))


def settings(a, tn, log, order):
    """after the run: the features whose settings were kept, and, when
    asked for, the choice between the system's and the patcher's"""
    rc, out = tn.run("ls /etc/opt/sp1/settings 2>/dev/null")
    kept = [n for n in out.split() if n in order]
    if not kept:
        return
    rc, out = tn.run("/opt/sp1/bin/asvsettings list")
    log("settings that differ from the patcher's (asvsettings on the system shows and changes them):")
    print(out.rstrip())
    if a.settings != "ask":
        return
    for n in kept:
        while True:
            try:
                c = input("%s: [K]eep the system's settings (default), use the patcher's [D]efaults, "
                          "[S]how the differences? " % n).strip().lower()[:1]
            except EOFError:
                c = "k"
            if c == "s":
                rc, out = tn.run("/opt/sp1/bin/asvsettings diff %s" % n)
                print(out.rstrip())
                continue
            if c == "d":
                rc, out = tn.run("/opt/sp1/bin/asvsettings defaults %s" % n)
                log(out.strip() + " (they take effect at the next start)")
            elif c in ("", "k"):
                log("%s: kept" % n)
            else:
                continue
            break


def watch(tn, log, deadline):
    """follow the log until the runner says how it ended"""
    seen = 0; end = time.time() + deadline; quiet = 0
    while time.time() < end:
        rc, out = tn.run("cat %s/log" % UPD, timeout=120)
        if len(out) > seen:
            sys.stdout.write(out[seen:]); sys.stdout.flush(); seen = len(out); quiet = 0
        for k in ("LIVE DONE REBOOT", "LIVE DONE", "LIVE REBOOT", "BUILD FAILED"):
            if k in out:
                return k
        quiet += 1
        if quiet % 12 == 0:
            rc, ps = tn.run("ps -ef | grep 'rel/run.sh' | grep -v grep")
            if rc:
                return "GONE"
        time.sleep(5)
    return "DEADLINE"


def wait_up(a, log, pw):
    log("waiting for %s to come back" % a.host)
    time.sleep(60)
    end = time.time() + 1800
    while time.time() < end:
        try:
            return asvremote.Telnet(a.host, a.port, "root", pw, timeout=30, log=log)
        except (OSError, asvremote.LoginError, ConnectionError):
            time.sleep(15)
    sys.exit("%s did not come back within 30 minutes" % a.host)


def run_live(a, tn, log, pw):
    start(tn, a.settings)
    while True:
        how = watch(tn, log, a.deadline)
        if how == "LIVE DONE":
            log("done: the features are in")
            return tn
        if how == "LIVE DONE REBOOT":
            if a.reboot:
                log("done; rebooting so the changes take effect")
                tn.run("sync; sync")
                tn.send("/sbin/init 6"); time.sleep(2); tn.s.close()
                wait_up(a, log, pw).close()
                log("back up")
                return None
            log("done: reboot the system (init 6) for the changes to take effect")
            return tn
        if how == "LIVE REBOOT":
            if not a.reboot:
                sys.exit("a reboot is needed before the next feature: reboot (init 6), then run "
                         "this again with the same features (or use --reboot)")
            log("rebooting before the next feature")
            tn.send("sync; /sbin/init 6"); time.sleep(2); tn.s.close()
            tn = wait_up(a, log, pw)
            log("back up; carrying on")
            tn.run(": > %s/log" % UPD)
            start(tn, a.settings)
            continue
        if how == "BUILD FAILED":
            sys.exit("a feature failed: the log above, and %s/log on the system" % UPD)
        sys.exit("the run on the system stopped without saying why (%s): see %s/log there"
                 % (how, UPD))


if __name__ == "__main__":
    main()
