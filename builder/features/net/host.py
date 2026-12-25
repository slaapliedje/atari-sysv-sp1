"""net: the options for the install script, and sp1's dhcpc built static
for the image (it finds /etc/inet/hosts or hosts.net at run time)"""
import os, shutil, subprocess

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
DHCPC = os.path.join(SP1, "dhcpc")
CC = os.path.join(SP1, "rsync", "asv-static-cc")


def quad(v):
    p = v.split(".")
    return len(p) == 4 and all(x.isdigit() and int(x) < 256 for x in p)


def run(img, work, log, hostname="asv", mode="dhcp", ip="", netmask="255.255.255.0",
        gateway="", dns="", root_login="yes", dhcpc=""):
    if mode not in ("dhcp", "static"):
        raise SystemExit("net: mode must be dhcp or static")
    if not hostname or not all(c.isalnum() or c == "-" for c in hostname):
        raise SystemExit("net: the host name must be letters, digits and -")
    if mode == "static":
        for k, v, need in (("IP address", ip, True), ("netmask", netmask, True),
                           ("gateway", gateway, False), ("name server", dns, False)):
            if (need or v) and not quad(v):
                raise SystemExit("net: a fixed address needs %s as four numbers like 192.168.1.20%s"
                                 % ("the " + k, "" if need else " (or leave it empty)"))
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(os.path.join(pay, "dhcpc"))
    # in.rwhod stopped before the network goes at shutdown (sp1 release)
    shutil.copy(os.path.join(SP1, "release", "rwhod.init"), pay)
    with open(os.path.join(pay, "options"), "w", newline="\n") as f:
        for k, v in (("hostname", hostname), ("mode", mode), ("ip", ip), ("netmask", netmask),
                     ("gateway", gateway), ("dns", dns), ("root_login", root_login)):
            f.write("%s=%s\n" % (k, v))
    out = os.path.join(pay, "dhcpc", "dhcpc")
    if dhcpc:                       # a release bundle's, built static
        shutil.copy(dhcpc, out)
    else:
        build_dhcpc(work, out)
    for f in ("dhcpc.init", "install.sh"):
        shutil.copy(os.path.join(DHCPC, f), os.path.join(pay, "dhcpc"))
    log("dhcpc %s static (%d bytes)%s" % ("from the bundle," if dhcpc else "built", os.path.getsize(out),
        "; the lease configures the card at every boot" if mode == "dhcp" else "; off, netsetup dhcp turns it on"))
    log("net: %s, %s%s" % (hostname, mode, "" if mode == "dhcp" else " %s/%s, gateway %s, name server %s"
                           % (ip, netmask, gateway or "none", dns or "none")))


def build_dhcpc(work, out):
    env = dict(os.environ)
    env.setdefault("ASV_CROSS", os.path.expanduser("~/opt/asv-cross"))
    env.setdefault("ASV_SYSROOT", os.path.join(env["ASV_CROSS"], "m68k-cbm-sysv4", "sysroot"))
    r = subprocess.run([CC, "-O", "-o", out, os.path.join(DHCPC, "dhcpc.c")], capture_output=True, text=True, env=env)
    open(os.path.join(work, "cc.out"), "w").write(r.stdout + r.stderr)
    if r.returncode or not os.path.exists(out):
        raise SystemExit("net: dhcpc build failed, see %s/cc.out" % work)
