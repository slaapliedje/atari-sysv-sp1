# arith.sh - run with the new bash on the TT: bash arith.sh
# The shell's 64-bit arithmetic, above all what gcc 2.7.2's optimiser gets
# wrong (long long tests joined by && and ||): expr.c is the one file built
# with -O. Prints "arith: PASS n" or each failure.
n=0 bad=0
t() { n=$((n+1)); if [ "$(($1))" != "$2" ]; then bad=$((bad+1)); echo "FAIL: $1 = $(($1)), want $2"; fi; }
B=$((1<<40)) Z=0 N=$((-(1<<40)))
t '0 && 0' 0; t '0 && 1' 0; t '1 && 0' 0; t '1 && 1' 1
t '0 || 0' 0; t '0 || 1' 1; t '1 || 0' 1; t '1 || 1' 1
t 'B && B' 1; t 'B && Z' 0; t 'Z && B' 0; t 'B || Z' 1; t 'Z || B' 1; t 'Z || Z' 0
t 'N && N' 1; t 'N || Z' 1; t 'Z || N' 1; t '(1<<32) && (1<<32)' 1; t '(1<<32) || 0' 1
t 'B > 5 && B > 6' 1; t 'B < 5 || B < 6' 0; t 'B < 5 || B > 6' 1; t 'B > 5 && B < 6' 0
t 'N < 0 && B > 0' 1; t 'N > 0 || B < 0' 0; t 'B == B && N == N' 1; t 'B != B || N != N' 0
t 'B >= B && B <= B' 1; t 'B > B || B < B' 0; t '!B' 0; t '!Z' 1; t '!!N' 1
t 'B ? 3 : 4' 3; t 'Z ? 3 : 4' 4; t '(1<<32) ? 3 : 4' 3
t '1<<40' 1099511627776; t 'B*B/B' 0; t 'B*3/3' 1099511627776; t 'B+N' 0; t 'B-1' 1099511627775
t '9223372036854775807' 9223372036854775807; t '-9223372036854775807-1' -9223372036854775808
t '9223372036854775807+1' -9223372036854775808; t 'B % 1000' 776; t 'N / 3' -366503875925
t 'N % 1000' -776; t 'B >> 8' 4294967296; t 'N >> 8' -4294967296; t 'B & (B+1)' 1099511627776
t 'B | 1' 1099511627777; t 'B ^ B' 0; t '~Z' -1; t '2**40' 1099511627776; t '3**39' 4052555153018976267
t '0x7fffffffffffffff' 9223372036854775807; t '64#zz' 2275; t '077' 63
x=5; t 'x++ + ++x' 12; t 'x' 7; t 'x += B, x' 1099511627783; t 'x -= B' 7; t 'x <<= 33' 60129542144
i=0 s=0; while ((i < 1000 && s >= 0)); do ((s += i * 1000000007, i++)); done; t 's' 499500003496500
for ((i = 0, s = 0; i < 70; i++)); do ((s |= (i % 3 == 0 || i % 5 == 0) << (i % 60))); done; t 's' 201858902918469225
if [ $bad = 0 ]; then echo "arith: PASS $n"; else echo "arith: $bad of $n FAILED"; exit 1; fi
