# tosrun: TOS programs on Atari System V

The first step of a GEM layer for ASV in the spirit of Apple's A/UX, which
ran Macintosh programs under Unix: `tosrun` runs an Atari TOS program as an
ordinary Unix process.

    tosrun [-m KB] [-v] PROGRAM [ARGUMENTS...]

    tosrun LHARC.TTP x archive.lzh
    tosrun -m 4096 big.ttp          # 4 MB beyond the program's own size
    tosrun -vv test.tos             # trace every call

In the patcher it is the feature `tosrun` (installed in `/opt/sp1/bin`).

## How it works

The TT's 68030 runs the program's own code. tosrun reads the program
(the GEMDOS header, text, data, BSS and the relocation stream), relocates
it into its own memory, builds the basepage (command line, environment,
the TPA bounds) and jumps to it with a0 = 0, as GEMDOS does.

ASV knows nothing of TOS's traps, and it turns them into signals that a
plain user program can catch; measured on ASV:

| Trap | Signal | Saved pc | Saved a7 |
|---|---|---|---|
| `trap #1` (GEMDOS) | SIGTRAP | at the trap (ASV treats it as a breakpoint); +2 to go on | 8 below the program's stack |
| `trap #13` BIOS, `#14` XBIOS, `#2` AES/VDI | SIGSYS | after the trap | 8 below the program's stack |

All other registers come back from the handler as they were, and d0 as
the handler sets it. So the handler, on its own stack (sigaltstack), reads
the call from the program's stack, does it with Unix calls and returns
the result in d0. One signal per call is cheap enough for console and
file programs. No kernel module is needed.

tosgem has a shorter way for GEM. A blinking text cursor alone makes about
sixty AES and VDI calls a second, and as signals those took 20% of a TT.
Bindings are `trap #2; rts`, four bytes, which `load()` replaces by `jmp
$1F00.w`: from there, in the page mapped at address 0, it goes on to
`gem_gate`, which calls the AES or VDI on a stack of its own. `trap #2` in
any other shape still works, through the signal. AtariWorks in Hatari at TT
speed: 7% idle, and 5 s of CPU time instead of 13 to type a line of 65
letters.

## What a program gets

- **Console:** the terminal (Cconin, Cconout, Cconws, Cconrs, Crawio,
  Crawcin, Cconis; BIOS Bconin, Bconout, Bconstat). Keyboard reads put
  the terminal in raw mode for as long as the program runs.
- **Files:** Fopen, Fcreate, Fread, Fwrite, Fseek, Fclose, Fdelete,
  Frename, Fattrib, Fdatime, Fdup, Fforce, Fsfirst/Fsnext (DTA),
  Dsetpath/Dgetpath, Dcreate, Ddelete, Dfree. A GEMDOS path loses its
  drive letter and its backslashes become slashes; a name that does not
  exist as written is looked for without regard to case, so `HELLO.TXT`
  finds `hello.txt`. New files keep the name as written. `Fseek` on a
  terminal returns 0 as on TOS's console, which is how C libraries tell
  a terminal from a file.
- **Arguments:** the Atari extended argument convention (ARGV in the
  environment, 127 in the command line's length byte), so arguments
  arrive whole whatever their length or spaces, with argv[0]; the
  command line also carries what fits for programs that read only that.
- **Environment:** PATH, TERM, HOME.
- **Memory:** Malloc/Mxalloc/Mfree/Mshrink from the Unix heap; the
  program's area is its own size plus `-m` KB (default 1024).
- **Time:** Tgetdate, Tgettime, XBIOS Gettime; Random.
- **Machine:** Sversion says GEMDOS 0.25 (TOS 3.06). MiNT's Ssystem
  answers cookie queries: `_CPU` 30, `_FPU` 68881/2, `_MCH` and `_VDO` TT,
  everything else missing, so a C library sees a TT with plain TOS and
  never needs supervisor mode to read the cookie jar.
- **Exit:** Pterm0/Pterm/Ptermres become the process's exit status.

Programs built with mintlib (gcc) run: stdio, floating point, time,
directories, malloc (`tests/libc.c`).

## GEM: tosgem

    cd ~/WORKS; tosrun WORKS.PRG    # or tosrun ~/WORKS/WORKS.PRG

tosrun hands a GEM program to `/opt/sp1/bin/tosgem`: one named .PRG, .APP or
.GTP, or with a `trap #2` in its text. It starts in its own directory, as
from the desktop, and files given as arguments get their whole TOS names.

`sh build.sh gem` makes `tosgem`: tosrun with `trap #2` (AES and VDI)
answered on X, every GEM window an X window of its own; design and order of
work in `../doc/gem-layer.md`.

- `gem.c`: X, the windows' surfaces, drawing, resource files
- `gemaes.c`: objects, events, menus, dialogs, windows, the AES's calls
- `gemvdi.c`: the VDI's calls
- `gemdata.h`: the Atari fonts, the alert icons and the fill patterns, from
  EmuTOS by `mkgemdata.py`

AtariWorks 1.207 works in its three parts, word processor, spreadsheet and
database: opening and saving, typing, bold, copy and paste, scrolling,
resizing, menus and dialogs, tried in Hatari with an X server and mwm on the
network. Not there yet: the program's own mouse shapes, graf_rubberbox and
dragbox, printing, starting other programs,
the X clipboard. It has run on a real TT.
Not tried yet: other GEM programs, two at once.

Fonts: tosgem answers as SpeedoGDOS does (vq_gdos, the FSMC cookie) and
gives programs the X server's typefaces at any size (gemfont.c): Helvetica,
Times, Courier and Charter, under Bitstream's font numbers. For sizes the
server has no bitmaps of, Courier and Charter come from Speedo outlines if
those are on its font path (the patcher installs them in
`/opt/sp1/lib/fonts/Speedo`, and tosgem adds that to the path of a server on
the same machine), the others from its own scaling. Bold and italic
keep the plain letters' widths, as GDOS's effects do and programs expect. `-G` runs a
program as on a system without GDOS. Not there: outlines as curves,
kerning, characters outside Latin-1.

## What stops a program (with a message)

- GEM (`trap #2`) where tosgem or X11R6.3 is not installed.
- Supervisor mode is not there, but Super(0) and Supexec succeed: most
  programs only want the system variables, and find a page at address 0 with
  a cookie jar (_CPU, _FPU, _MCH, _VDO), _sysbase and _drvbits in it.
  Privileged instructions stop the program.
- Touching the hardware or system variables: a bus error or segmentation
  fault, reported with the pc.
- Pexec only loads (mode 3, overlays); starting another program is not there yet.

Other calls answer EINVFN (-32), as a TOS without them would; `-v` names
them.

## Building and testing

    sh build.sh            # ./tosrun (static; needs ASV_SYSROOT)
    sh build.sh tests      # and tests/*.tos, *.ttp with m68k-atari-mint-gcc

- `tests/hello.tos`: no C library; command line, Cconws, BIOS Bconout,
  XBIOS Random, Fcreate/Fwrite/Fopen/Fread, Pterm(3) (exit status 3).
- `tests/probe.tos`: the stack pointer and registers around each kind of
  trap (how the table above was measured).
- `tests/libc.ttp`: a mintlib program; exit status 7.

All three run in Hatari (patcher test image); not yet on a real TT.
