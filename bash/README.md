# bash - GNU bash 5.2 for Atari System V

    sh build.sh          # -> work/bash, work/bash.1, work/bash.cat1

bash 5.2.37 cross-built on the PC as a static program: it needs no shared
library and no amx module. The patcher's `bash` feature installs it in
`/opt/bash/bin`, linked from `/opt/sp1/bin`.

- The patch is the AMIX build's (`../amix/bash`) plus one thing ASV's
  headers need: `sigjmp_buf`, which `<setjmp.h>` hides from an ANSI compile.
- Everything is compiled without optimisation, because gcc 2.7.2's optimiser
  miscompiles `long long` tests joined by `&&` and `||`. `expr.c` is the
  exception: the compiler aborts on it without `-O`. `tests/arith.sh` checks
  the shell's arithmetic for that: `bash tests/arith.sh` on the TT must
  print `arith: PASS`.
- `[[ string =~ regex ]]` is not there: ASV's libc has no `regcomp`.
- Checked in Hatari (2026-12-29): `tests/arith.sh` passes (64 cases, 38 s on
  the emulated 68030), and arrays, associative arrays, brace expansion,
  process substitution, here strings, `mapfile`, traps and `wait` work.
- bash is under the GPL, version 3 or later (`work/bash-5.2.37/COPYING`).
