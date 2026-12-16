"""login: the options for the install script"""
import os, shutil

PORTS = {"off": "", "modem1": "m1", "modem2": "m2", "serial1": "s1", "serial2": "s2"}
SPEEDS = ("9600", "19200", "4800", "2400", "1200")


def run(img, work, log, start="x", serial="off", speed="9600"):
    speed = str(speed)
    if start not in ("x", "text"):
        raise SystemExit("login: start must be x or text")
    if serial not in PORTS:
        raise SystemExit("login: serial must be one of " + ", ".join(PORTS))
    if speed not in SPEEDS:
        raise SystemExit("login: speed must be one of " + ", ".join(SPEEDS))
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    with open(os.path.join(pay, "options"), "w", newline="\n") as f:
        f.write("level=%s\nport=%s\nspeed=%s\n" % ("4" if start == "x" else "2", PORTS[serial], speed))
    log("login: run level %s%s" % ("4 (X login)" if start == "x" else "2 (console login)",
                                   ", a login on %s at %s" % (serial, speed) if PORTS[serial] else ""))
