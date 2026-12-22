# tmod - a MOD player for Atari System V

Plays ProTracker modules through `/dev/audio` (`../driver-snd`, the TT's
8-bit DMA sound).

    tmod [-r rate] [-m] [-s sep] [-l] [-q] [-b] [-o out.wav] [file.mod | -]

| option | |
|---|---|
| `-r rate` | 6258, 12517, 25033 (default) or 50066 Hz, per song |
| `-m` | mono |
| `-s sep` | stereo separation 0-100 (default 70; 100 = the Amiga's hard left/right; taken to the nearest of 100, 75, 50, 25) |
| `-l` | loop until ^C, from where the song loops |
| `-q` | no position line |
| `-b` | benchmark: mix the whole song, send it nowhere, print the CPU time against the song's length |
| `-o file` | write an 8-bit WAV file instead of playing |
| `-` | read the module from standard input |

Reads 4-channel `M.K.`/`M!K!`/`FLT4`/`4CHN` modules, `6CHN`/`8CHN`/`FLT8`/
`OKTA`/`CD81`, `xxCH`, and 15-sample Soundtracker files. It plays
ProTracker 2's effects: arpeggio, slides, tone portamento, vibrato,
tremolo, sample offset, volume, jumps and breaks, fine slides, pattern loop,
retrigger, note cut and delay, pattern delay, finetune, speed and tempo.
Two kinds of odd file are handled as OpenMPT handles them:

- an 8-channel module saved with the 4-channel `M.K.` signature (the file
  is exactly the 8-channel length);
- patterns saved that the order list never plays (the samples sit at the
  end of the file after whole patterns).

`Fxx` with xx of 0x20 and above sets the tempo, as in ProTracker. A few
NoiseTracker-era modules mean it as a speed; OpenMPT guesses those and tmod
doesn't.

## Checking it

`sh build.sh host` makes `tmod-host`, which writes WAV files only. Rendered
with hard panning (`-s 100`) and compared with `openmpt123 --render
--stereo 100 --filter 1 --ramping 0` (no interpolation, as tmod) at the same
rate, four modules from libxmp's test set (ZONE-2A, crystals, sundance,
Gidion_Graveland, which is FLT8) agree in length within 0.2 s, in level
within 3%, and in waveform (correlation about 0.9 once aligned). OpenMPT
rounds each tick to a whole number of samples, so its songs run up to 0.2%
fast; tmod carries the fraction, as the Amiga's timer does.

## On the TT

`tmod -b` mixes a whole song without playing it. In Hatari (2026-12-22),
4 channels at 25 kHz stereo took 124% of the emulated CPU and 8 channels at
12.5 kHz 81%. Hatari doesn't model the TT's caches: a loop that takes 10
cycles on a 68030 takes 38 there (`calib`, 3.8x). On a real TT that
suggests about a third of the CPU for 4 channels at 25 kHz stereo, and
about a quarter for 8 channels at 12.5 kHz. **Not yet measured on a real
TT.** In Hatari, 12.5 kHz mono played without a dropout. The TT's output
of the asm loop is byte-identical to the host build's (System V `sum` of
the WAV).

When the sound runs dry, tmod says so at the end. The fixes are `-r 12517`
or `-m`.

The TT build mixes with 68030 assembly: phase 0's loop E from
`../tools/snd/mixbench.c` (an add.w fraction that sets X, addx.l for the
whole part, the volume from a word table), seven instructions a sample.
The host build uses the same arithmetic in C.

## Building

    sh build.sh          # ./tmod for ASV: ../rsync/asv-static-cc, static
    sh build.sh host     # ./tmod-host for this machine

gcc 2.7.2, C89, integer arithmetic only per sample, and no `long long` (its
optimiser miscompiles 64-bit code). The mixer works out how many samples a
voice can take before its sample's end and runs a plain loop over them.
Stereo separation is a shift (none, an eighth, a quarter or half of the
other side), not a multiply per sample.

The patcher's `tmod` feature installs it in `/opt/sp1/bin`.

Part of the Atari System V service pack: GPL version 2, see `../LICENSE`.
