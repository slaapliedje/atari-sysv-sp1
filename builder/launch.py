"""launch.py - start the patcher window, installing PySide6 first if it is missing.

The bundle's double-click launchers (ASV Patcher.bat, ASV Patcher.command,
asv-patcher.sh) run this, so a user needs only Python itself.
"""
import os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))


def pause(msg):
    print(msg)
    try:
        input("Press Enter to close this window.")
    except EOFError:
        pass


def main():
    if sys.version_info < (3, 10):
        pause("The patcher's window needs Python 3.10 or newer (PySide6 needs it); this is %s.\n"
              "The command line still works: python3 builder/asvbuild.py --help" % sys.version.split()[0])
        return 1
    try:
        import PySide6  # noqa: F401
    except ImportError:
        print("The patcher's window needs PySide6 (Qt for Python), which is not installed.")
        try:
            ans = input("Install it now with pip (about 200 MB, once)? [Y/n] ").strip().lower()
        except EOFError:
            ans = "n"
        if ans not in ("", "y", "yes"):
            pause("Install it yourself with:  %s -m pip install PySide6" % sys.executable)
            return 1
        cmd = [sys.executable, "-m", "pip", "install", "--user", "PySide6"]
        if sys.prefix != getattr(sys, "base_prefix", sys.prefix):   # a venv: no --user
            cmd.remove("--user")
        if subprocess.call(cmd) != 0:
            # Some Linux systems refuse pip outside a venv (PEP 668)
            pause("pip could not install PySide6. Install your system's PySide6 package "
                  "(e.g. python3-pyside6, pyside6), or make a venv, then run this again.")
            return 1
    sys.path.insert(0, HERE)
    os.chdir(HERE)
    import runpy
    try:
        runpy.run_path(os.path.join(HERE, "asvgui.py"), run_name="__main__")
    except SystemExit as e:
        return e.code or 0
    except Exception:
        import traceback
        traceback.print_exc()
        pause("The patcher stopped with an error (above).")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
