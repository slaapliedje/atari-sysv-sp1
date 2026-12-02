# builder - the sp1 patcher

Builds an Atari System V disk image from a base image and the features
you pick, so a user assembles their own system instead of taking the
whole sp1 card: only the kernel memory fix, or that plus the DaynaPORT
driver, or everything.

    python3 asvbuild.py --list
    python3 asvbuild.py --base asv-vanilla-runtime.img --out mytt.img \
        --features kernel-ttram --set kernel-ttram.ttram_mb=256

The base image is left untouched; `--out` is a copy with the features
applied. The build log and the files each feature worked on are in
`--out`.work/.

## Base images

Any ASV image whose root is UFS and whose /stand is BFS: tenox's vanilla
Production 1.0 + 1.1-06 images (osarchive) and the sp1 card. The file
systems are found by their magic numbers (asvlib.scan), not by the
partition table.

## Features

One directory each under features/:

- `feature.json`: title, description, `requires` (other features),
  `options` with their defaults (`--set feature.option=value` overrides).
- `host.py`: `run(img, work, log, **options)`, run on the PC with
  `asvlib.Image` (root UFS and /stand BFS read; same-size in-place
  writes). For patches that change bytes, not files.
- an install script run inside ASV under Hatari (payload disk + rc hook,
  as release/build.py does it): not wired up yet. Needed by every feature
  that adds files.

Features so far:

- `kernel-ttram`: the ~128 MB RAM ceiling lifted (kernel/patch-ttram.py)
  in /boot/KERNEL, /boot/PLATFORM, /stand/unix and /stand/mUNIX. Verified
  on the vanilla 1.1-06 runtime image: 4 MB ST-RAM + 256 MB TT-RAM boots
  (272,621,568 bytes real memory) where the stock kernel reset-looped.
