#!/bin/sh
set -u
cd "$(dirname "$0")/.."
R=build/rigc
T=build/t
mkdir -p "$T"
fail=0
ok() { echo "{\"test\":\"$1\",\"ok\":true}"; }
bad() { echo "{\"test\":\"$1\",\"ok\":false,\"got\":\"$2\"}"; fail=1; }

run() {
  name=$1 want=$2 wantout=${3-}
  if ! $R "tests/rig/$name.rig" -o "$T/$name" 2>"$T/$name.err"; then bad "$name:compile" "$(cat "$T/$name.err")"; return; fi
  got=$("$T/$name"); code=$?
  [ "$code" = "$want" ] && ok "$name:exit" || bad "$name:exit" "$code"
  [ -z "$wantout" ] || { [ "$got" = "$wantout" ] && ok "$name:stdout" || bad "$name:stdout" "$got"; }
  rm -f "$T/$name.cache"
  $R "tests/rig/$name.rig" -o "$T/c1_$name" --cache "$T/$name.cache" 2>/dev/null && $R "tests/rig/$name.rig" -o "$T/c2_$name" --cache "$T/$name.cache" --threads 3 --chunk 1 2>/dev/null \
    && $R "tests/rig/$name.rig" -o "$T/c3_$name" --threads 2 --chunk 1 2>/dev/null \
    && cmp -s "$T/$name" "$T/c1_$name" && cmp -s "$T/c3_$name" "$T/c2_$name" && ok "$name:cache" || bad "$name:cache" "cached output differs"
  for regs in 0 1 2 3 6; do
    for th in 1 3; do
      if $R "tests/rig/$name.rig" -o "$T/s_$name" --regs $regs --threads $th --chunk 1 2>"$T/s_$name.err"; then
        got2=$("$T/s_$name"); c2=$?
        [ "$c2" = "$want" ] && [ "$got2" = "$got" ] && ok "$name:regs$regs:t$th" || bad "$name:regs$regs:t$th" "$c2"
      else bad "$name:regs$regs:t$th" "$(cat "$T/s_$name.err")"; fi
    done
  done
}

dis() { objdump -D -b binary -m i386:x86-64 -M intel --start-address=128 "$1"; }

ops() {
  name=$1; shift
  d=$(dis "$T/$name")
  for want in "$@"; do
    echo "$d" | grep -qE "$want" && ok "$name:op:$want" || bad "$name:op:$want" "missing"
  done
  echo "$d" | grep -qE '\s((add|sub|mul|div)(sd|ss|ps)|movsd|movss|movaps|movups|ucomisd|cvtsi2sd|cvttsd2si|cvtss2sd|cvtsd2ss|movq|movd|broadcastss)\s' \
    && bad "$name:no_legacy_sse" "legacy SSE found" || ok "$name:no_legacy_sse"
}

nops() {
  name=$1; shift
  d=$(dis "$T/$name")
  for no in "$@"; do
    echo "$d" | grep -qE "$no" && bad "$name:absent:$no" "present" || ok "$name:absent:$no"
  done
}

err() {
  name=$1 code_want=${2-$1}
  for th in 1 3; do
    out=$($R "tests/err/$name.rig" -o "$T/err_$name" --threads $th --chunk 1 2>&1); code=$?
    [ "$code" = 1 ] && echo "$out" | grep -q "\"err\":\"$code_want\"" && ok "err:$name:t$th" || bad "err:$name:t$th" "$out"
  done
}

run exit42 42
size=$(wc -c < "$T/exit42")
[ "$size" -lt 2048 ] && ok exit42:size || bad exit42:size "$size"
readelf -h "$T/exit42" | grep -q 'Advanced Micro Devices X86-64' && ok exit42:machine || bad exit42:machine readelf
readelf -l "$T/exit42" | grep -q 'LOAD' && ok exit42:load || bad exit42:load readelf
ops exit42 'mov +eax,0x2a' 'ret' 'call' 'mov +rdi,rax' 'mov +eax,0x3c' 'syscall'
nops exit42 'push +rbp' 'leave'

run fib 1
ops fib 'push +rbx' 'pop +rbx' 'push +rbp' 'pop +rbp' 'mov +rbx,rdi' 'cmp +rdi,0x2' 'mov +rax,rdi' '7d [0-9a-f]{2} +\sjge ' 'lea +rdi,\[rbx-0x1\]' 'lea +rdi,\[rbx-0x2\]' \
  'mov +rbp,rax' 'add +rax,rbp' 'e8 [0-9a-f ]{11} +\scall' 'sete +r10b' 'movzx +r10d,r10b' 'cmp +rax,0x8cccc9'
nops fib 'mov +rbp,rsp' 'sub +rsp'
r1=$(dis "$T/fib" | grep -nE '\sret' | head -1 | cut -d: -f1); p1=$(dis "$T/fib" | grep -nE 'push +rbx' | head -1 | cut -d: -f1)
[ "$r1" -lt "$p1" ] && ok fib:shrink_wrap || bad fib:shrink_wrap "$r1 $p1"
$R tests/rig/fib.rig -o "$T/fib_ns" --no-shrink && "$T/fib_ns"; [ $? = 1 ] && ok fib:no_shrink:exit || bad fib:no_shrink:exit "$?"
r1=$(dis "$T/fib_ns" | grep -nE '\sret' | head -1 | cut -d: -f1); p1=$(dis "$T/fib_ns" | grep -nE 'push +rbx' | head -1 | cut -d: -f1)
[ "$p1" -lt "$r1" ] && ok fib:no_shrink:order || bad fib:no_shrink:order "$r1 $p1"

run arith 87
ops arith 'mov +r[a-z0-9]+,0x2a' 'cqo' 'mov +r11d,0x3' 'idiv +r11' 'shl +r[a-z0-9]+,0x2' 'shr +r[a-z0-9]+,0x1' 'shr +r[a-z0-9]+,0x20' \
  'xor +r[a-z0-9]+,0xff' 'and +r[a-z0-9]+,0xf0' 'or +r[a-z0-9]+,0x5' 'movabs +r[a-z0-9]+,0x300000000' 'mov +r[a-z0-9]+,0xfffffffffffffffc' \
  'add +r[a-z0-9]+,rdx' 'sub +r[a-z0-9]+,r[a-z0-9]+'

run cmp 91
ops cmp 'setl' 'setle' 'setg' 'setge' 'sete' 'setne' 'movzx +r[a-z0-9]+,r?[a-z0-9]+' 'test +r11,r11' 'cmp +r11,0x2'

run f64 175
ops f64 'vmovsd +xmm[0-9]+,QWORD PTR \[rip\+0x' 'vaddsd +xmm[0-9]+,xmm[0-9]+,QWORD PTR \[rip\+0x' 'vsubsd' 'vmulsd' 'vdivsd' \
  'vucomisd +xmm[0-9]+,xmm[0-9]+' 'vcvttsd2si +r[a-z0-9]+,xmm[0-9]+' 'vxorps +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+' 'vcvtsi2sd +xmm[0-9]+,xmm[0-9]+,r11' \
  'seta' 'setae' 'setnp' 'setp' 'and +[a-z0-9]+,r11b' 'or +[a-z0-9]+,r11b'

run loop 21
ops loop '7e [0-9a-f]{2} +\sjle ' 'cmp +r[a-z0-9]+,r[a-z0-9]+' 'mov +r11,r[a-z0-9]+' 'mov +r[a-z0-9]+,r11' 'imul +r[a-z0-9]+,r[a-z0-9]+,0xa' \
  'xor +r[a-z0-9]+d,r[a-z0-9]+d' 'test +r[a-z0-9]+,r[a-z0-9]+' 'eb [0-9a-f]{2} +\sjmp '

run calls 100
ops calls 'mov +r8d,0x5' 'mov +r9d,0x6' 'mov +edi,0x1' 'mov +esi,0x2' 'mov +edx,0x3' 'mov +ecx,0x4' 'lea +rdx,\[rdx\+rdx\*2\]' \
  'lea +r8,\[r8\+r8\*4\]' 'imul +r9,r9,0x6' 'shl +rsi,0x1' 'shl +rcx,0x2' 'vmovsd +xmm[01],QWORD PTR \[rip\+0x' 'vcvtsi2sd +xmm[0-9]+,xmm[0-9]+,r[ds]i' \
  'vmulsd +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+' 'vaddsd +xmm0,xmm[0-9]+,xmm[0-9]+' 'push +rbx' 'mov +rbx,rax'

run syscall 33
ops syscall 'mov +eax,0x27' 'syscall' 'test +rax,rax'

run hello 0 hello
ops hello 'lea +rsi,\[rip\+0x' 'syscall' 'mov +edx,0x6' 'mov +edi,0x1' 'cmp +rax,0x6'

run mmap 48
ops mmap 'mov +r10d,0x22' 'mov +r8,0xffffffffffffffff' 'xor +r9d,r9d' 'xor +edi,edi' 'mov +esi,0x1000' 'mov +edx,0x3' 'mov +eax,0x9' 'mov +eax,0xb' \
  'mov +r[a-z0-9]+,QWORD PTR \[r[a-z0-9]+\]' 'mov +QWORD PTR \[r[a-z0-9]+\],r[a-z0-9]+' 'mov +QWORD PTR \[r[a-z0-9]+\],0x28' \
  'add +r[a-z0-9]+,QWORD PTR \[r[a-z0-9]+\]' 'lea +r[a-z0-9]+,\[r[a-z0-9]+\+0x8\]'

run soa_fma 136
ops soa_fma 'vmovaps +ymm[0-9]+,YMMWORD PTR \[rdi\+r10\*4\]' 'vmovaps +YMMWORD PTR \[rdi\+r10\*4\],ymm[0-9]+' \
  'vfmadd231ps +ymm[0-9]+,ymm[0-9]+,YMMWORD PTR \[rdi\+r10\*4\+0x40\]' 'vbroadcastss +ymm0,xmm0' 'vbroadcastss +ymm[0-9]+,DWORD PTR \[rip\+0x' \
  'vaddps +ymm[0-9]+,ymm[0-9]+,YMMWORD PTR \[rdi\+r10\*4\]' 'vmovups +YMMWORD PTR \[r10\],ymm0' 'lea +rbx,\[rsp\+0x3f\]' 'and +rbx,0xffffffffffffffc0' \
  'vmovss +DWORD PTR \[rdi\+r10\*4\],xmm0' 'vaddss +xmm0,xmm0,DWORD PTR \[r10\+r9\*4\]' 'vcvtsd2ss +xmm0,xmm0,xmm0' 'vcvtss2sd +xmm0,xmm0,xmm0' \
  'mov +DWORD PTR \[rdi\+r10\*4\+0x40\],0x40000000' 'sub +rsp,0x120' 'add +rsp,0x120' 'vcvtsi2sd +xmm0,xmm0,r10' '7c [0-9a-f]{2} +\sjl '

run scalar_vec 40
ops scalar_vec 'vfmadd231sd +xmm[0-9]+,xmm[0-9]+,QWORD PTR \[rip\+0x' 'vfmadd231ss +xmm[0-9]+,xmm[0-9]+,DWORD PTR \[rip\+0x' 'vsubss' 'vmulss' 'vdivss' \
  'vdivps +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' 'vmulps +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' 'vsubps +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' 'vmovss +xmm15,DWORD PTR \[rip\+0x' \
  'vaddss +xmm[0-9]+,xmm[0-9]+,DWORD PTR \[r10\+0x1c\]'

run regalloc 224
ops regalloc 'push +r1[2-5]' 'pop +r1[2-5]' 'push +rbp' 'vmovups +YMMWORD PTR \[rsp\],ymm12' 'vmovups +ymm12,YMMWORD PTR \[rsp\]' \
  'vmovups +YMMWORD PTR \[rsp\+0x20\],ymm13' 'vbroadcastss +ymm13,xmm0' 'sub +rsp,0xa0' 'add +rsp,0xa0' 'mov +r12d,0xb' 'mov +ebp,0xa'

run vecswap 12
ops vecswap 'vmovaps +ymm15,ymm[0-9]+' 'vmovaps +ymm[0-9]+,ymm15' 'vmovaps +xmm15,xmm[0-9]+' 'vmovaps +xmm[0-9]+,xmm15' 'add +r10,0xffffffffffffffff|sub +r10,0x1'

run aluregs 34
ops aluregs 'imul +r[a-z0-9]+,r[a-z0-9]+$' 'xor +r[a-z0-9]+,r[a-z0-9]+$' 'and +r[a-z0-9]+,r[a-z0-9]+$' 'or +r[a-z0-9]+,r[a-z0-9]+$' 'sub +r[a-z0-9]+,r[a-z0-9]+$'

run fcmpbr 20
ops fcmpbr 'vucomisd +xmm[0-9]+,QWORD PTR \[rip\+0x' 'vucomisd +xmm15,xmm0' 'ja ' 'jae ' 'jb '
nops fcmpbr '\s(set[a-z]+|test)\s'

run modes 100
ops modes 'shlx +r10,rdi,rsi' 'shrx +r10,r10,rsi' 'sarx +rdi,rdi,rsi' 'lea +r[a-z0-9]+,\[rdi\+rsi\*1\]' 'lea +r[a-z0-9]+,\[rdi\+rdi\*4\]' 'shl +r[a-z0-9]+,0x3' \
  'imul +r[a-z0-9]+,rdi,0x64' 'lea +r[a-z0-9]+,\[rdi\+0x3e8\]' 'movabs +r11,0x123456789a' 'mov +rdi,0xfffffffffffffc18' 'mov +eax,0x7' 'sub +rax,rdi'
$R tests/rig/modes.rig -o "$T/modes_r1" --regs 1 && "$T/modes_r1"; [ $? = 100 ] && ok modes:regs1:exit || bad modes:regs1:exit "$?"
d=$(dis "$T/modes_r1")
for want in 'neg +rax' 'mov +r11,QWORD PTR \[rsp' 'mov +QWORD PTR \[rsp(\+0x[0-9a-f]+)?\],r(11|ax|di|si)' 'shlx +r11,QWORD PTR \[rsp' 'push +r[a-z0-9]+' 'add +rax,QWORD PTR \[rsp'; do
  echo "$d" | grep -qE "$want" && ok "modes:regs1:op:$want" || bad "modes:regs1:op:$want" missing
done
$R tests/rig/loop.rig -o "$T/loop_r0" --regs 0 && "$T/loop_r0"; [ $? = 21 ] && ok loop:regs0:exit || bad loop:regs0:exit "$?"
d=$(dis "$T/loop_r0")
for want in 'push +QWORD PTR \[rsp' 'pop +QWORD PTR \[rsp' 'cmp +r11,QWORD PTR \[rsp|cmp +QWORD PTR \[rsp' 'mov +QWORD PTR \[rsp(\+0x[0-9a-f]+)?\],0x'; do
  echo "$d" | grep -qE "$want" && ok "loop:regs0:op:$want" || bad "loop:regs0:op:$want" missing
done

run memops 154
ops memops 'mov +QWORD PTR \[rdi\+r10\*8\],r9' 'mov +DWORD PTR \[rdi\+r10\*8\+0x204\],0x3ff80000' 'add +r9,QWORD PTR \[rdi\+r10\*8\]' \
  'vaddsd +xmm0,xmm0,QWORD PTR \[rdi\+r10\*8\+0x200\]' 'cmp +r10,QWORD PTR \[rsi\]' 'mov +QWORD PTR \[rdi\+0x1f8\],0x7' '7c [0-9a-f]{2} +\sjl ' \
  'idiv +r11' 'mov +QWORD PTR \[rbp\+0x0\],0x40'
nops memops 'mov +rax,r10' 'shl +r[a-z0-9]+,0x3'

run fmaforms 34
ops fmaforms 'vfmadd213ps +ymm0,ymm1,ymm2' 'vfmadd213sd +xmm0,xmm1,QWORD PTR \[rip\+0x' 'vmovups +YMMWORD PTR \[rsp\+0x20\],ymm12' \
  'vmovups +ymm12,YMMWORD PTR \[rsp\+0x20\]' 'vaddps +ymm0,ymm15,ymm0' 'vmovups +ymm15,YMMWORD PTR \[rsp\]' 'vsubsd +xmm0,xmm0,xmm1'

$R tests/rig/fmaforms.rig -o "$T/fma_r0" --regs 0 && "$T/fma_r0"; [ $? = 34 ] && ok fmaforms:regs0:exit || bad fmaforms:regs0:exit "$?"
d=$(dis "$T/fma_r0")
for want in 'lea +rsp,\[rsp-0x20\]' 'lea +rsp,\[rsp\+0x20\]' 'vmovups +ymm15,YMMWORD PTR \[rsp' 'vfmadd231ps +ymm15,ymm[0-9]+,YMMWORD PTR \[rsp' 'vmovups +YMMWORD PTR \[rsp(\+0x[0-9a-f]+)?\],ymm15'; do
  echo "$d" | grep -qE "$want" && ok "fmaforms:regs0:op:$want" || bad "fmaforms:regs0:op:$want" missing
done

run edge 18

run rmw 208
ops rmw 'add +QWORD PTR \[rdi\+r10\*8\],r10' 'xor +QWORD PTR \[rdi\+r10\*8\],0x5' 'or +QWORD PTR \[rdi\+r10\*8\],rsi'

run vecmem 3
ops vecmem 'vmovaps +YMMWORD PTR \[r10\],ymm0' 'vmovups +YMMWORD PTR \[r10\+0x24\],ymm0' 'vmovaps +ymm0,YMMWORD PTR \[r10\]' \
  'vmovups +ymm1,YMMWORD PTR \[r10\+0x24\]' 'c5 fc 58 d1 +\svaddps +ymm2,ymm0,ymm1' 'vmulps +ymm2,ymm2,ymm0' 'vsubps +ymm2,ymm2,ymm1' 'vmovss +xmm0,DWORD PTR \[r10\]'

run inline 111
ops inline 'imul +r[a-z0-9]+,r[a-z0-9]+' 'vmulsd +xmm0,xmm0,QWORD PTR \[rip\+0x' 'idiv +r11'
n=$(dis "$T/inline" | grep -cE '\scall ')
[ "$n" = 4 ] && ok inline:calls_left || bad inline:calls_left "$n"
sed -E 's/ @inline(\([0-9]\))?//' tests/rig/inline.rig > "$T/inline_plain.rig"
$R "$T/inline_plain.rig" -o "$T/inline_plain" && "$T/inline_plain"; [ $? = 111 ] && ok inline:plain_same || bad inline:plain_same "$?"

run hints 59
ops hints 'prefetcht0 +BYTE PTR \[rdi\+r10\*8\+0x100\]' '0f 1f [0-9a-f ]+\snop' 'vfmadd231sd +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+' 'vaddsd +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+' \
  'lea +r[a-z0-9]+,\[r[a-z0-9]+\+0x3\]' 'lea +r[a-z0-9]+,\[r[a-z0-9]+\+0x4\]'
a1=$(dis "$T/hints" | grep -nE 'prefetcht0' | head -1 | cut -d: -f2 | tr -d ' \t')
[ $(( 0x$a1 % 32 )) = 0 ] && ok hints:align32 || bad hints:align32 "$a1"
[ "$(dis "$T/hints" | grep -cE 'prefetcht0')" = 5 ] && ok hints:unroll4 || bad hints:unroll4 "prefetch count"
o=$(dis "$T/hints" | grep -nE 'lea +rax,\[rdi\+0x1\]|sub +rax,rdi' | cut -d: -f1 | tr '\n' ' ')
set -- $o
[ $# = 2 ] && [ "$(dis "$T/hints" | sed -n "${1}p" | grep -c lea)" = 1 ] && ok hints:cold_last || bad hints:cold_last "$o"
sed -E 's/ @reduce//g; s/ @unroll\([0-9]+\)//; s/ align\([0-9]+\)//; s/ @prefetch\([a-z0-9]+, [0-9]+\)//; s/br\.prob\([0-9.]+\)/br/' tests/rig/hints.rig > "$T/hints_plain.rig"
$R "$T/hints_plain.rig" -o "$T/hints_plain" && "$T/hints_plain"; [ $? = 59 ] && ok hints:plain_same || bad hints:plain_same "$?"

for e in use_not_dominated undef_value type_mismatch missing_terminator call_sig block_args no_main undef_soa undef_field bad_op_type; do err "$e"; done
err inline_sig call_sig
err strict_comma syntax
err indented_fn syntax
err bad_literal
err unknown_type
err redefined_value
err undef_fn
err unreachable
err redefined_fn
err bad_unroll

map=$($R tests/rig/fib.rig --map)
echo "$map" | grep -q '"name":"fib","params":\["i64"\],"ret":"i64"' && ok map:fib || bad map:fib "$map"

map=$($R tests/rig/soa_fma.rig --map)
echo "$map" | grep -q '"soa":\[{"name":"Bodies","cap":16,"size":128,"fields":\[{"name":"px","type":"f32","off":0,"bytes":64},{"name":"vx","type":"f32","off":64,"bytes":64}\]}\]' && ok map:soa || bad map:soa "$map"

python3 tools/litcheck.py $R 4000 7 "$T/lits.txt" || fail=1

for seed in 2 3; do
  python3 tools/gen.py 10000 $seed > "$T/gen$seed.rig"
  for cfg in "99 1 32768" "99 4 2048" "0 2 4096" "2 3 1" "4 1 32768"; do
    set -- $cfg
    if $R "$T/gen$seed.rig" -o "$T/gen$seed" --regs $1 --threads $2 --chunk $3 2>"$T/gen$seed.err"; then
      "$T/gen$seed"; c=$?
      [ "$c" = 0 ] && ok "gen10k:seed$seed:regs$1:t$2" || bad "gen10k:seed$seed:regs$1:t$2" "exit $c"
    else bad "gen10k:seed$seed:regs$1:t$2" "$(cat "$T/gen$seed.err")"; fi
  done
done
python3 tools/gen.py 10000 5 hints > "$T/genh.rig"
for cfg in "99 1 32768" "99 4 512" "0 2 4096" "3 3 1"; do
  set -- $cfg
  if $R "$T/genh.rig" -o "$T/genh" --regs $1 --threads $2 --chunk $3 2>"$T/genh.err"; then
    "$T/genh"; c=$?
    [ "$c" = 0 ] && ok "gen10k:hints:regs$1:t$2" || bad "gen10k:hints:regs$1:t$2" "exit $c"
  else bad "gen10k:hints:regs$1:t$2" "$(cat "$T/genh.err")"; fi
done
for seed in 1 2 3 4; do
  python3 tools/cfgfuzz.py $seed 25 $([ $((seed % 2)) = 0 ] && echo hints) > "$T/cfg$seed.rig"
  for cfg in "99 1" "0 2" "2 1" "4 3"; do
    set -- $cfg
    if $R "$T/cfg$seed.rig" -o "$T/cfg$seed" --regs $1 --threads $2 --chunk 2048 2>"$T/cfg$seed.err"; then
      "$T/cfg$seed"; c=$?
      [ "$c" = 0 ] && ok "cfgfuzz:seed$seed:regs$1:t$2" || bad "cfgfuzz:seed$seed:regs$1:t$2" "exit $c"
    else bad "cfgfuzz:seed$seed:regs$1:t$2" "$(cat "$T/cfg$seed.err")"; fi
  done
done
$R "$T/gen2.rig" -o "$T/gen2a" --threads 1 && $R "$T/gen2.rig" -o "$T/gen2b" --threads 4 && cmp -s "$T/gen2a" "$T/gen2b" && ok deterministic:threads || bad deterministic:threads "output differs by thread count"

rm -f "$T/g.cache"
$R "$T/gen2.rig" -o "$T/gc0" && $R "$T/gen2.rig" -o "$T/gc1" --cache "$T/g.cache" && $R "$T/gen2.rig" -o "$T/gc2" --cache "$T/g.cache" --time 2>"$T/gc2.time" \
  && cmp -s "$T/gc0" "$T/gc1" && cmp -s "$T/gc0" "$T/gc2" && grep -q '"parse":0,' "$T/gc2.time" && ok cache:warm_identical || bad cache:warm_identical "differs"
sz1=$(wc -c < "$T/g.cache")
sed '0,/: i64 = add.i64 /s//: i64 = sub.i64 /' "$T/gen2.rig" > "$T/gen2m.rig"
cmp -s "$T/gen2.rig" "$T/gen2m.rig" && bad cache:edit "edit did not apply" || ok cache:edit
$R "$T/gen2m.rig" -o "$T/gm0"; $R "$T/gen2m.rig" -o "$T/gm1" --cache "$T/g.cache" --time 2>"$T/gm1.time"
cmp -s "$T/gm0" "$T/gm1" && ok cache:edit_identical || bad cache:edit_identical "differs"
sz2=$(wc -c < "$T/g.cache")
[ "$sz2" -gt "$sz1" ] && [ $((sz2 - sz1)) -lt 20000 ] && ok cache:append_small || bad cache:append_small "$sz1 $sz2"
$R "$T/gen2.rig" -o "$T/gc3" --cache "$T/g.cache" --regs 3 && $R "$T/gen2.rig" -o "$T/gc4" --regs 3 && cmp -s "$T/gc3" "$T/gc4" && ok cache:env_regs || bad cache:env_regs "differs"
head -c 5000 "$T/g.cache" > "$T/trunc.cache"
$R "$T/gen2.rig" -o "$T/gc5" --cache "$T/trunc.cache" && cmp -s "$T/gc0" "$T/gc5" && ok cache:truncated_file || bad cache:truncated_file "differs"
echo garbage > "$T/bad.cache"
$R "$T/gen2.rig" -o "$T/gc6" --cache "$T/bad.cache" && cmp -s "$T/gc0" "$T/gc6" && $R "$T/gen2.rig" -o "$T/gc7" --cache "$T/bad.cache" && cmp -s "$T/gc0" "$T/gc7" && ok cache:garbage_file || bad cache:garbage_file "differs"

start=$(date +%s%N); "$T/fib"; end=$(date +%s%N)
echo "{\"bench\":\"fib35\",\"ms\":$(( (end - start) / 1000000 ))}"

exit $fail
