# md: WiFi through a SidecarTridge (MD/Net)

A network driver for Atari System V for the
[SidecarTridge Multi-device](https://sidecartridge.com) running
[MD/Net](https://github.com/neilrackett/md-net), Neil Rackett's firmware
that turns the cartridge's Pico W into a WiFi bridge. The cartridge
passes whole Ethernet frames; ASV's own TCP/IP runs over them, so the
interface `md0` behaves like any Ethernet card.

It is a loadable module (`/etc/conf/mod.d/md`, `/dev/md0`), in the
patcher's drivers pack. The network set-up at boot finds the cartridge
by itself (`/etc/init.d/netcard`), ahead of the other cards.

## Setting the cartridge up

This is done once, outside ASV:

1. Put the Booster firmware (v2 or later) on the Pico and give it your
   WiFi in its web page. The Pico's radio is 2.4 GHz only.
2. Copy MD/Net's `.uf2` and `.json` from its releases page into `/apps`
   on the cartridge's microSD card, and start MD/Net from Booster.
3. At power-on the screen shows `MD/Net connected: <address>` before
   the system boots.

Booster's own screens are drawn for ST resolutions and come out
garbled in TT medium; its web page does the same job.

## What to know

- **The address is the cartridge's.** The cartridge takes a DHCP lease
  itself and the Atari shares its MAC and IP address; it does not pass
  DHCP's answers on. In DHCP mode the boot scripts read the lease from
  the cartridge (`dhcpc` does this when its device is `/dev/md0`). A
  fixed address set in the patcher is used as it is.
- **One cartridge port.** A NetUSBee cannot be plugged in at the same
  time; the boot script tries the SidecarTridge first and leaves the
  NetUSBee's probe alone when it answers.
- **`mdstat`** prints the link state, the address and the counters.
- No interrupt reaches the cartridge port: the driver polls on every
  clock tick, as the NetUSBee's does.

## Tested

On a TT030 (32 MHz, TOS 3.06, MD/Net 1.1.0, Booster 2.5.0), 2026-12-16:
pings of 1400 bytes, and 1 MB copied each way over SSH came back
identical, at about 30 KB/s (SSH's own cost on the TT included). No
bad frames, lost acks or resyncs in the counters. Not tried on other
machines.

## How it talks

Written from md-net's `docs/mailbox-protocol.md`; no code is taken from
md-net (GPL-3). In short: the cartridge port has no write line, so the
Atari reads a header and received frames from the window at `0xFA4000`
(an 8-frame ring at `0xFAC000`), and "writes" by reading an address in
`0xFB0000` whose bits carry a channel and a byte. The header of `md.c`
has the details.

## Files

| File | What |
|---|---|
| `md.c` | the driver (DLPI half shared with `driver-nu`) |
| `md.h` | the counters `mdstat` reads |
| `mdstat.c` | link, address and counters |
| `mkmod.sh` | builds the module on the PC |
| `strcf.md` | linking `md0` under IP by hand: `slink -c strcf.md mdup` |
