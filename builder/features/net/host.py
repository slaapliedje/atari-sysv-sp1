"""net: the options for the install script, and sp1's dhcpc built static
for the image (it finds /etc/inet/hosts or hosts.net at run time)"""
import os, shutil, subprocess

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
DHCPC = os.path.join(SP1, "dhcpc")
CC = os.path.join(SP1, "rsync", "asv-static-cc")


def run(img, work, log, hostname="asv", mode="dhcp", ip="10.0.2.15", netmask="255.255.255.0",
        gateway="10.0.2.2", dns="10.0.2.3", root_login="yes", dhcpc=""):
    if mode not in ("dhcp", "static"):
        raise SystemExit("net: mode must be dhcp or static")
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(os.path.join(pay, "dhcpc"))
    # in.rwhod stopped before the network goes at shutdown (sp1 release)
    shutil.copy(os.path.join(SP1, "release", "rwhod.init"), pay)
    with open(os.path.join(pay, "options"), "w", newline="\n") as f:
        for k, v in (("hostname", hostname), ("mode", mode), ("ip", ip), ("netmask", netmask),
                     ("gateway", gateway), ("dns", dns), ("root_login", root_login)):
            f.write("%s=%s\n" % (k, v))
    if mode == "dhcp":
        out = os.path.join(pay, "dhcpc", "dhcpc")
        if dhcpc:                       # a release bundle's, built static
            shutil.copy(dhcpc, out)
        else:
            build_dhcpc(work, out)
        for f in ("dhcpc.init", "install.sh"):
            shutil.copy(os.path.join(DHCPC, f), os.path.join(pay, "dhcpc"))
        log("dhcpc %s static (%d bytes); the lease configures en0 at every boot" % ("from the bundle," if dhcpc else "built", os.path.getsize(out)))
    log("net: %s, %s%s" % (hostname, mode, "" if mode == "dhcp" else " %s/%s via %s dns %s" % (ip, netmask, gateway, dns)))


def build_dhcpc(work, out):
    env = dict(os.environ)
    env.setdefault("ASV_CROSS", os.path.expanduser("~/opt/asv-cross"))
    env.setdefault("ASV_SYSROOT", os.path.join(env["ASV_CROSS"], "m68k-cbm-sysv4", "sysroot"))
    r = subprocess.run([CC, "-O", "-o", out, os.path.join(DHCPC, "dhcpc.c")], capture_output=True, text=True, env=env)
    open(os.path.join(work, "cc.out"), "w").write(r.stdout + r.stderr)
    if r.returncode or not os.path.exists(out):
        raise SystemExit("net: dhcpc build failed, see %s/cc.out" % work)
