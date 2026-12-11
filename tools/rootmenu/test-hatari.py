#!/usr/bin/env python3
"""test-hatari.py IMAGE [CASE...]: the root-sector boot menu in Hatari on a
TT with TOS 3.06, booting a copy of IMAGE (an Atari System V disk) with
rootmenu.bin put in by the patcher's bootmenu feature.

Each case sets the NVRAM boot preference and the countdown, presses a key
(or none), and tells System V from TOS by the XBIOS trace: System V's
loader reads its sectors with DMAread, so a boot that went to System V
shows many DMAread calls after the menu; one that went back to the ROM
shows none.  Screenshots stay in WORK/CASE.

Environment: WORK (default ~/dev/rootmenu-test), HATARI (a Hatari with
--cmd-fifo and SCSI), TOS (default /usr/share/hatari/tos306us.img).
"""
import importlib.util, os, re, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
SP1 = os.path.dirname(os.path.dirname(HERE))
WORK = os.environ.get('WORK', os.path.expanduser('~/dev/rootmenu-test'))
HATARI = os.environ.get('HATARI', os.path.expanduser('~/dev/hatari-tt/build/src/hatari'))
TOS = os.environ.get('TOS', '/usr/share/hatari/tos306us.img')

spec = importlib.util.spec_from_file_location('bootmenu', os.path.join(SP1, 'builder', 'features', 'bootmenu', 'host.py'))
bootmenu = importlib.util.module_from_spec(spec); spec.loader.exec_module(bootmenu)

NVRAM = bytes.fromhex('0080000000000000112e2001ff00001a87') + bytes(31)

def nvram(pref):
    b = bytearray(NVRAM + b'\0\0')
    b[0], b[1] = 0, pref
    s = sum(b[:48]) & 0xff
    b[48], b[49] = (~s) & 0xff, s
    return bytes(b)

# name: NVRAM preference, countdown seconds, key (ASCII, '28' = Return,
# None = none), what should start
CASES = {
    'timeout-none': (0x00, 5, None, 'sysv'),
    'timeout-unix': (0x40, 5, None, 'sysv'),
    'timeout-tos': (0x80, 5, None, 'tos'),
    'key1-tospref': (0x80, 5, '1', 'sysv'),
    'key2-unixpref': (0x40, 5, '2', 'tos'),
    'return-tospref': (0x80, 5, '28', 'tos'),
    'return-unixpref': (0x40, 5, '28', 'sysv'),
    'nomenu-tos': (0x80, 0, None, 'tos'),
    'nomenu-unix': (0x00, 0, None, 'sysv'),
}

def run(image, name, case):
    pref, secs, key, want = case
    d = os.path.join(WORK, name)
    shutil.rmtree(d, ignore_errors=True)
    home = os.path.join(d, 'home'); os.makedirs(os.path.join(home, '.config', 'hatari'))
    img = os.path.join(d, 'hd0.img')
    subprocess.run(['cp', '--reflink=auto', '--sparse=always', image, img], check=True)
    bootmenu.install(img, secs, log=lambda *m: None)
    open(os.path.join(home, '.config', 'hatari', 'hatari.nvram'), 'wb').write(nvram(pref))
    fifo = os.path.join(d, 'fifo'); trace = os.path.join(d, 'trace.log')
    cmd = [HATARI, '--machine', 'tt', '--tos', TOS, '--memsize', '4', '--ttram', '16', '--monitor', 'mono',
           '--cpuclock', '32', '--mmu', 'on', '--addr24', 'off', '--fpu', '68882',
           '--harddrive', 'none', '--scsi', '0=' + img, '--fast-boot', 'on', '--sound', 'off',
           '--confirm-quit', 'no', '--statusbar', 'no', '--cmd-fifo', fifo,
           '--screenshot-dir', d, '--screenshot-format', 'png',
           '--trace', 'bios,xbios', '--trace-file', trace, '--log-file', os.path.join(d, 'hatari.log'),
           '--alert-level', 'fatal']
    env = dict(os.environ, HOME=home, SDL_VIDEODRIVER='offscreen', SDL_AUDIODRIVER='dummy')
    env.pop('WAYLAND_DISPLAY', None)
    p = subprocess.Popen(cmd, env=env, stdout=open(os.path.join(d, 'hatari.out'), 'w'), stderr=subprocess.STDOUT)
    def send(s):
        with open(fifo, 'w') as f:
            f.write(s + '\n')
    def text():
        try:
            return open(trace, errors='replace').read()
        except OSError:
            return ''
    def shot(tag):
        before = set(os.listdir(d))
        send('hatari-shortcut screenshot')
        for _ in range(20):
            time.sleep(0.25)
            new = [f for f in set(os.listdir(d)) - before if f.endswith('.png')]
            if new:
                os.rename(os.path.join(d, new[0]), os.path.join(d, tag + '.png'))
                return
    note = []
    try:
        end = time.time() + 60
        while time.time() < end and 'Kbshift' not in text():
            time.sleep(0.3)
        if 'Kbshift' not in text():
            note.append('the root sector never ran (no Kbshift)')
        else:
            mark = text().index('Kbshift')     # the root sector's first call
            if secs:
                end = time.time() + 20
                while time.time() < end and 'Bconstat' not in text()[mark:]:
                    time.sleep(0.2)
                time.sleep(0.5)
                shot('menu')
                if key is not None:
                    send('hatari-event keypress %s' % key)
            time.sleep(secs + 8 if key is None else int(os.environ.get("AFTER", "8")))
            shot('after')
            after = text()[mark:]
            reads = len(re.findall(r'DMAread', after))
            got = 'sysv' if reads >= 3 else 'tos'
            if got != want:
                note.append('wanted %s, got %s (%d DMAread calls after the menu)' % (want, got, reads))
        send('hatari-shortcut quit')
        p.wait(20)
    except subprocess.TimeoutExpired:
        p.kill(); note.append('killed')
    return note

def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    image = sys.argv[1]
    names = sys.argv[2:] or list(CASES)
    bad = 0
    for n in names:
        note = run(image, n, CASES[n])
        print('%-18s %s' % (n, 'ok' if not note else 'FAIL: ' + '; '.join(note)), flush=True)
        bad += bool(note)
    sys.exit(1 if bad else 0)

if __name__ == '__main__':
    main()
