#!/bin/sh
set -u
cd "$(dirname "$0")/.."
R=${RIGC:-build/rigc}
T=build/t
mkdir -p "$T"
fail=0
ok() { echo "{\"test\":\"$1\",\"ok\":true}"; }
bad() { echo "{\"test\":\"$1\",\"ok\":false,\"got\":\"$(printf '%s' "$2" | tr '\n"\\' ' __')\"}"; fail=1; }

rm -rf "$T/stddir" "$T/stdbig"
mkdir -p "$T/stddir/sub" "$T/stdbig" "$T/std_r0" "$T/std_t3"
: > "$T/stddir/alpha"; : > "$T/stddir/beta"; ln -s alpha "$T/stddir/link"
i=0; while [ $i -lt 1000 ]; do : > "$T/stdbig/file_with_a_long_name_for_refill_$(printf %04d $i)"; i=$((i+1)); done

dis() { objdump -D -b binary -m i386:x86-64 -M intel --start-address=128 "$1"; }

std() {
  name=$1 want=$2
  for cfg in base r0 t3; do
    case $cfg in
      base) out="$T/std_$name"; flags="" ;;
      r0) out="$T/std_r0/std_$name"; flags="--regs 0" ;;
      t3) out="$T/std_t3/std_$name"; flags="--threads 3 --chunk 1" ;;
    esac
    if ! $R "tests/std/$name.rig" -o "$out" $flags 2>"$out.err"; then bad "std:$name:$cfg:compile" "$(cat "$out.err")"; continue; fi
    got=$("$out" 2>"$out.err"); code=$?
    [ "$code" = 0 ] && ok "std:$name:$cfg:exit" || bad "std:$name:$cfg:exit" "$code $(cat "$out.err")"
    [ "$got" = "$want" ] && ok "std:$name:$cfg:stdout" || bad "std:$name:$cfg:stdout" "$got"
  done
  dis "$T/std_$name" | grep -qE '\s((add|sub|mul|div)(sd|ss|ps)|movsd|movss|movaps|movups|ucomisd|cvtsi2sd|cvttsd2si|cvtss2sd|cvtsd2ss|movq|movd|broadcastss)\s' \
    && bad "std:$name:no_legacy_sse" "legacy SSE found" || ok "std:$name:no_legacy_sse"
}

std mem ""
std str ""
for name in mem str; do
  d=$(dis "$T/std_$name")
  for want in 'vpcmpeqb +ymm[0-9]+' 'vpmovmskb +[a-z0-9]+,ymm[0-9]+' 'vmovdqu +(YMMWORD PTR \[[^]]+\],ymm[0-9]+|ymm[0-9]+,YMMWORD PTR)'; do
    echo "$d" | grep -qE "$want" && ok "std:$name:simd:$want" || bad "std:$name:simd:$want" "missing"
  done
done
if $R tests/std/bench_find.rig -o "$T/std_bench_find" 2>"$T/std_bench_find.err"; then
  b=$("$T/std_bench_find"); [ $? = 0 ] && echo "$b" || bad std:bench_find "$b"
else bad std:bench_find:compile "$(cat "$T/std_bench_find.err")"; fi
std fmt "$(cat <<'EOF'
abc
cstr: a long string that is longer than the cap
01234567890123456789
0 -42 9223372036854775807 -9223372036854775808
0 ff deadbeef ffffffffffffffff 8000000000000000
[   5|  -12|123456|7|  -9223372036854775808]
3.14
-3
3
0.13
-0.00
1
0.1
2.00
-2.00
123.456000000
0.0
0.000
1.500000000
8
100000000000000000000.00
-10000000000000000000
8900000000000000000.0
0.000001
0.000001
100.0
nan
inf
-inf
nan
179769313486231680000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000
EOF
)"
std io "io ok"
[ "$(cat "$T/std_io.txt")" = "hello io" ] && ok std:io:file || bad std:io:file "$(cat "$T/std_io.txt")"
std time ""
std term "$(printf '\033[2J\033[H\033[3;12H\033[?25l\033[?25h\033[38;5;196m\033[0m')"
[ "$(cat "$T/std_term.out")" = "$(printf '\033[2J\033[H\033[3;12H\033[?25l\033[?25h\033[38;5;196m\033[0m')" ] && ok std:term:file || bad std:term:file "$(od -c "$T/std_term.out")"
std env ""
std shm ""
std thread "$(python3 -c 'import os; print(len(os.sched_getaffinity(0)))')"
std sort ""
std atomics "$(printf '10 7 20 20 -7 2147483647 2147483647 -1 0 1078530011 1082427374 77\n20000 19999 -19999 10000 60000 199990000')"
d=$(dis "$T/std_atomics")
for want in 'lock xadd +DWORD PTR \[r[a-z0-9]+\],r[a-z0-9]+d' 'lock cmpxchg +DWORD PTR \[r[a-z0-9]+\],r[a-z0-9]+d' 'xchg +DWORD PTR \[r[a-z0-9]+\],r[a-z0-9]+d' \
  'xchg +QWORD PTR \[r[a-z0-9]+\],r[a-z0-9]+' 'cmovl +r[a-z0-9]+d,' 'cmovg +r[a-z0-9]+d,' 'vaddss +xmm15,xmm15,' 'vmovd +xmm15,eax' 'vmovd +r[a-z0-9]+d,xmm15'; do
  echo "$d" | grep -qE "$want" && ok "std:atomics:op:$want" || bad "std:atomics:op:$want" missing
done
std tex "$(python3 tools/vecref.py tex)"
std math_special "$(cat tests/std/math_special.want)"
std gpulist "$(cat tests/std/gpulist.want)"
std vec ""
std kcpu ""
std drm ""
std math_ops "$(printf '3f000000\n3f3504f3\n41200000\n3c1374bd\n7f800000\n0')"
d=$(dis "$T/std_math_ops")
for want in 'vsqrtss +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+' 'vmovss +xmm15,DWORD PTR \[rip\+0x' 'vdivss +xmm[0-9]+,xmm15,xmm[0-9]+'; do
  echo "$d" | grep -qE "$want" && ok "std:math_ops:op:$want" || bad "std:math_ops:op:$want" missing
done
for cfg in base r0 t3; do
  case $cfg in base) flags="" ;; r0) flags="--regs 0" ;; t3) flags="--threads 3 --chunk 1" ;; esac
  if $R tests/std/math.rig -o "$T/std_math_$cfg" $flags 2>"$T/std_math.err"; then
    "$T/std_math_$cfg" > "$T/std_math_$cfg.out"; c=$?
    [ "$c" = 0 ] && ok "std:math:$cfg:exit" || bad "std:math:$cfg:exit" "$c"
  else bad "std:math:$cfg:compile" "$(cat "$T/std_math.err")"; fi
done
cmp -s "$T/std_math_base.out" "$T/std_math_r0.out" && cmp -s "$T/std_math_base.out" "$T/std_math_t3.out" && ok std:math:same_bits_all_cfgs || bad std:math:same_bits_all_cfgs differs
python3 tools/mathref.py < "$T/std_math_base.out" > "$T/std_math.json" && ok std:math:ulp_bounds || bad std:math:ulp_bounds "$(grep '"ok":false' "$T/std_math.json")"
cat "$T/std_math.json"
for cfg in base r0 t3; do
  case $cfg in base) flags="" ;; r0) flags="--regs 0" ;; t3) flags="--threads 3 --chunk 1" ;; esac
  if $R tests/std/math64.rig -o "$T/std_math64_$cfg" $flags 2>"$T/std_math64.err"; then
    "$T/std_math64_$cfg" > "$T/std_math64_$cfg.out"; c=$?
    [ "$c" = 0 ] && ok "std:math64:$cfg:exit" || bad "std:math64:$cfg:exit" "$c"
  else bad "std:math64:$cfg:compile" "$(cat "$T/std_math64.err")"; fi
done
cmp -s "$T/std_math64_base.out" "$T/std_math64_r0.out" && cmp -s "$T/std_math64_base.out" "$T/std_math64_t3.out" && ok std:math64:same_bits_all_cfgs || bad std:math64:same_bits_all_cfgs differs
python3 tools/mathref64.py < "$T/std_math64_base.out" > "$T/std_math64.json" && ok std:math64:ulp_bounds || bad std:math64:ulp_bounds "$(grep '"ok":false' "$T/std_math64.json")"
cat "$T/std_math64.json"
d=$(dis "$T/std_math_base")
for want in 'vfmadd(132|213|231)ss +xmm' 'vroundss +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+,0x8' 'vucomiss +xmm' 'vblendvps +xmm' 'vsqrtss +xmm' 'vdivss +xmm' 'vcvttss2si +r'; do
  echo "$d" | grep -qE "$want" && ok "std:math:op:$want" || bad "std:math:op:$want" missing
done
echo "$d" | grep -qE '\s((add|sub|mul|div|min|max|sqrt)(sd|ss|ps)|round(ss|sd|ps)|ucomiss|blendvps|cvtsi2ss|cvttss2si|movd|movq)\s' && bad std:math:no_legacy_sse "legacy SSE found" || ok std:math:no_legacy_sse

exit $fail
