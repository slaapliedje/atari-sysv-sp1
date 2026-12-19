# ktt: the kernel's code runs from TT-RAM

The ASV kernel is loaded into ST-RAM and runs there. A TT reads ST-RAM
several times slower than TT-RAM, so every system call, interrupt and
page fault is paid at that rate, whatever memory the program lives in.

`ktt` is a loadable module (`../dlm`). When it loads it copies the pages
that hold the kernel's code to TT-RAM and has the MMU fetch instructions
from the copies. Data accesses go where they always went, nothing is
relinked and no address changes. Unloading puts everything back.

```
modadmin -l ktt        # load: "ktt: kernel code 2000-cffff runs from TT-RAM (...)"
modadmin -U ktt        # unload
```

The patcher's `drivers` feature installs it with `/etc/init.d/ktt`
(`/etc/rc2.d/S99ktt`), which loads it at the end of every boot;
`KTT=no` in `/etc/default/ktt` leaves it out.

## What it needs

- A 68030 TT with TT-RAM.
- The kernel handing out TT-RAM first (the `tuning` feature,
  `../kernel/patch-tune.py ttram-first`): the copy must land in TT-RAM.
- The memory map the stock kernel sets up (see the top of `ktt.c`).

Where one of these is missing the module says so on the console, changes
nothing and does not load.

## Measured

One real TT (32 MHz 68030, 10 MB ST-RAM, 256 MB TT-RAM), before and
after `modadmin -l ktt`:

| Test | Before | After |
|---|---|---|
| 60 program starts | 14.5 s | 10.1 s |
| `ls -lR /usr/lib /usr/bin` | 23.3 s | 16.4 s |
| 2.6 MB through a pipe, 512-byte blocks | 30.1 s | 23.5 s |
| request and reply over pipes | 4.8 ms | 3.8 ms |
| request and reply over TCP (loopback) | 13.8 ms | 9.4 ms |

## Mind

Anything that writes kernel code while the module is loaded (a kernel
debugger's breakpoint, a patch through `/dev/kmem`) writes the original,
which is no longer what runs. Unload the module first.

## Credit

The idea, and the trap with `vatopte()`, are Theiman's
(atari.love/systemv), who did it from user space with a system call
added to the running kernel. This module is written from his description.

## Build

```
sh driver-ktt/mkmod.sh dlm/asv/build/exports OUTDIR     # on the PC
```
