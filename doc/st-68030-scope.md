# Atari System V on an ST/STE with a 68030 (PAK68/3-style)

Scope, 2026-12-13. Nothing is built yet. Everything here comes from ASV
1.1-06's own `/stand/edt_data` and its unstripped kernel (`unix`, with
symbols), read on the PC; nothing has been run on an ST yet. Lines marked
**(verify)** are inferences that stage 1 below has to confirm.

The machine: a 68030 with MMU and caches (FPU optional) on an ST/STE board,
the rest of the machine on the ST's 8 MHz 68000 bus with 24 address lines,
booting PAK TOS (TOS 3.06 patched for the PAK). On MiSTer: the AtariST
core's ST/STE hardware, one MFP, ACSI, no RTC, no SCSI, no TT video, up to
14 MB ST-RAM.

## 1. What ASV depends on

ASV is built for the TT. The loader runs one probe program per row of
`/stand/edt_data` and gives the kernel the devices it found. A row flagged
`r` is required. The stock rows:

| Row | Address | Flag | What it is |
|---|---|---|---|
| CLOCK | 0xFFFF8960 | **r** | TT real-time clock (MC146818, index/data at 8961/8963) |
| MFP | 0xFFFFFA01 | **r** | **both** MFPs: 32 vectors from 64, i.e. the ST MFP and the TT MFP at 0xFFFFFA81 |
| USART | 0xFFFFFA01 | | the ST MFP's serial port |
| SCSI | 0xFFFF8780 | | TT SCSI: NCR 5380 plus the TT's SCSI DMA |
| HD, TP, ND | (SCSI) | | disks, tape and the network device, all on the SCSI driver |
| FFD | 0xFFFF8606 | | floppy through the ST DMA chip |
| SCCIO | 0xFFFF8C80 | | SCC serial ports (TT, Mega STE) |
| LA | 0xFEC0FFF0 / 0xFEC10000 | | Riebl/Lance Ethernet on the VME bus |
| CEN, PSG | 0xFFFF8800 | | YM2149: printer port, sound |
| IKBD | 0xFFFFFC00 | | keyboard ACIA |
| VIDEO | 0xFFFF8201 | | the shifter |

What the kernel does with them, beyond the probes:

1. **The system clock comes from the TT's RTC, through the TT MFP.**
   `start_sys_clock` hooks `rtcintr` to MFP **1** (the TT MFP), channel 14
   (GPIP 6), then programs the MC146818's periodic interrupt. With no RTC
   and no second MFP there is no clock tick at all.
2. **Every `splx` writes the interrupt masks of both MFPs**: 0xFFFFFA13 and
   0xFFFFFA93 (`movep` at +0 and +128). That's thousands of writes a
   second. On an ST the second address has nothing behind it, so it
   bus-errors.
3. **The SCU.** `scuinit` writes 0x00EA to 0xFFFF8E00; `scuvme` sets bits in
   0xFFFF8E0C. The SCU exists only on the TT and Mega STE.
4. **The console's video** (`vidinit`, `setvideomode`):
   - reads the TT shifter's mode register (0xFFFF8262) to see which mode
     TOS left
   - writes it on every mode change
   - clears and writes the TT palette (0xFFFF8400-0xFFFF85FF)

   The mode table already has ST low, ST medium and ST high (640x400 mono)
   beside the three TT modes, and the screen memory is the kernel's own
   allocation, so ST high works once those three registers stop
   bus-erroring.
5. **Memory sizing** (`memsize`, table `pdesc`) has two ranges:
   - **ST-RAM** from 0 to 0xA00000 (10 MB)
   - **TT-RAM** from 0x01000000 to 0x7FF00000

   Each is probed by reading every 4 KB until a bus error. If addresses
   above 16 MB alias ST-RAM, the TT-RAM probe never stops. Our
   `kernel/patch-ttram.py` already rewrites this code for big TT-RAM, so
   it's a known place to patch.
6. **FPU:** optional. The kernel has a no-FPU path (`nofpu`, `fpu_type` 0).
7. **Disk:** only SCSI, through the 5380 driver. ACSI isn't supported, and
   the boot needs it twice: the loader's mini kernel (`/stand/mUNIX`) and
   the kernel both mount root through the SCSI driver.
8. **The LA probe at 0xFEC0FFF0 is dangerous** on a 24-bit machine. If
   0xFExxxxxx were to alias 0x00xxxxxx, it would land at 12 MB, inside a
   14 MB ST-RAM, and the kernel would treat RAM as an Ethernet chip. This
   happened on the real TT with the ATW800/2 in the way.

## 2. For each: core or kernel

Two kinds of machine should be able to run this:

- **the MiSTer core**, which can grow small pieces of TT hardware cheaply
- **real PAK68/3 STs**, which can't

The plan targets the MiSTer core first, with every core-side piece kept
small, and keeps a kernel-only path open for real PAKs later (stage 5).

| Need | Recommended for the MiSTer core | Kernel-only alternative (real PAK, later) |
|---|---|---|
| Address decoding above 16 MB | **Core:** a physical access with A31-A24 = 0x00 or 0xFF goes to the ST (0xFFFF8xxx = ST I/O, as on the TT). 0x01xxxxxx goes to FastRAM if fitted, otherwise a **bus error**. Everything else (0xFExxxxxx VME and the rest) **bus-errors**, never aliases. | Patch `pdesc` to drop the TT-RAM range; remove the LA row. |
| RTC + clock tick | **Core:** an MC146818-compatible RTC at 0xFFFF8961 (index) / 0xFFFF8963 (data), time from the HPS, with the periodic-interrupt divider (RS bits) and the IRQ wired to the second MFP's GPIP 6 | Rewrite `start_sys_clock` to tick from ST MFP Timer C, and keep time without an RTC (NTP or a date at boot) |
| Second MFP | **Core:** a second 68901 at 0xFFFFFA81 (odd bytes, as on the TT), vectors programmed by the kernel. At minimum: IERA/B, IPRA/B, ISRA/B, IMRA/B, VR, AER, DDR and GPIP 6 as an input from the RTC. Timers and the USART can be absent. | Patch `splx` (two `movep`s), `mfpinit`/`mfp_setup` and `mfp_intrreq` to use one MFP; plus the clock change above |
| SCU | Core: a write-accept register at 0xFFFF8E00-0xFFFF8E0F (reads return the last write) | Patch `scuinit`/`scuvme` to return |
| TT shifter mode + palette | Core: 0xFFFF8262 readable and writable, mode bits 8-10 mirrored to and from the ST resolution register (0 = low, 1 = medium, 2 = high); 0xFFFF8400-0xFFFF85FF write-accept | Patch `vidinit`/`setvideomode` to use 0xFFFF8260 and the ST palette. **We'll probably do this one in the kernel anyway**, since it's small. |
| Disk | **Kernel (sp1):** a new ACSI host adapter driver. It uses the same ST DMA chip as the floppy driver (FFD), so ACSI targets look like SCSI disks to HD, with ICD-style 10-byte commands for disks over 1 GB. The core keeps its existing ACSI. | Same |
| ST-RAM above 10 MB | Kernel: patch `pdesc` so the ST range ends at 0xE00000 (14 MB) | Same |
| Network | Later: the existing SCSI DaynaPORT path doesn't exist without SCSI. An ACSI DaynaPORT, or the NetUSBee-style cartridge driver (`driver-nu`, already in sp1), would serve. | Same |

The other way round, a core-side NCR 5380 with TT SCSI DMA at
0xFFFF8700/0xFFFF8780 wired to the core's disk images, would make the stock
kernel's disk work unchanged. But it's far more FPGA work than an ACSI
driver is kernel work, and it would never help a real PAK. I'd only take
it if the ACSI driver hits a wall in the mini kernel (stage 2).

## 3. Minimums

- **RAM:** 8 MB. ASV's own minimum: the kernel is about 850 KB before
  buffers, and X needs more. 14 MB ST-RAM is comfortable for a console
  system; FastRAM at 0x01000000 helps X and builds.
- **Disk:** one ACSI disk image, 1 GB (the stock image size). Root on ACSI
  needs the ACSI driver (stage 2).
- **Console:** ST high (640x400 mono) on the Viking-less shifter with the
  IKBD, or the ST MFP's serial port (USART) on MiSTer's USB serial
  redirect. Serial is the fallback while video is being patched.
- **TOS:** PAK TOS. It sets up the PMMU and its DMAread reaches ACSI. ASV's
  root sector boot code uses DMAread (sp1's `tools/rootmenu` boot menu
  does), so the first stage of the boot doesn't care whether the disk is
  ACSI or SCSI. **(verify** for the loader itself.)
- **CPU:** 68030 with MMU. The caches are fine. FPU optional.

## 4. Staged plan (Hatari first)

Hatari already does an STE with a 68030 and MMU. Our fork can add
whatever the core will add, so each stage is proven before any FPGA work.

1. **Stage 1, the bare boot in Hatari.** STE, 68030, MMU, `--addr24 on`,
   PAK TOS (or TT TOS 3.06 if Hatari lets it run on an ST), the stock
   image on ACSI. Expect it to die at once.
   - Record where: the loader, the mini kernel, or the kernel.
   - Add one line to the fork that logs every bus error's address.
   - That list replaces every **(verify)** above.
2. **Stage 2, disk.**
   - Write the ACSI host driver in sp1 and its EDT row and probe (the
     `mkedtp.py` way).
   - Build it into the kernel and the mini kernel. The mini kernel is the
     hard part: find out how `/stand/mUNIX` is built (cunix with a smaller
     `system` file) **(verify)**.
   - Proven when root mounts from ACSI in Hatari (a TT with an ACSI disk
     can test this before any ST work).
3. **Stage 3, the TT-lite pieces in the Hatari fork, behind an option**
   (say `--machine ste --pak`):
   - the address decoding rule
   - the RTC at 0xFFFF8961 with its periodic IRQ
   - the second MFP at 0xFFFFFA81
   - SCU and TT video write-accept

   Plus the kernel patches: `pdesc`, video. Proven when the stock-plus-sp1
   image boots to a console login and stays up (clock ticking, `date`
   right) on an STE in Hatari.
4. **Stage 4, the MiSTer core.**
   - Hand the mister session the exact register behaviour Hatari needed,
     from stage 3's code.
   - Boot the same image on the core.
   - Add the patcher feature that makes a PAK image (EDT rows, kernel
     patches, ACSI driver).
5. **Stage 5, real PAK68/3 STs.**
   - The kernel-only column above: the Timer C clock, one MFP, no RTC.
   - Only worth it if someone with a PAK wants it; it touches the
     scheduler's clock and interrupt masking, the riskiest code to patch.

## Open questions for the core

- Does the PAK design decode A24-A31, or does it mirror? The rule in
  section 2 assumes the core can make it bus-error.
- FastRAM: if the core adds it, put it at 0x01000000 and bus-error past
  its end, so `memsize` stops there.
- Which serial port MiSTer redirects: the ST MFP's USART is the one ASV
  already drives.
