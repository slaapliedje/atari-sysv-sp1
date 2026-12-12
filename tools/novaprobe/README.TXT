NOVAPROB.TOS - what a Nova graphics card on the VME bus shows
=============================================================

For writing an Atari System V driver for the Nova without the card at
hand. It only READS from the card: nothing on it is changed.

1. Copy NOVAPROB.TOS to a disk the TT can write to (a floppy or C:).
2. Under TOS, double-click it. It takes a few seconds, then says
   "NOVAPROB.TXT written" and waits for a key.
3. Send back both files it left next to itself:
      NOVAPROB.TXT   which Nova addresses answer, and the card's
                     registers (chip, memory, DAC and clock set-up)
      NOVAROM.BIN    the card's video BIOS (64 KB)

Best run twice, renaming the files in between (e.g. NOVAPROB.1 / .2):
once with the Nova's TOS driver loaded as usual, and once with it left
out of the AUTO folder (move it to another folder and restart), so we
see the card both set up and as it comes out of power-up.

Source: https://github.com/slaapliedje/atari-sysv-sp1 (tools/novaprobe).
GNU General Public License version 2.
