"""users: hash the passwords here (DES crypt, as ASV's passwd does) and
hand install.sh the hashes, never the passwords"""
import os, re, sys, shutil

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from descrypt import crypt                          # noqa: E402

LOGIN = re.compile(r'[a-z][a-z0-9_]{0,7}$')
TAKEN = {"root", "croot", "kroot", "daemon", "bin", "sys", "adm", "nobody", "setup", "powerdown",
         "sysadm", "checkfsys", "makefsys", "mountfsys", "umountfsys", "uucp", "nuucp", "vmsys",
         "oasys", "lp", "guest", "listen", "nobody"}


def q(v):
    """a value for the sh options file"""
    return "'" + v.replace("'", "'\\''") + "'"


def key(v, what):
    v = v.strip()
    if v and not re.match(r'(ssh-(ed25519|rsa|dss)|ecdsa-sha2-\S+) [A-Za-z0-9+/=]+( .*)?$', v):
        raise SystemExit("users: %s is not an OpenSSH public key line (ssh-ed25519 AAAA... comment)" % what)
    return v


def run(img, work, log, root_password="", guest="lock", user="", user_password="", full_name="",
        shell="/sbin/sh", ssh_key="", root_ssh_key="", root_home="/"):
    if root_home not in ("/", "/root"):
        raise SystemExit("users: root_home must be / or /root")
    if guest not in ("lock", "keep"):
        raise SystemExit("users: guest must be lock or keep")
    if user and (not LOGIN.match(user) or user in TAKEN):
        raise SystemExit("users: login name %r: 1 to 8 lower-case letters, digits or _, starting with a "
                         "letter, and not a system login" % user)
    if user_password and not user:
        raise SystemExit("users: a password but no login name")
    if ':' in full_name or '\n' in full_name:
        raise SystemExit("users: the full name cannot have ':'")
    if not re.match(r'/[A-Za-z0-9_/.-]+$', shell):
        raise SystemExit("users: shell %r is not a path" % shell)
    ssh_key, root_ssh_key = key(ssh_key, "ssh_key"), key(root_ssh_key, "root_ssh_key")
    for what, pw in (("root", root_password), ("your", user_password)):
        if len(pw) > 8:
            log("users: NOTE: %s password is longer than 8 characters; ASV's DES crypt uses only "
                "the first 8" % what)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    with open(os.path.join(pay, "options"), "w", newline="\n") as f:   # LF on Windows too
        f.write("root_hash=%s\n" % q(crypt(root_password) if root_password else ""))
        f.write("guest=%s\n" % q(guest))
        f.write("user=%s\n" % q(user))
        f.write("user_hash=%s\n" % q(crypt(user_password) if user_password else ""))
        f.write("full_name=%s\n" % q(full_name))
        f.write("shell=%s\n" % q(shell))
        f.write("root_home=%s\n" % q(root_home))
    for name, k in (("user.key", ssh_key), ("root.key", root_ssh_key)):
        if k:
            open(os.path.join(pay, name), "w", newline="\n").write(k + "\n")
    log("users: root password %s, guest %s, %s" % (
        "set" if root_password else "unchanged", guest,
        "account %s%s%s" % (user, " with a password" if user_password else " (no password)",
                            " and an ssh key" if ssh_key else "") if user else "no new account"))
    if not root_password:
        log("users: WARNING: root keeps no password; anyone on the network can log in as root")
