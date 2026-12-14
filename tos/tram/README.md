# The ATW800/2's transputers from TOS

A TOS library for the transputer links of the ATW800/2 graphics card, and
`TMANDEL.PRG`, a demo in which the card's transputers and the 68030 draw a
Mandelbrot zoom together. The Atari System V driver and tools for the same
links are `driver-tlk` and `tools/tram` in this repository.

## TMANDEL

```
TMANDEL.PRG [-c] [-t] [-l]     -c  the 68030 does not help
                               -t  the transputers do not help
                               -l  log each frame to TMANDEL.LOG
```

The card is switched to 640x480 at 8 bits per pixel. Rows are handed out
in a scattered order, so each frame fills in evenly. The workers are:

- **the FPGA's T425**, which computes a row and writes it **straight into
  the card's video memory** (its 0x80600000). The host only sends it seven
  words per row.
- **a T800 in TRAM slot 1** ("+T" cards), which sends its rows back over
  the C011 link for the host to copy to the screen.
- **the 68030 (or 68020/40)**, which computes rows between servicing the
  links. When the rows run out, an idle transputer takes over the row the
  CPU is still on.

All three use the same 8.24 fixed-point arithmetic (`mandel.tas`,
`fixed.c`), so the picture is the same whoever draws a row. The palette
cycles all the while, and the TT's own screen shows the progress and who
drew how many rows.

Keys: Space pauses or continues the tour, `+` and `-` zoom, the arrows
move, `C` and `T` switch the 68030 and the transputers on or off, `R`
restarts and `Q` or Esc quits.

If TOS uses the card as its screen (XVDI), restart afterwards: the demo
sets its own mode.

### Measured in the Hatari fork (TT, 32 MHz 68030, emulated 40 MHz T425)

Seconds per frame on the opening tour:

| tour level | T425 alone | 68030 alone | together |
|---|---|---|---|
| 0 (64 iterations) | 54 | 160 | 49 |
| 3 (136 iterations) | 357 | 1033 | 292 |

Not yet run on a real card.

## Files

| file | what |
|---|---|
| `tlink.c`, `tlink.h` | find the card, reset, boot, POKE/PEEK, byte I/O with time limits |
| `probe.s` | a read with the bus-error vector guarded |
| `mandel.tas` | the transputer worker (253 bytes, booted from the link) |
| `fixed.c` | the 68030's identical arithmetic |
| `tmandel.c` | the demo |
| `build.sh` | builds with `m68k-atari-mint-gcc`, assembling `mandel.tas` with `tools/tram/tasm.py` |

The card's addresses: the window at 0x(FE)C00000 or 0x(FE)A00000 (the
address jumpers), found by its " cpm" id block; the FPGA link 0x540 below
the window's top; the C011 link at 0xFEFFFAC0 on a TT (0x00DFFA80 on a
Mega STE, untested). The link registers are laid out like an INMOS C011,
a byte register in the low byte of each word: +1 input, +3 output, +5
input status, +7 output status, +0x11 reset/error, +0x17 analyse.
