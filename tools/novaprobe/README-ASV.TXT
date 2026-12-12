novaprobe for Atari System V - what a Nova graphics card shows
==============================================================

The same read-only probe as NOVAPROB.TOS, run under ASV over telnet.
Nothing on the card is written.

1. Copy the file "novaprobe" to the TT in BINARY mode, e.g. from the PC:
      ftp <tt-address>      (log in, then:)
      binary
      put novaprobe /tmp/novaprobe
      quit
2. telnet in, become root, and run it:
      cd /tmp
      chmod +x novaprobe
      ./novaprobe > novaprobe.txt
3. Fetch both files back (ftp, binary mode):
      get /tmp/novaprobe.txt
      get /tmp/NOVAROM.BIN

Under ASV the Nova's TOS driver has not run, so this shows the card as it
comes out of power-up. NOVAPROB.TOS run under TOS (with the Nova driver
loaded) shows it after that driver has set it up; both are useful.

Source: https://github.com/slaapliedje/atari-sysv-sp1 (tools/novaprobe).
GNU General Public License version 2.
