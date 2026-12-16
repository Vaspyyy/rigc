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
  if ! $R "tests/rig/$name.rig" -o "$T/$name" ${RF-} 2>"$T/$name.err"; then bad "$name:compile" "$(cat "$T/$name.err")"; return; fi
  got=$("$T/$name"); code=$?
  [ "$code" = "$want" ] && ok "$name:exit" || bad "$name:exit" "$code"
  [ -z "$wantout" ] || { [ "$got" = "$wantout" ] && ok "$name:stdout" || bad "$name:stdout" "$got"; }
  rm -f "$T/$name.cache"
  $R "tests/rig/$name.rig" -o "$T/c1_$name" ${RF-} --cache "$T/$name.cache" 2>/dev/null && $R "tests/rig/$name.rig" -o "$T/c2_$name" ${RF-} --cache "$T/$name.cache" --threads 3 --chunk 1 2>/dev/null \
    && $R "tests/rig/$name.rig" -o "$T/c3_$name" ${RF-} --threads 2 --chunk 1 2>/dev/null \
    && cmp -s "$T/$name" "$T/c1_$name" && cmp -s "$T/c3_$name" "$T/c2_$name" && ok "$name:cache" || bad "$name:cache" "cached output differs"
  for regs in 0 1 2 3 6; do
    for th in 1 3; do
      if $R "tests/rig/$name.rig" -o "$T/s_$name" ${RF-} --regs $regs --threads $th --chunk 1 2>"$T/s_$name.err"; then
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
  echo "$d" | grep -qE '\s((add|sub|mul|div|min|max|sqrt)(sd|ss|ps)|(and|andn|or|xor)ps|cmp[a-z_]*ps|round(ps|sd|ss)|cvttps2dq|cvtdq2ps|blendvps|movsd|movss|movaps|movups|ucomisd|cvtsi2sd|cvttsd2si|cvtss2sd|cvtsd2ss|movq|movd|broadcastss)\s' \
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

err_diag() {
  name=$1 code_want=$2 gt_want=$3 hint_want=$4
  o1=$($R "tests/err/$name.rig" -o "$T/err_$name" --threads 1 --chunk 1 2>&1); c1=$?
  o3=$($R "tests/err/$name.rig" -o "$T/err_$name" --threads 3 --chunk 1 2>&1); c3=$?
  if [ "$c1" = 1 ] && [ "$c3" = 1 ] && [ "$o1" = "$o3" ] \
    && echo "$o1" | grep -qF "\"err\":\"$code_want\"" \
    && { [ -z "$gt_want" ] || echo "$o1" | grep -qF "\"got_type\":\"$gt_want\""; } \
    && echo "$o1" | grep -qF "$hint_want" \
    && echo "$o1" | python3 -c 'import json,sys; d=json.loads(sys.stdin.read()); assert "hint" in d' 2>/dev/null; then
    ok "err_diag:$name"
  else bad "err_diag:$name" "$o1 | $o3"; fi
}

run exit42 42
size=$(wc -c < "$T/exit42")
[ "$size" -lt 2048 ] && ok exit42:size || bad exit42:size "$size"
readelf -h "$T/exit42" | grep -q 'Advanced Micro Devices X86-64' && ok exit42:machine || bad exit42:machine readelf
readelf -l "$T/exit42" | grep -q 'LOAD' && ok exit42:load || bad exit42:load readelf
ops exit42 'mov +eax,0x2a' 'ret' 'call' 'mov +rdi,rax' 'mov +eax,0xe7' 'syscall'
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

run mix 36
sed -E 's/ @reduce//g; s/ @unroll\([0-9]+\)//; s/ @inline(\([0-9]\))?//' tests/rig/mix.rig > "$T/mix_plain.rig"
$R "$T/mix_plain.rig" -o "$T/mix_plain" && "$T/mix_plain"; [ $? = 36 ] && ok mix:plain_same || bad mix:plain_same "$?"
[ "$(dis "$T/mix" | grep -cE 'imul +r[a-z0-9]+,r[a-z0-9]+$')" -ge 4 ] && ok mix:unroll_inline || bad mix:unroll_inline "inline helper not spliced into unrolled loop"

run atomics 140
ops atomics 'lock xadd QWORD PTR \[r10\],rbx' 'lock cmpxchg QWORD PTR \[r10\],r11' 'xchg +QWORD PTR \[r10\],r11' 'mfence' 'call +rax' 'lea +rax,\[rip' \
  'mov +eax,0xf' 'mov +rbp,rax'

run threads 0
ops threads 'mov +edi,0x350f00' 'mov +eax,0x38' 'xor +ebp,ebp' 'call +rax' 'sub +rsi,0x10' 'mov +QWORD PTR \[rsi\],r11' 'mov +QWORD PTR \[rsi\+0x8\],rax' 'mov +rdx,r10'
fails=0
for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do timeout 10 "$T/threads"; [ $? = 0 ] || fails=$((fails+1)); done
[ "$fails" = 0 ] && ok threads:stress20 || bad threads:stress20 "$fails failures"

run narrow 0
ops narrow 'movzx +edi,BYTE PTR \[r10\+0x8\]' 'mov +r8d,DWORD PTR \[r10\]' 'mov +BYTE PTR \[r10\+0x8\],0xff' 'mov +DWORD PTR \[r10\],0x34567890'
$R tests/rig/narrow.rig -o "$T/narrow_r0" --regs 0 && "$T/narrow_r0"; [ $? = 0 ] && ok narrow:regs0:exit || bad narrow:regs0:exit "$?"
d=$(dis "$T/narrow_r0")
for want in 'movzx +eax,BYTE PTR \[r11' 'mov +eax,DWORD PTR \[r11\]' 'push +rax' 'pop +rax'; do
  echo "$d" | grep -qE "$want" && ok "narrow:regs0:op:$want" || bad "narrow:regs0:op:$want" missing
done

run uring 0 "hello from io_uring"
[ "$(cat "$T/uring.txt")" = "rigc ring!" ] && ok uring:file || bad uring:file "$(cat "$T/uring.txt")"
fails=0
for i in 1 2 3 4 5 6 7 8 9 10; do "$T/uring" >/dev/null; [ $? = 0 ] || fails=$((fails+1)); done
[ "$fails" = 0 ] && ok uring:stress10 || bad uring:stress10 "$fails failures"

run contracts 156
ops contracts 'mov +edi,0x86' 'mov +eax,0xe7' 'lea +rsi,\[rip\+0x' 'mov +edi,0x2'
for t in contract_req_fail:require:safe_div contract_ens_fail:ensure:bad_abs; do
  n=${t%%:*}; rest=${t#*:}; kind=${rest%%:*}; fn=${rest#*:}
  for regs in 99 0 2; do
    $R "tests/rig/$n.rig" -o "$T/$n" --regs $regs 2>/dev/null
    e=$("$T/$n" 2>&1 >/dev/null); c=$?
    [ "$c" = 134 ] && [ "$e" = "{\"contract\":\"$kind\",\"fn\":\"$fn\",\"check\":0}" ] && ok "contract:$n:regs$regs" || bad "contract:$n:regs$regs" "exit $c $e"
  done
done
run check_body 23
run kcpu_subgroup 0
run kcpu_sg_unroll 0
run kcpu_spec 254
for t in check_body_fail:check:f:1 kcpu_contract_fail:require:kreq:0 kcpu_spec_noreset:require:kcpu_spec:0; do
  n=${t%%:*}; rest=${t#*:}; kind=${rest%%:*}; rest=${rest#*:}; fn=${rest%%:*}; k=${rest#*:}
  for regs in 99 0 2; do
    $R "tests/rig/$n.rig" -o "$T/$n" --regs $regs 2>/dev/null
    e=$("$T/$n" 2>&1 >/dev/null); c=$?
    [ "$c" = 134 ] && [ "$e" = "{\"contract\":\"$kind\",\"fn\":\"$fn\",\"check\":$k}" ] && ok "contract:$n:regs$regs" || bad "contract:$n:regs$regs" "exit $c $e"
  done
done
$R tests/rig/kcpu_gpool.rig -o "$T/kgp" 2>/dev/null
for t in 0:require:gpool_free 1:check:gpool_free 2:check:gpool_commit_fix; do
  m=${t%%:*}; rest=${t#*:}; kind=${rest%%:*}; fn=${rest#*:}
  e=$("$T/kgp" $m 2>&1 >/dev/null); c=$?
  [ "$c" = 134 ] && [ "$e" = "{\"contract\":\"$kind\",\"fn\":\"$fn\",\"check\":0}" ] && ok "gpool:bad_free:mode$m" || bad "gpool:bad_free:mode$m" "exit $c $e"
done
$R tests/rig/kcpu_gpool.rig -o "$T/kgpn" --no-contracts && "$T/kgpn"; c=$?
[ "$c" = 0 ] && ok gpool:bad_free:contained || bad gpool:bad_free:contained "exit $c"
$R tests/rig/check_body_fail.rig -o "$T/nocheck" --no-contracts && "$T/nocheck"; c=$?
[ "$c" = 254 ] && ok contract:no_contracts_check || bad contract:no_contracts_check "exit $c"
$R tests/rig/contract_ens_fail.rig -o "$T/nocontracts" --no-contracts && "$T/nocontracts"; c=$?
[ "$c" = 251 ] && ok contract:no_contracts || bad contract:no_contracts "exit $c"

RF=--stack-guard; run stack_guard 0; RF=
ops stack_guard '49 83 e3 c0 +\sand +r11,0xffffffffffffffc0' '41 c7 83 00 01 00 00 +\smov +DWORD PTR \[r11\+0x100\],0xa5a5a5a5' \
  '41 c7 83 04 01 00 00 +\smov +DWORD PTR \[r11\+0x104\],0xa5a5a5a5' \
  '41 81 bb 00 01 00 00 +\scmp +DWORD PTR \[r11\+0x100\],0xa5a5a5a5' \
  '41 81 bb 04 01 00 00 +\scmp +DWORD PTR \[r11\+0x104\],0xa5a5a5a5'
for f in "--threads 1" "--regs 0 --threads 3 --chunk 1"; do
  $R tests/rig/stack_guard.rig -o "$T/sg_v" --stack-guard $f 2>/dev/null || bad "stack_guard:smash:compile:$f" "compile"
  for m in 1:main:256:%st 2:main:256:%st 3:smash:100:%buf 4:main:64:%ib:x; do
    a=${m%%:*}; r=${m#*:}; fn=${r%%:*}; r=${r#*:}; sz=${r%%:*}; al=${r#*:}
    e=$("$T/sg_v" $a 2>&1 >/dev/null); c=$?
    [ "$c" = 134 ] && python3 -c 'import json,sys; d=json.loads(sys.argv[1]); assert d["err"]=="stack_smash" and d["fn"]==sys.argv[2] and d["alloca"]==sys.argv[3] and d["buf_size"]==int(sys.argv[4]) and d["smash_offset"]==int(sys.argv[4]) and int(d["base_ptr"],16)>0 and int(d["wrote_u32"],16)!=0xa5a5a5a5' "$e" "$fn" "$al" "$sz" 2>/dev/null \
      && ok "stack_guard:smash$a:$f" || bad "stack_guard:smash$a:$f" "$c $e"
  done
done
python3 -c '
N = 400
L = ["fn main(%argc: i64, %argv: ptr, %envp: ptr) -> i64 {", "entry:"]
L += ["  %%a%d: ptr = alloca 8:i64" % i for i in range(N)] + ["  store.i64 %%a%d, %d:i64" % (i, i) for i in range(N)] + ["  br c0(0:i64)"]
for i in range(N):
  nx = "c%d(%%s%d)" % (i + 1, i) if i + 1 < N else "fin(%%s%d)" % i
  L += ["c%d(%%k%d: i64):" % (i, i), "  %%v%d: i64 = load.i64 %%a%d" % (i, i), "  %%s%d: i64 = add.i64 %%k%d, %%v%d" % (i, i, i),
        "  %%e%d: bool = eq.i64 %%argc, %d:i64" % (i, i + 2), "  br %%e%d, r%d(%%s%d), %s" % (i, i, i, nx), "r%d(%%q%d: i64):" % (i, i), "  ret %%q%d" % i]
L += ["fin(%t: i64):", "  %%ok: bool = eq.i64 %%t, %d:i64" % (N * (N - 1) // 2), "  %rc: i64 = select.i64 %ok, 0:i64, 1:i64", "  ret %rc", "}"]
print("\n".join(L))' > "$T/sg_many.rig"
if $R "$T/sg_many.rig" -o "$T/sg_many" --stack-guard --threads 1 2>"$T/sg_many.err"; then
  "$T/sg_many"; c0=$?; "$T/sg_many" a b; c=$?
  [ "$c0" = 0 ] && [ "$c" = 1 ] && ok stack_guard:many_allocas_rets || bad stack_guard:many_allocas_rets "exit $c0 $c"
else bad stack_guard:many_allocas_rets "$(head -c 200 "$T/sg_many.err")"; fi
$R tests/rig/stack_guard.rig -o "$T/sg_off" && nops sg_off 'a5 a5 a5 a5'
rm -f "$T/sg.cache"
$R tests/rig/stack_guard.rig -o "$T/sg_c0" --cache "$T/sg.cache" && $R tests/rig/stack_guard.rig -o "$T/sg_c1" --cache "$T/sg.cache" --stack-guard \
  && cmp -s "$T/sg_c0" "$T/sg_off" && cmp -s "$T/sg_c1" "$T/stack_guard" && ok "stack_guard:cache_key" || bad "stack_guard:cache_key" "cache mixed guarded and unguarded code"
map=$($R tests/rig/contracts.rig --map)
echo "$map" | grep -q '"name":"safe_div"[^}]*"effects":\["pure","no_syscall","no_alloc","leaf"\],"does":\[\],"require":1,"ensure":1' && ok map:effects || bad map:effects "$map"
echo "$map" | grep -q '"name":"main"[^}]*"does":\["call"\]' && ok map:does || bad map:does "$map"
err effect_violation
err effect_violation_pure effect_violation
err unknown_effect
err noinline_both syntax
err noinline_kernel not_in_kernel
err workgroup_total bad_literal
err noinline_order undef_value
err data_undef undef_data
err data_redef redefined_data
err data_soa redefined_data
err data_u8 bad_literal
err data_comma syntax
err data_trailing syntax
err data_unclosed syntax
err data_type type_mismatch
err data_elem_type type_mismatch
err data_kernel not_in_kernel
err mxcsr_kernel not_in_kernel
err mxcsr_get_kernel not_in_kernel
err mxcsr_type type_mismatch
err mxcsr_pure effect_violation
err mxcsr_bits bad_literal

if [ -d /usr/include/vk_video ]; then
  python3 tools/vkstd_gen.py > "$T/vkstd_gen.c" && cc -std=c11 -O0 -Wall -Wextra -Werror -o "$T/vkstd_gen" "$T/vkstd_gen.c" && "$T/vkstd_gen" > "$T/vkvideo.rig" && cmp -s "$T/vkvideo.rig" std/vkvideo.rig \
    && ok vkstd:regen || bad vkstd:regen "std/vkvideo.rig differs from the headers in /usr/include/vk_video"
else echo '{"test":"vkstd:regen","skipped":"no /usr/include/vk_video"}'; fi
GPU_E2E="e2e_texture_heap e2e_calls e2e_vram stencil e2e_fpops e2e_math e2e_cfg e2e_i32 e2e_trans e2e_vec4 e2e_vec4ops e2e_i32x4 e2e_uns e2e_atomics e2e_atomicf e2e_shared e2e_tex e2e_kcpu e2e_async e2e_export e2e_cfg2 e2e_noinline e2e_nestloop e2e_subgroup e2e_bricks e2e_half e2e_spec e2e_gpool e2e_wave2 e2e_wave3 e2e_divpow2"
GPU_VAL="dup_types tex_ops e2e_pcache e2e_signal e2e_listcost e2e_contract video e2e_chain e2e_nonuniform spv_size"
export RIGVK_PIPELINE_CACHE="$T/pcache_suite"
export RIGVK_VRAM_WAIT_MS="${RIGVK_VRAM_WAIT_MS:-20000}"
gpu_q=${RIGVK_GPU_SLOTS-machine}; unset RIGVK_GPU_SLOTS
for k in kernels e2e $GPU_E2E $GPU_VAL; do
  if $R "tests/gpu/$k.rig" -o "$T/gpu_$k" --spirv "$T/$k.spv" 2>"$T/$k.err" && [ "$(head -c 4 "$T/$k.spv" | od -An -tx1 | tr -d ' ')" = "03022307" ]; then ok "spirv:$k:magic"
  else bad "spirv:$k:magic" "$(head -3 "$T/$k.err")"; fi
  $R "tests/gpu/$k.rig" -o "$T/gpu2_$k" --spirv "$T/${k}2.spv" --threads 3 --chunk 1 2>/dev/null && cmp -s "$T/$k.spv" "$T/${k}2.spv" && ok "spirv:$k:deterministic" || bad "spirv:$k:deterministic" differs
done
if command -v spirv-dis >/dev/null; then
  u=$(spirv-dis "$T/e2e_bricks.spv" 2>/dev/null | grep -c OpUnreachable)
  [ "$u" = 0 ] && ok spirv:e2e_bricks:real_merges || bad spirv:e2e_bricks:real_merges "$u OpUnreachable"
  sgd=$(spirv-dis "$T/e2e_subgroup.spv" 2>/dev/null); sgm=""
  for op in Elect All Any Ballot BroadcastFirst Shuffle "IAdd .* Reduce" "FAdd .* Reduce" "IAdd .* ExclusiveScan" "FAdd .* ExclusiveScan" "SMin .* Reduce" "SMax .* Reduce" "FMin .* Reduce" "FMax .* Reduce"; do
    echo "$sgd" | grep -qE "OpGroupNonUniform$op" || sgm="$sgm [$op]"
  done
  for b in SubgroupSize SubgroupLocalInvocationId SubgroupId; do echo "$sgd" | grep -q "BuiltIn $b" || sgm="$sgm [$b]"; done
  [ -z "$sgm" ] && ok spirv:e2e_subgroup:ops || bad spirv:e2e_subgroup:ops "missing$sgm"
  sd=$(spirv-dis "$T/e2e_spec.spv" 2>/dev/null); sm=""
  for w in 'OpSpecConstant %uint 3$' 'OpSpecConstant %float 1.5$' 'OpSpecConstantTrue %bool' 'SpecId 0$' 'SpecId 1$' 'SpecId 2$' 'OpString "rigc_spec sk 7"'; do
    echo "$sd" | grep -qE "$w" || sm="$sm [$w]"
  done
  [ -z "$sm" ] && [ "$(echo "$sd" | grep -c 'rigc_spec')" = 1 ] && [ "$(echo "$sd" | grep -c 'OpSpecConstant')" = 3 ] && ok spirv:e2e_spec:spec_constants || bad spirv:e2e_spec:spec_constants "missing$sm"
  $R tests/rig/spec_dead.rig --spirv "$T/spec_dead.spv" 2>/dev/null; dd=$(spirv-dis "$T/spec_dead.spv" 2>/dev/null)
  [ "$(echo "$dd" | grep -c 'OpString "rigc_spec c 4"')" = 1 ] && [ "$(echo "$dd" | grep -c 'SpecId')" = 1 ] && ok spirv:spec_dead:mask_reachable_only || bad spirv:spec_dead:mask_reachable_only "$(echo "$dd" | grep -E 'rigc_spec|SpecId')"
  hd=$(spirv-dis "$T/e2e_half.spv" 2>/dev/null); hm=""
  for w in 'OpCapability StorageBuffer16BitAccess' '%half = OpTypeFloat 16' '%ushort = OpTypeInt 16 0' 'OpLoad %half .* Aligned 2' 'OpLoad %v4half .* Aligned 2' 'OpFConvert %float' 'OpFConvert %v4float' 'OpUConvert %ushort'; do
    echo "$hd" | grep -qE "$w" || hm="$hm [$w]"
  done
  [ -z "$hm" ] && [ "$(echo "$hd" | grep -c 'FPRoundingMode RTE')" = 2 ] && [ "$(echo "$hd" | grep -c 'OpStore .* Aligned 2')" = 3 ] && ! spirv-dis "$T/e2e_uns.spv" 2>/dev/null | grep -q StorageBuffer16BitAccess \
    && ok spirv:e2e_half:storage16 || bad spirv:e2e_half:storage16 "missing$hm"
  w2d=$(spirv-dis "$T/e2e_wave2.spv" 2>/dev/null); w2m=""
  for w in 'ExtInst %uint %1 SAbs' 'ExtInst %uint %1 SMin' 'ExtInst %uint %1 SMax' 'ExtInst %uint %1 UMin' 'ExtInst %uint %1 UMax' \
           'ExtInst %ulong %1 SAbs' 'ExtInst %ulong %1 SMin' 'ExtInst %ulong %1 SMax' 'ExtInst %ulong %1 UMin' 'ExtInst %ulong %1 UMax' \
           'ExtInst %float %1 FMax' 'ExtInst %float %1 FMin' 'ExtInst %double %1 FMax' 'ExtInst %double %1 FMin' 'OpShiftLeftLogical %ulong'; do
    echo "$w2d" | grep -q "$w" || w2m="$w2m [$w]"
  done
  [ -z "$w2m" ] && ok spirv:e2e_wave2:ops || bad spirv:e2e_wave2:ops "missing$w2m"
  w3c=$(spirv-dis "$T/e2e_wave3.spv" 2>/dev/null | sed -n 's/^ *%[0-9a-z_]* = \(Op[A-Za-z]*\) \(%[a-z0-9]*\).*/\1 \2/p' | grep -E '^Op(ShiftRightLogical %v4uint|BitwiseAnd %v4uint|FAdd %float|IAdd %uint)$' | sort | uniq -c | tr -s ' ' | tr '\n' ';')
  [ "$w3c" = " 2 OpBitwiseAnd %v4uint; 3 OpFAdd %float; 3 OpIAdd %uint; 2 OpShiftRightLogical %v4uint;" ] && ok spirv:e2e_wave3:ops || bad spirv:e2e_wave3:ops "$w3c"
fi
python3 - "$T/gpu_e2e" "$T/e2e.spv" <<'PY' && ok spirv:e2e:embedded || bad spirv:e2e:embedded "blob not in binary"
import sys
b = open(sys.argv[1], "rb").read(); s = open(sys.argv[2], "rb").read()
i = b.find(s)
sys.exit(0 if i >= 8 and int.from_bytes(b[i - 8:i], "little") == len(s) else 1)
PY
if command -v spirv-dis >/dev/null; then
  ni=$(spirv-dis "$T/e2e_noinline.spv" | grep -c 'OpFunction .*DontInline')
  other=0; for k in kernels e2e $GPU_E2E $GPU_VAL; do [ "$k" = e2e_noinline ] || other=$((other + $(spirv-dis "$T/$k.spv" | grep -c 'DontInline'))); done
  [ "$ni" = 1 ] && [ "$other" = 0 ] && ok spirv:noinline:dontinline_exactly_marked || bad spirv:noinline:dontinline_exactly_marked "marked $ni others $other"
  nu=$(spirv-dis "$T/e2e_nonuniform.spv" | python3 tools/spvnu.py)
  [ "$nu" = "nu_pick:3 nu_walk:0 u_pc:0 u_phi:1 fn0:0 fn1:0 fn2:1 caps=ShaderNonUniform,SampledImageArrayNonUniformIndexing,StorageImageArrayNonUniformIndexing" ] \
    && ok spirv:nonuniform:sites || bad spirv:nonuniform:sites "$nu"
  nu=$(spirv-dis "$T/tex_ops.spv" | python3 tools/spvnu.py)
  [ "$nu" = "tk:0 plain:0 fn0:1 caps=ShaderNonUniform,SampledImageArrayNonUniformIndexing" ] && ok spirv:nonuniform:helper_param || bad spirv:nonuniform:helper_param "$nu"
  nu=$(printf '%%5 = OpFunction %%v None %%t\n%%9 = OpAccessChain %%p %%x %%y\n%%10 = OpLoad %%i %%9\nOpFunctionEnd\nOpDecorate %%9 NonUniform\nOpDecorate %%10 NonUniform\n' | python3 tools/spvnu.py)
  [ "$nu" = "fn0:0 caps= stray=2" ] && ok spirv:nonuniform:checker_sees_stray || bad spirv:nonuniform:checker_sees_stray "$nu"
  nu=$(printf '%%5 = OpFunction %%v None %%t\n%%9 = OpAccessChain %%p %%x %%y\n%%10 = OpLoad %%i %%9\n%%11 = OpImageRead %%f %%10 %%c\nOpFunctionEnd\nOpDecorate %%10 NonUniform\n' | python3 tools/spvnu.py)
  [ "$nu" = "fn0:0 caps= stray=1 half=1" ] && ok spirv:nonuniform:checker_sees_half || bad spirv:nonuniform:checker_sees_half "$nu"
  nu=$(printf '%%5 = OpFunction %%v None %%t\n%%10 = OpLoad %%i %%9\nOpImageWrite %%10 %%c %%v\nOpFunctionEnd\n' | python3 tools/spvnu.py); c=$?
  [ "$c" = 1 ] && [ "$nu" = "bad: image operand %10 not loaded from an access chain" ] && ok spirv:nonuniform:checker_needs_chain || bad spirv:nonuniform:checker_needs_chain "$c $nu"
  nu=$(spirv-dis "$T/e2e_subgroup.spv" | python3 tools/spvnu.py | sed 's/.* caps=/caps=/')
  [ "$nu" = "caps=" ] && ok spirv:nonuniform:subgroup_caps_not_counted || bad spirv:nonuniform:subgroup_caps_not_counted "$nu"
  cat > "$T/nu_uni.rig" <<'NUEOF'
import "std/tex.rig"
const NK: i32 = 2:i32
kernel fn ku(%out: ptr, %slot: i64, %pk: i64) -> void {
entry:
  %pick: bool = ne.i64 %pk, 0:i64
  %uvw: f32x4 = splat.f32x4 0.5:f32
  %s1: i64 = add.i64 %slot, 1:i64
  %s32: i32 = trunc.i32 %s1
  %sp: i32 = spec.i32 0:i64, 1:i32
  %sel: i32 = select.i32 %pick, %s32, %sp
  %a: f32x4 = tex3d.f32x4 %sel, %uvw, 0.0:f32
  %b: f32x4 = tex3d.f32x4 $NK, %uvw, 0.0:f32
  %c: f32x4 = tex2d.f32x4 3:i32, %uvw, 0.0:f32
  %d: f32x4 = imgload3d.f32x4 %s32, 0:i32, 0:i32, 0:i32
  %e: f32x4 = add.f32x4 %a, %b
  %f: f32x4 = add.f32x4 %c, %d
  %g: f32x4 = add.f32x4 %e, %f
  imgstore2d.f32x4 %sp, 0:i32, 0:i32, %g
  storeu.f32x4 %out, %g
  ret
}
NUEOF
  nu="compile failed"; $R "$T/nu_uni.rig" --spirv "$T/nu_uni.spv" && spirv-val --target-env vulkan1.2 "$T/nu_uni.spv" && nu=$(spirv-dis "$T/nu_uni.spv" | python3 tools/spvnu.py) \
    && [ "$nu" = "ku:0 caps=" ] && ok spirv:nonuniform:uniform_slots_plain || bad spirv:nonuniform:uniform_slots_plain "$nu"
fi
want=$(python3 tools/nuref.py)
for f in "" "--regs 0" "--threads 3 --chunk 1"; do
  $R tests/gpu/e2e_nonuniform.rig -o "$T/nu_cpu" $f && got=$("$T/nu_cpu" cpu); c=$?
  [ "$c" = 0 ] && [ "$got" = "$want" ] && ok "nonuniform:cpu_oracle:${f:-default}" || bad "nonuniform:cpu_oracle:${f:-default}" "exit $c $got"
done
want=$(printf '%s\n' "4 0" "1048568 0" "1048572 1" "268435448 1" "268435449 -11" "268435452 -11" "0 -11" "6 -11" "-8 -11")
wane=$(for b in 268435449 268435452 0 6 -8; do printf '{"err":"gpu_spirv_size","bytes":%s,"max":268435448}\n' "$b"; done)
for f in "" "--regs 0" "--threads 3 --chunk 1"; do
  $R tests/gpu/spv_size.rig -o "$T/szc" $f && got=$("$T/szc" check 2>"$T/szc.err"); c=$?
  [ "$c" = 0 ] && [ "$got" = "$want" ] && [ "$(cat "$T/szc.err")" = "$wane" ] && ok "spv_size:check:${f:-default}" || bad "spv_size:check:${f:-default}" "exit $c $got $(head -c 300 "$T/szc.err")"
done
{ for k in $(seq 0 39); do printf 'kernel fn k%d(%%o: ptr) -> void {\nentry:\n  %%g: i64 = global_id 0:i64\n  %%g8: i64 = shl.i64 %%g, 3:i64\n  %%p: ptr = ptradd.ptr %%o, %%g8\n  store.i64 %%p, %d:i64\n  ret\n}\n' "$k" "$k"; done; printf 'fn main() -> i64 {\nentry:\n  ret 7:i64\n}\n'; } > "$T/manyk.rig"
timeout 20 $R "$T/manyk.rig" -o "$T/manyk" --spirv "$T/manyk.spv"; c=$?; "$T/manyk"; r=$?
ne=$(spirv-dis "$T/manyk.spv" 2>/dev/null | grep -c OpEntryPoint)
[ "$c" = 0 ] && [ "$r" = 7 ] && { ! command -v spirv-dis >/dev/null || [ "$ne" = 40 ]; } && ok link:many_kernels_few_fns || bad link:many_kernels_few_fns "compile $c run $r entry points $ne (fn table sized without kernels: 16+ kernels next to 1 fn hung the link)"
sed 's/2654435761:i32/2246822519:i32/' tests/gpu/spv_size.rig > "$T/spv_var.rig" && $R "$T/spv_var.rig" -o "$T/spv_var" --spirv "$T/spv_var.spv" && python3 tools/spvpad.py "$T/spv_var.spv" "$T/spv_size_var.spv" 3145728 && ok spv_size:variant || bad spv_size:variant "variant module failed"
for t in 1048568 1048572 3145728; do
  python3 tools/spvpad.py "$T/spv_size.spv" "$T/spv_size_$t.spv" "$t" && [ "$(stat -c %s "$T/spv_size_$t.spv")" = "$t" ] && ok "spv_size:pad:$t" || bad "spv_size:pad:$t" "spvpad failed"
done
if command -v spirv-val >/dev/null; then
  for t in 1048568 1048572 3145728 var; do spirv-val --target-env vulkan1.2 "$T/spv_size_$t.spv" 2>"$T/spv_size_$t.val" && ok "spirv_val:spv_size_$t" || bad "spirv_val:spv_size_$t" "$(head -3 "$T/spv_size_$t.val")"; done
  for k in kernels e2e $GPU_E2E $GPU_VAL; do
    spirv-val --target-env vulkan1.2 "$T/$k.spv" 2>"$T/$k.val" && ok "spirv_val:$k" || bad "spirv_val:$k" "$(head -3 "$T/$k.val")"
  done
  if command -v spirv-dis >/dev/null; then
    p2=""; for k in kernels e2e $GPU_E2E $GPU_VAL; do n=$(spirv-dis "$T/$k.spv" 2>/dev/null | python3 -c 'import re,sys
print(sum(1 for l in sys.stdin for m in [re.search(r"OpS(?:Div|Rem|Mod) %\w+ %\w+ %u(?:long|int)_(\d+)$", l)] if m and (lambda c, w: 2 <= c < 1 << (w - 1) and not c & (c - 1))(int(m.group(1)), 64 if "%ulong_" in l else 32)))'); [ "$n" = 0 ] || p2="$p2 $k:$n"; done
    sd=$(spirv-dis "$T/e2e_divpow2.spv" 2>/dev/null | grep -c OpSDiv)
    [ -z "$p2" ] && [ "$sd" = 20 ] && ok spirv:div_pow2_as_shifts || bad spirv:div_pow2_as_shifts "pow2 divisors left:$p2 e2e_divpow2 OpSDiv $sd (want 20)"
  else echo '{"test":"spirv:div_pow2_as_shifts","skipped":"spirv-dis not installed"}'; fi
else echo '{"test":"spirv_val","skipped":"spirv-val not installed"}'; fi
gpu_res=""; tier_failed=""
if [ -n "$gpu_q" ] && [ -z "${RIGVK_GPU_SLOT_RESERVATION-}" ] && { [ -n "${RIGVK_GPU_SLOT_DIR-}" ] || [ -n "${XDG_RUNTIME_DIR-}" ]; } && [ -f /usr/include/vulkan/vulkan.h ] && make -s build/rigvk >/dev/null 2>&1; then
  rm -f "$T/tier.slot"
  RIGVK_GPU_SLOTS=$gpu_q RIGVK_GPU_SLOT_WAIT_MS=${RIGVK_GPU_SLOT_WAIT_MS:-3600000} build/rigvk --slot --ctx "${RIGVK_TEST_TIER_CTX:-4}" --vram-mb "${RIGVK_TEST_TIER_VRAM_MB:-256}" -- \
    sh -c 'echo "$RIGVK_GPU_SLOT_RESERVATION $RIGVK_GPU_SLOT_DIR" > "$1.tmp" && mv "$1.tmp" "$1" && while kill -0 "$2" 2>/dev/null; do sleep 1; done' sh "$T/tier.slot" $$ 2>"$T/tier.err" </dev/null >/dev/null & gpu_res=$!
  trap 'kill -TERM $gpu_res 2>/dev/null' EXIT
  trap 'kill -TERM $gpu_res 2>/dev/null; exit 130' INT TERM HUP
  while [ ! -s "$T/tier.slot" ] && kill -0 $gpu_res 2>/dev/null; do sleep 0.2; done
  if [ -s "$T/tier.slot" ]; then
    read -r tier_tok tier_dir < "$T/tier.slot"; export RIGVK_GPU_SLOT_RESERVATION=$tier_tok RIGVK_GPU_SLOT_DIR=$tier_dir
  else bad gpu:tier "machine queue: $(cat "$T/tier.err")"; gpu_res=""; tier_failed=1; fi
fi
VI=""; gpu_hw=0
{ [ -e /dev/nvidia0 ] || ls /dev/dri/renderD* >/dev/null 2>&1; } && gpu_hw=1
if [ -z "$tier_failed" ] && [ -f /usr/include/vulkan/vulkan.h ] && command -v vulkaninfo >/dev/null; then
  tries=1; [ "$gpu_hw" = 1 ] && tries=30
  for _ in $(seq $tries); do VI=$(timeout 20 vulkaninfo 2>/dev/null) && break; VI=""; [ "$tries" = 1 ] || sleep 2; done
fi
if [ -n "$VI" ] && make -s build/rigvk >/dev/null 2>&1; then
  fails=0
  for i in 1 2 3 4 5; do timeout 60 "$T/gpu_e2e"; c=$?; [ "$c" = 12 ] || fails=$((fails+1)); done
  [ "$fails" = 0 ] && ok gpu:e2e5 || bad gpu:e2e5 "$fails failures (last exit $c)"
  for k in $GPU_E2E; do
    sw=""; [ "$k" = e2e_vram ] && sw=0
    RIGVK_GPU_SLOT_VRAM_MB=${sw:-${RIGVK_GPU_SLOT_VRAM_MB-}} timeout 60 "$T/gpu_$k" >"$T/$k.out" 2>"$T/$k.run.err" && [ ! -s "$T/$k.out" ] && ok "gpu:$k" || bad "gpu:$k" "failed $(head -c 300 "$T/$k.run.err")"
  done
  [ "$(cat "$T/e2e_spec.run.err")" = '{"rigvk_unprepared_spec":"sk","spec":{"0":7}}' ] && ok gpu:e2e_spec:one_unprepared_line || bad gpu:e2e_spec:one_unprepared_line "$(head -c 300 "$T/e2e_spec.run.err")"
  nuo=$(timeout 60 "$T/gpu_e2e_nonuniform" 2>"$T/nu.err"); c=$?
  if [ "$c" = 0 ] && [ "${nuo%%prepare=*}" = "nonuniform=0 " ]; then echo '{"test":"gpu:nonuniform","skipped":"device lacks non-uniform texture indexing"}'
  else [ "$c" = 0 ] && [ "$nuo" = "$(python3 tools/nuref.py; printf 'gpu_out_mismatch=0\ngpu_img_mismatch=0')" ] && [ ! -s "$T/nu.err" ] && ok gpu:nonuniform || bad gpu:nonuniform "exit $c $nuo $(head -c 300 "$T/nu.err")"; fi
  nuo=$(RIGVK_NO_NONUNIFORM=1 timeout 60 "$T/gpu_e2e_nonuniform" 2>"$T/nu.err"); c=$?
  if [ "$c" = 0 ] && [ "${nuo%% *}" = "skip=no_textures" ]; then echo '{"test":"gpu:nonuniform:refused_without_feature","skipped":"no textures"}'
  else [ "$c" = 0 ] && [ "$nuo" = "nonuniform=0 prepare=-1" ] && [ "$(cat "$T/nu.err")" = "$(printf '%s\n%s' '{"err":"rigvk_nonuniform_unsupported","need":"shaderSampledImageArrayNonUniformIndexing+shaderStorageImageArrayNonUniformIndexing"}' '{"err":"rigvk_invalid_step"}')" ] \
    && ok gpu:nonuniform:refused_without_feature || bad gpu:nonuniform:refused_without_feature "exit $c $nuo $(head -c 300 "$T/nu.err")"; fi
  szo=$(timeout 120 "$T/gpu_spv_size" "$T/spv_size_1048568.spv" 2>"$T/sz.err"); c=$?
  [ "$c" = 0 ] && [ "$szo" = "$(printf '%s\n' "file load=0 area=fixed run=1" "small load=0 area=fixed run=1" "file_again load=0 area=fixed run=1")" ] && [ ! -s "$T/sz.err" ] && ok gpu:spv_size:fixed_edge || bad gpu:spv_size:fixed_edge "exit $c $szo $(head -c 300 "$T/sz.err")"
  szo=$(timeout 300 "$T/gpu_spv_size" "$T/spv_size_1048572.spv" "$T/spv_size_3145728.spv" "$T/spv_size_var.spv" limit 2>"$T/sz.err"); c=$?
  [ "$c" = 0 ] && [ "$szo" = "$(printf '%s\n' "file load=0 area=grown run=1" "small load=0 area=fixed run=1" "file_again load=0 area=grown run=1" "bigger load=0 area=grown run=1" "prepare_all=0" "variant load=0 area=grown run=0" "bigger_again load=0 area=grown run=1" "limit load=0 area=grown run=0" "over4 load=-11 area=grown run=0" "over1 load=-11 area=grown run=0" "small_after load=0 area=fixed run=1" "region_after_small=0")" ] \
    && [ "$(cat "$T/sz.err")" = "$(printf '%s\n%s' '{"err":"gpu_spirv_size","bytes":268435452,"max":268435448}' '{"err":"gpu_spirv_size","bytes":268435449,"max":268435448}')" ] && ok gpu:spv_size:grown || bad gpu:spv_size:grown "exit $c $szo $(head -c 300 "$T/sz.err")"
  szo=$(timeout 120 "$T/gpu_spv_size" badoff 2>"$T/sz.err"); c=$?
  [ "$c" = 0 ] && [ "$szo" = "$(printf 'badoff=%s prepare=-1\n' 0 1 2 3)" ] && [ "$(cat "$T/sz.err")" = "$(printf '{"err":"vk","call":"module_size","result":-3}\n%.0s' 1 2 3 4)" ] && ok gpu:spv_size:bad_offsets || bad gpu:spv_size:bad_offsets "exit $c $szo $(head -c 300 "$T/sz.err")"
  RIGVK_NO_STORAGE16=1 timeout 60 "$T/gpu_e2e_half" skip-ok; c1=$?; RIGVK_NO_STORAGE16=1 timeout 60 "$T/gpu_e2e_half"; c2=$?
  [ "$c1" = 0 ] && [ "$c2" = 19 ] && ok gpu:e2e_half:no_storage16_reported || bad gpu:e2e_half:no_storage16_reported "$c1 $c2"
  hc=$(timeout 60 "$T/gpu_e2e_half" count); c=$?; hn=$(echo "$hc" | sed -n 's/^{"half_self_readback_unrounded":\([0-9]*\),"of":4096}$/\1/p')
  [ "$c" = 0 ] && [ -n "$hn" ] && ok "gpu:e2e_half:self_readback_unrounded=$hn" || bad gpu:e2e_half:self_readback "$c $hc"
  lc=$(timeout 60 "$T/gpu_e2e_listcost"); c=$?
  m=$(echo "$lc" | sed -n 's/.*"mean_ns":\([0-9]*\).*/\1/p')
  lim=2000; echo "$VI" | grep -q 'deviceName.*RTX 3070' || lim=999999999
  if [ "$c" = 0 ] && echo "$lc" | grep -q '"records":401,.*"time_matches_steps":1' && [ -n "$m" ] && [ "$m" -lt "$lim" ]; then ok "gpu:listcost:mean_ns=$m"
  else bad gpu:listcost "exit $c $lc"; fi
  gco=$(timeout 60 "$T/gpu_e2e_contract" 2>"$T/contract.err"); c=$?
  nl=$(grep -c '^{"gpu_contract":' "$T/contract.err")
  if [ "$c" = 0 ] && [ -z "$gco" ] && [ "$nl" = 24 ] && [ "$(grep -v '^{"gpu_contract":' "$T/contract.err")" = '{"err":"rigvk_invalid_step"}' ] &&
     grep -q '^{"gpu_contract":"require","fn":"lim","check":0,"gid":\[[0-9]*,0,0\],"a":[0-9]*,"b":1000,"failures":108}$' "$T/contract.err" &&
     grep -q '^{"gpu_contract":"ensure","fn":"lim","check":0,"gid":\[[0-9]*,0,0\],"a":-[0-9]*,"b":0,"failures":173}$' "$T/contract.err" &&
     grep -q '^{"gpu_contract":"check","fn":"kfail","check":0,"gid":\[[0-9]*,0,0\],"a":"[0-9]*","b":"500","failures":173}$' "$T/contract.err" &&
     grep -q '^{"gpu_contract":"check","fn":"kfail","check":1,"gid":\[13,0,0\],"a":1003,"b":1003,"failures":173}$' "$T/contract.err"; then ok gpu:contract
  else bad gpu:contract "exit $c lines $nl $(head -c 300 "$T/contract.err")"; fi
  e=$("$T/gpu_e2e_contract" c 2>&1 >/dev/null); c=$?
  [ "$c" = 134 ] && [ "$e" = '{"contract":"check","fn":"kfail","check":0}' ] && ok gpu:contract:cpu_dispatch || bad gpu:contract:cpu_dispatch "exit $c $e"
  $R tests/gpu/e2e_contract.rig -o "$T/gpu_e2e_contract_nc" --no-contracts && e=$(timeout 60 "$T/gpu_e2e_contract_nc" n 2>&1); c=$?
  [ "$c" = 0 ] && [ -z "$e" ] && ok gpu:contract:no_contracts || bad gpu:contract:no_contracts "exit $c $e"
  if echo "$VI" | grep -q VK_EXT_memory_budget; then
    if cc -std=c11 -O2 -pthread tools/rigvk.c tests/gpu/vram_wait.c -Wl,--wrap=vkGetPhysicalDeviceMemoryProperties2,--wrap=vkAllocateMemory,--wrap=vkCreateDevice -lvulkan -o "$T/rigvk_vram" && $R tests/gpu/vram_wait.rig -o "$T/vram_wait" && $R tests/gpu/vram_tex.rig -o "$T/vram_tex"; then
      vw() { env -u RIGVK_GPU_SLOTS -u RIGVK_GPU_SLOT_RESERVATION -u RIGVK_GPU_SLOT_DIR timeout 30 "$T/vram_wait" "$T/rigvk_vram" 2>"$T/vw.err"; }
      o=$(unset RIGVK_VRAM_WAIT_MS; RIGVK_TEST_BUDGET_FAILS=-1 vw)
      [ "$o" = open=0 ] && grep -qxE '\{"err":"vk","call":"vram_budget","result":-2,"asked":16777216,"budget":[0-9]+,"in_use":[0-9]+,"heap":[0-9]+,"waited_ms":0\}' "$T/vw.err" && [ "$(wc -l < "$T/vw.err")" = 1 ] && ok gpu:vram_budget:numbers || bad gpu:vram_budget:numbers "$o $(cat "$T/vw.err")"
      o=$(unset RIGVK_VRAM_WAIT_MS; RIGVK_TEST_BUDGET_FAILS=5 vw)
      [ "$o" = open=0 ] && ok gpu:vram_budget:no_wait_default || bad gpu:vram_budget:no_wait_default "$o"
      o=$(RIGVK_TEST_BUDGET_FAILS=5 RIGVK_VRAM_WAIT_MS=10000 vw)
      [ "$o" = open=1 ] && [ ! -s "$T/vw.err" ] && ok gpu:vram_budget:wait_then_open || bad gpu:vram_budget:wait_then_open "$o $(cat "$T/vw.err")"
      o=$(RIGVK_TEST_BUDGET_FAILS=-1 RIGVK_VRAM_WAIT_MS=300 vw)
      [ "$o" = open=0 ] && grep -qE '"waited_ms":([3-9][0-9]{2}|[1-9][0-9]{3,})\}$' "$T/vw.err" && ok gpu:vram_budget:wait_timeout || bad gpu:vram_budget:wait_timeout "$o $(cat "$T/vw.err")"
      vt() { (unset RIGVK_VRAM_WAIT_MS; export RIGVK_TEST_ALLOC_MIN=4194304; env -u RIGVK_GPU_SLOTS -u RIGVK_GPU_SLOT_RESERVATION -u RIGVK_GPU_SLOT_DIR "$@" timeout 30 "$T/vram_tex" "$T/rigvk_vram" ${VT_ARG:-} 2>"$T/vt.err"); }
      nums='"asked":[0-9]+,"budget":[0-9]+,"in_use":[0-9]+,"heap":[0-9]+,"waited_ms"'
      o=$(vt RIGVK_TEST_ALLOC_FAILS=5)
      [ "$o" = "open=1 tex=-3 bytes_ok=0" ] && grep -qxE '\{"err":"rigvk_texture","result":-2,"asked":(419[0-9]{4}|4[2-9][0-9]{5}),"budget":[0-9]+,"in_use":[0-9]+,"heap":[0-9]+,"waited_ms":0\}' "$T/vt.err" && ok gpu:vram_wait:texture_numbers || bad gpu:vram_wait:texture_numbers "$o $(cat "$T/vt.err")"
      o=$(vt RIGVK_TEST_ALLOC_FAILS=5 RIGVK_VRAM_WAIT_MS=10000)
      [ "$o" = "open=1 tex=0 bytes_ok=1" ] && ! grep -q '"err"' "$T/vt.err" && ok gpu:vram_wait:texture_alloc_retry || bad gpu:vram_wait:texture_alloc_retry "$o $(cat "$T/vt.err")"
      o=$(vt RIGVK_TEST_ALLOC_FAILS=-1 RIGVK_VRAM_WAIT_MS=300)
      [ "$o" = "open=1 tex=-3 bytes_ok=0" ] && grep -qE '^\{"err":"rigvk_texture","result":-2,'"$nums"':([3-9][0-9]{2}|[1-9][0-9]{3,})\}$' "$T/vt.err" && ok gpu:vram_wait:texture_timeout || bad gpu:vram_wait:texture_timeout "$o $(cat "$T/vt.err")"
      o=$(vt RIGVK_TEST_BUDGET_SKIP=2 RIGVK_TEST_BUDGET_FAILS=4 RIGVK_VRAM_WAIT_MS=10000 RIGVK_TIME=1)
      [ "$o" = "open=1 tex=0 bytes_ok=1" ] && ! grep -q '"err"' "$T/vt.err" && grep -q '^{"rigvk_time":"vram_wait","name":"texture",' "$T/vt.err" && ok gpu:vram_wait:texture_budget_retry || bad gpu:vram_wait:texture_budget_retry "$o $(cat "$T/vt.err")"
      o=$(vt RIGVK_TEST_DEVICE_FAILS=3)
      [ "$o" = "open=0 st=-3" ] && grep -qxE '\{"err":"vk","call":"vkCreateDevice\(pd, &dci, 0, &dev\)","result":-2,"asked":0,"budget":[0-9]+,"in_use":[0-9]+,"heap":[0-9]+,"waited_ms":0,"reason":"vram","attempts":1\}' "$T/vt.err" && ok gpu:vram_wait:device_numbers || bad gpu:vram_wait:device_numbers "$o $(cat "$T/vt.err")"
      o=$(vt RIGVK_TEST_DEVICE_FAILS=3 RIGVK_VRAM_WAIT_MS=10000)
      [ "$o" = "open=1 tex=0 bytes_ok=1" ] && ! grep -q '"err"' "$T/vt.err" && ok gpu:vram_wait:device_retry || bad gpu:vram_wait:device_retry "$o $(cat "$T/vt.err")"
      o=$(vt RIGVK_TEST_DEVICE_FAILS=3 RIGVK_TEST_DEVICE_INIT=1 RIGVK_TEST_BUDGET_FAILS=3 RIGVK_VRAM_WAIT_MS=10000)
      [ "$o" = "open=1 tex=0 bytes_ok=1" ] && ! grep -q '"err"' "$T/vt.err" && ok gpu:vram_wait:device_init_failed_retry || bad gpu:vram_wait:device_init_failed_retry "$o $(cat "$T/vt.err")"
      o=$(vt RIGVK_TEST_DEVICE_FAILS=4 RIGVK_TEST_DEVICE_INIT=1 RIGVK_VRAM_WAIT_MS=10000 RIGVK_TIME=1)
      [ "$o" = "open=1 tex=0 bytes_ok=1" ] && ! grep -q '"err"' "$T/vt.err" && grep -q '^{"rigvk_time":"vram_wait","name":"vkCreateDevice' "$T/vt.err" && ok gpu:vram_wait:device_init_failed_budget_free || bad gpu:vram_wait:device_init_failed_budget_free "$o $(cat "$T/vt.err")"
      o=$(vt RIGVK_TEST_DEVICE_FAILS=3 RIGVK_TEST_DEVICE_HOST=1 RIGVK_VRAM_WAIT_MS=10000)
      [ "$o" = "open=1 tex=0 bytes_ok=1" ] && ! grep -q '"err"' "$T/vt.err" && ok gpu:vram_wait:device_host_oom_retry || bad gpu:vram_wait:device_host_oom_retry "$o $(cat "$T/vt.err")"
      t0=$(date +%s); o=$(vt RIGVK_TEST_DEVICE_FAILS=1 RIGVK_TEST_DEVICE_INIT=1); t1=$(date +%s)
      [ "$o" = "open=0 st=-3" ] && [ $((t1 - t0)) -lt 5 ] && grep -qxE '\{"err":"vk","call":"vkCreateDevice\(pd, &dci, 0, &dev\)","result":-3,"asked":0,"budget":[0-9]+,"in_use":[0-9]+,"heap":[0-9]+,"waited_ms":0,"reason":"contexts","attempts":1\}' "$T/vt.err" && ok gpu:vram_wait:device_init_failed_no_wait || bad gpu:vram_wait:device_init_failed_no_wait "$o $((t1 - t0))s $(cat "$T/vt.err")"
      o=$(vt RIGVK_TEST_DEVICE_FAILS=-1 RIGVK_TEST_DEVICE_INIT=1 RIGVK_VRAM_WAIT_MS=300)
      [ "$o" = "open=0 st=-3" ] && grep -qxE '\{"err":"vk","call":"vkCreateDevice\(pd, &dci, 0, &dev\)","result":-3,'"$nums"':([3-9][0-9]{2}|[1-9][0-9]{3,}),"reason":"contexts","attempts":[23]\}' "$T/vt.err" && ok gpu:vram_wait:device_init_failed_timeout || bad gpu:vram_wait:device_init_failed_timeout "$o $(cat "$T/vt.err")"
      t0=$(date +%s); o=$(vt RIGVK_TEST_DEVICE_FAILS=-1 RIGVK_TEST_DEVICE_INIT=1 RIGVK_DEVICE_RETRIES=2 RIGVK_VRAM_WAIT_MS=60000); t1=$(date +%s)
      [ "$o" = "open=0 st=-3" ] && [ $((t1 - t0)) -lt 5 ] && grep -qxE '\{"err":"vk","call":"vkCreateDevice\(pd, &dci, 0, &dev\)","result":-3,'"$nums"':([5-9][0-9]{2}|1[0-9]{3}),"reason":"contexts","attempts":3\}' "$T/vt.err" && ok gpu:vram_wait:device_retry_cap_backoff || bad gpu:vram_wait:device_retry_cap_backoff "$o $((t1 - t0))s $(cat "$T/vt.err")"
      t0=$(date +%s); o=$(vt RIGVK_TEST_DEVICE_FAILS=-1 RIGVK_TEST_DEVICE_FEATURE=1 RIGVK_VRAM_WAIT_MS=10000); t1=$(date +%s)
      [ "$o" = "open=0 st=-1" ] && [ $((t1 - t0)) -lt 5 ] && grep -qxF '{"err":"vk","call":"vkCreateDevice(pd, &dci, 0, &dev)","result":-8}' "$T/vt.err" && ok gpu:vram_wait:device_feature_not_retried || bad gpu:vram_wait:device_feature_not_retried "$o $((t1 - t0))s $(cat "$T/vt.err")"
      t0=$(date +%s); o=$(VT_ARG=big vt RIGVK_VRAM_WAIT_MS=10000); t1=$(date +%s)
      [ "$o" = "open=1 tex=-3 bytes_ok=0" ] && [ $((t1 - t0)) -lt 5 ] && grep -qE '^\{"err":"rigvk_texture","result":-2,"asked":[0-9]{11,},.*"waited_ms":0\}$' "$T/vt.err" && ok gpu:vram_wait:oversized_fails_fast || bad gpu:vram_wait:oversized_fails_fast "$o $((t1 - t0))s $(cat "$T/vt.err")"
      o=$(unset RIGVK_VRAM_WAIT_MS; RIGVK_TEST_ALLOC_FAILS=3 RIGVK_TEST_ALLOC_MIN=16777216 RIGVK_VRAM_WAIT_MS=10000 vw)
      [ "$o" = open=1 ] && ! grep -q '"err"' "$T/vw.err" && ok gpu:vram_wait:heap_alloc_retry || bad gpu:vram_wait:heap_alloc_retry "$o $(cat "$T/vw.err")"
    else bad gpu:vram_budget:build failed; fi
  else echo '{"test":"gpu:vram_budget","skipped":"no VK_EXT_memory_budget"}'; fi
  if $R tests/gpu/slot_hold.rig -o "$T/slot_hold"; then
    SH="$T/slot_hold"; RV=build/rigvk
    SLV="RIGVK_GPU_SLOTS RIGVK_GPU_SLOT_CTX RIGVK_GPU_SLOT_VRAM_MB RIGVK_GPU_SLOT_CTX_TOTAL RIGVK_GPU_SLOT_VRAM_TOTAL_MB RIGVK_GPU_SLOT_KEY RIGVK_GPU_SLOT_WAIT_MS RIGVK_GPU_SLOT_DIR RIGVK_GPU_SLOT_RESERVATION RIGVK_GPU_MAX_CLIENTS RIGVK_TEST_CLIENT_NODE RIGVK_GPU_SLOT_CAP_TTL_S RIGVK_DEVICE_RETRIES"
    for v in $SLV; do eval "sl_set_$v=\${$v+1}; sl_val_$v=\${$v-}"; unset $v; done
    slot_wait_open() { for _ in $(seq 300); do grep -q 'open st=' "$1" 2>/dev/null && return 0; sleep 0.1; done; return 1; }
    slot_wait_file() { for _ in $(seq 300); do [ -e "$1" ] && return 0; sleep 0.1; done; return 1; }
    TL='"waited_ms":[0-9]+,"pos":[0-9]+'
    D=$T/slots_unset; rm -rf "$D"
    o=$(RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>&1)
    [ "$o" = "open st=0
closed 0" ] && [ ! -e "$D" ] && ok gpu:slots:unset_untouched || bad gpu:slots:unset_untouched "$o $(ls -a "$D" 2>&1)"
    D=$T/slots_big; rm -rf "$D"
    t0=$(date +%s); o=$(RIGVK_GPU_SLOTS=2 RIGVK_GPU_SLOT_CTX=3 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err"); t1=$(date +%s)
    [ "$o" = "open st=-3" ] && [ $((t1 - t0)) -lt 5 ] && [ "$(cat "$T/sl.err")" = '{"err":"rigvk_slot","reason":"too_big","ctx":3,"vram_mb":0,"ctx_total":2,"vram_total_mb":0}' ] && ok gpu:slots:too_big_ctx || bad gpu:slots:too_big_ctx "$o $(cat "$T/sl.err")"
    o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_VRAM_TOTAL_MB=500 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 629145600 0 2>"$T/sl.err")
    [ "$o" = "open st=-3" ] && [ "$(cat "$T/sl.err")" = '{"err":"rigvk_slot","reason":"too_big","ctx":1,"vram_mb":600,"ctx_total":6,"vram_total_mb":500}' ] && ok gpu:slots:too_big_vram_from_request || bad gpu:slots:too_big_vram_from_request "$o $(cat "$T/sl.err")"
    D=$T/slots_machine; rm -rf "$D"
    o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_CTX=7 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err")
    [ "$o" = "open st=-3" ] && [ "$(cat "$T/sl.err")" = '{"err":"rigvk_slot","reason":"too_big","ctx":7,"vram_mb":0,"ctx_total":6,"vram_total_mb":6144}' ] && ok gpu:slots:machine_defaults || bad gpu:slots:machine_defaults "$o $(cat "$T/sl.err")"
    printf '\r\n ctx = 3\r\n\r\nvram_mb=1000 \r\n  # comment\r\n\r\n' > "$D/config"
    o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_CTX=4 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err")
    [ "$o" = "open st=-3" ] && [ "$(cat "$T/sl.err")" = '{"err":"rigvk_slot","reason":"too_big","ctx":4,"vram_mb":0,"ctx_total":3,"vram_total_mb":1000}' ] && ok gpu:slots:machine_config_file || bad gpu:slots:machine_config_file "$o $(cat "$T/sl.err")"
    o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_CTX=4 RIGVK_GPU_SLOT_CTX_TOTAL=4 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err")
    [ "$o" = "open st=0
closed 0" ] && ok gpu:slots:machine_env_overrides_config || bad gpu:slots:machine_env_overrides_config "$o $(cat "$T/sl.err")"
    printf 'ctx=3\nslots=1\n' > "$D/config"
    o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err")
    [ "$o" = "open st=-3" ] && [ "$(cat "$T/sl.err")" = '{"err":"rigvk_slot","reason":"bad_config"}' ] && ok gpu:slots:machine_bad_config || bad gpu:slots:machine_bad_config "$o $(cat "$T/sl.err")"
    rm -f "$D/config"; ln -s /dev/null "$D/config"
    o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err")
    [ "$o" = "open st=-3" ] && [ "$(cat "$T/sl.err")" = '{"err":"rigvk_slot","reason":"bad_config"}' ] && ok gpu:slots:machine_config_symlink || bad gpu:slots:machine_config_symlink "$o $(cat "$T/sl.err")"
    D=$T/slots_join; rm -rf "$D" "$T/sl.order"
    ( RIGVK_GPU_SLOTS=2 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 1500 0 1 1500 2>&1 | sed -u 's/^/A /' >> "$T/sl.order" ) & p1=$!
    slot_wait_open "$T/sl.order"
    ( RIGVK_GPU_SLOTS=2 RIGVK_GPU_SLOT_CTX=2 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>&1 | sed -u 's/^/B /' >> "$T/sl.order" ) & p2=$!
    wait $p1 $p2
    [ "$(tr '\n' ' ' < "$T/sl.order")" = "A open st=0 A open2 st=0 A closed 0 B open st=0 B closed 0 " ] && ok gpu:slots:owner_second_session_skips_queue || bad gpu:slots:owner_second_session_skips_queue "$(tr '\n' ' ' < "$T/sl.order")"
    D=$T/slots_keep; rm -rf "$D"
    RIGVK_GPU_SLOTS=2 RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 2500 0 2 > "$T/sl.a" 2>&1 & apid=$!
    for _ in $(seq 300); do grep -q closed1 "$T/sl.a" && break; sleep 0.1; done
    o=$(RIGVK_GPU_SLOTS=2 RIGVK_GPU_SLOT_CTX=2 RIGVK_GPU_SLOT_WAIT_MS=500 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err"); wait $apid
    [ "$(tr '\n' ' ' < "$T/sl.a")" = "open st=0 open2 st=0 closed1 0 closed 0 " ] && [ "$o" = "open st=-3" ] && grep -qxE '\{"err":"rigvk_slot","reason":"timeout",'"$TL"',"blocked":"ctx","ctx":2,"vram_mb":0,"ctx_used":1,"ctx_total":2,"vram_used_mb":0,"vram_total_mb":0\}' "$T/sl.err" && ok gpu:slots:owner_units_until_last_session || bad gpu:slots:owner_units_until_last_session "$(tr '\n' ' ' < "$T/sl.a") / $o $(cat "$T/sl.err")"
    D=$T/slots_fifo; rm -rf "$D" "$T/sl.order"
    ( RIGVK_GPU_SLOTS=3 RIGVK_GPU_SLOT_CTX=2 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 2500 0 0 2>&1 | sed -u 's/^/A /' >> "$T/sl.order" ) & p1=$!
    slot_wait_open "$T/sl.order"
    ( RIGVK_GPU_SLOTS=3 RIGVK_GPU_SLOT_CTX=3 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 500 0 0 2>&1 | sed -u 's/^/B /' >> "$T/sl.order" ) & p2=$!
    sleep 0.5
    ( RIGVK_GPU_SLOTS=3 RIGVK_GPU_SLOT_CTX=1 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>&1 | sed -u 's/^/C /' >> "$T/sl.order" ) & p3=$!
    wait $p1 $p2 $p3
    [ "$(tr '\n' ' ' < "$T/sl.order")" = "A open st=0 A closed 0 B open st=0 B closed 0 C open st=0 C closed 0 " ] && ok gpu:slots:fifo_no_overtake || bad gpu:slots:fifo_no_overtake "$(tr '\n' ' ' < "$T/sl.order")"
    D=$T/slots_vram; rm -rf "$D"; vp=""
    for i in 1 2 3 4; do RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_VRAM_MB=1536 RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 8000 0 0 > "$T/sl.v$i" 2>&1 & vp="$vp $!"; slot_wait_open "$T/sl.v$i"; done
    o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_VRAM_MB=1536 RIGVK_GPU_SLOT_WAIT_MS=500 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err"); wait $vp
    [ "$(cat "$T/sl.v1" "$T/sl.v2" "$T/sl.v3" "$T/sl.v4" | grep -c 'open st=0')" = 4 ] && [ "$o" = "open st=-3" ] && grep -qxE '\{"err":"rigvk_slot","reason":"timeout",'"$TL"',"blocked":"vram","ctx":1,"vram_mb":1536,"ctx_used":4,"ctx_total":6,"vram_used_mb":6144,"vram_total_mb":6144\}' "$T/sl.err" && ok gpu:slots:fifth_big_session_waits_on_vram || bad gpu:slots:fifth_big_session_waits_on_vram "$o $(cat "$T/sl.err")"
    D=$T/slots_wrap; rm -rf "$D" "$T/sl.up"; mkdir -p "$D"; printf 'ctx=8\n' > "$D/config"
    rm -f "$T/sl.term"
    RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot --ctx 7 --vram-mb 256 -- sh -c 'trap "echo got > \"\$2\"; exit 3" TERM; : > "$1"; sleep 300 & wait' sh "$T/sl.up" "$T/sl.term" & wpid=$!
    slot_wait_file "$T/sl.up"
    RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 2500 0 0 > "$T/sl.a" 2>&1 & apid=$!
    slot_wait_open "$T/sl.a"
    o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_WAIT_MS=500 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err"); wait $apid
    kill -TERM $wpid; wait $wpid; wc=$?
    [ "$(head -1 "$T/sl.a")" = "open st=0" ] && [ "$o" = "open st=-3" ] && grep -qxE '\{"err":"rigvk_slot","reason":"timeout",'"$TL"',"blocked":"ctx","ctx":1,"vram_mb":0,"ctx_used":8,"ctx_total":8,"vram_used_mb":256,"vram_total_mb":6144\}' "$T/sl.err" && [ "$wc" = 3 ] && [ "$(cat "$T/sl.term" 2>/dev/null)" = got ] && ok gpu:slots:wrapper_ctx7_plus_one || bad gpu:slots:wrapper_ctx7_plus_one "$(cat "$T/sl.a") / $o $(cat "$T/sl.err") wrapper=$wc"
    rm -f "$T/sl.up"
    RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot --ctx 8 -- sh -c ': > "$1"; exec sleep 300' sh "$T/sl.up" & wpid=$!
    slot_wait_file "$T/sl.up"
    RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_WAIT_MS=20000 RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 0 0 0 > "$T/sl.b" 2>&1 & bpid=$!
    sleep 1; pre=$(cat "$T/sl.b"); kill -9 $wpid; wait $wpid 2>/dev/null; wait $bpid
    [ -z "$pre" ] && [ "$(head -1 "$T/sl.b")" = "open st=0" ] && ok gpu:slots:wrapper_death_frees || bad gpu:slots:wrapper_death_frees "pre=$pre $(cat "$T/sl.b")"
    o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot --ctx 8 -- /nonexistent/cmd 2>&1); wc=$?
    o2=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_CTX=8 RIGVK_GPU_SLOT_WAIT_MS=0 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>&1)
    [ "$wc" = 127 ] && [ "$o" = '{"err":"rigvk_slot","reason":"exec","errno":2}' ] && [ "$(echo "$o2" | head -1)" = "open st=0" ] && ok gpu:slots:wrapper_exec_failure_frees || bad gpu:slots:wrapper_exec_failure_frees "$wc $o / $o2"
    RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot -- sh -c 'exit 7'; wc=$?
    rm -rf "$T/slots_wrap_off"; RIGVK_GPU_SLOTS= RIGVK_GPU_SLOT_DIR="$T/slots_wrap_off" $RV --slot --ctx 3 -- sh -c 'exit 5'; wc2=$?
    [ "$wc" = 7 ] && [ "$wc2" = 5 ] && [ ! -e "$T/slots_wrap_off" ] && ok gpu:slots:wrapper_exit_code || bad gpu:slots:wrapper_exit_code "$wc $wc2"
    DJ=$T/slots_join; rm -rf "$DJ" "$T/sl.j"; mkdir -m 700 "$DJ"; printf 'ctx=2\nvram_mb=1000\n' > "$DJ/config"
    env -u RIGVK_GPU_SLOTS RIGVK_GPU_SLOT_DIR="$DJ" $RV --slot --ctx 2 -- sh -c 'echo "$RIGVK_GPU_SLOTS ${RIGVK_GPU_SLOT_RESERVATION%%-*}" > "$1.t"; mv "$1.t" "$1"; exec sleep 300' sh "$T/sl.j" & wpid=$!
    slot_wait_file "$T/sl.j"
    o=$(env -u RIGVK_GPU_SLOTS RIGVK_GPU_SLOT_WAIT_MS=500 RIGVK_GPU_SLOT_DIR="$DJ" timeout 60 $RV --slot --ctx 1 -- true 2>&1); wc=$?
    t0=$(date +%s); o2=$(env -u RIGVK_GPU_SLOTS RIGVK_GPU_SLOT_DIR="$DJ" timeout 10 $RV --slot -- sh -c 'echo "$RIGVK_GPU_SLOTS|${RIGVK_GPU_SLOT_RESERVATION-none}"'); wc2=$?
    env -u RIGVK_GPU_SLOTS -u RIGVK_GPU_SLOT_RESERVATION RIGVK_GPU_SLOT_DIR="$DJ" timeout 10 $RV --slot -- true; wc3=$?; t1=$(date +%s)
    o3=$(env -u RIGVK_GPU_SLOTS RIGVK_GPU_SLOT_WAIT_MS=500 RIGVK_GPU_SLOT_DIR="$DJ" timeout 60 $RV --slot -- "$SH" $RV 0 0 0 2>"$T/sl.err")
    o4=$(env -u RIGVK_GPU_SLOTS RIGVK_GPU_SLOT_RESERVATION= RIGVK_GPU_SLOT_WAIT_MS=500 RIGVK_GPU_SLOT_DIR="$DJ" timeout 60 $RV --slot --ctx 1 -- true 2>&1); wc4=$?
    kill -TERM $wpid; wait $wpid 2>/dev/null
    [ "$(cat "$T/sl.j")" = "machine h" ] && [ "$wc" = 125 ] && echo "$o" | grep -qE '^\{"err":"rigvk_slot","reason":"timeout",.*"blocked":"ctx",.*"ctx_used":2,"ctx_total":2,' \
      && ok gpu:slots:unset_wrapper_joins_machine || bad gpu:slots:unset_wrapper_joins_machine "$(cat "$T/sl.j") $wc $o"
    [ "$wc4" = 125 ] && echo "$o4" | grep -qE '^\{"err":"rigvk_slot","reason":"timeout",.*"blocked":"ctx",' && ok gpu:slots:empty_reservation_var_joins_machine || bad gpu:slots:empty_reservation_var_joins_machine "$wc4 $o4"
    [ "$wc2" = 0 ] && [ "$o2" = "machine|none" ] && [ "$wc3" = 0 ] && [ $((t1 - t0)) -lt 5 ] && [ "$o3" = "open st=-3" ] && grep -qE '^\{"err":"rigvk_slot","reason":"timeout",.*"blocked":"ctx",' "$T/sl.err" \
      && ok gpu:slots:unset_bare_wrapper_queues_sessions || bad gpu:slots:unset_bare_wrapper_queues_sessions "$wc2 $o2 $wc3 $((t1 - t0)) $o3 $(head -c 200 "$T/sl.err")"
    D=$T/slots_res; rm -rf "$D"
    o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_CTX_TOTAL=2 RIGVK_GPU_SLOT_WAIT_MS=2000 RIGVK_GPU_SLOT_DIR="$D" timeout 60 $RV --slot --ctx 2 --vram-mb 100 -- sh -c '
      S=$1; RV=$2; T=$3
      "$S" $RV 4000 0 0 > "$T/sl.r1" 2>&1 & p1=$!
      "$S" $RV 4000 0 0 > "$T/sl.r2" 2>&1 & p2=$!
      for _ in $(seq 300); do grep -q "open st=" "$T/sl.r1" && grep -q "open st=" "$T/sl.r2" && break; sleep 0.1; done
      "$S" $RV 0 0 0 2>&1; wait $p1 $p2
      echo "$RIGVK_GPU_SLOT_RESERVATION" | cut -c1-2' sh "$SH" $RV "$T" 2>&1)
    o2=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot --ctx 1 --vram-mb 100 -- sh -c 'RIGVK_GPU_SLOT_WAIT_MS=2000 "$1" "$2" 0 209715200 0' sh "$SH" $RV 2>&1)
    o3=$(RIGVK_GPU_SLOT_DIR="$D" RIGVK_GPU_SLOT_RESERVATION=h-1-1 timeout 60 "$SH" $RV 0 0 0 2>&1)
    [ "$(head -1 "$T/sl.r1")$(head -1 "$T/sl.r2")" = "open st=0open st=0" ] && [ "$o" = '{"err":"rigvk_slot","reason":"reservation_exceeded","reserved_ctx":2,"reserved_vram_mb":100,"used_ctx":2,"used_vram_mb":0,"ctx":1,"vram_mb":0}
open st=-3
h-' ] && [ "$o2" = '{"err":"rigvk_slot","reason":"reservation_exceeded","reserved_ctx":1,"reserved_vram_mb":100,"used_ctx":0,"used_vram_mb":0,"ctx":1,"vram_mb":200}
open st=-3' ] && [ "$o3" = '{"err":"rigvk_slot","reason":"reservation_gone"}
open st=-3' ] && ok gpu:slots:reservation_draws_and_never_waits || bad gpu:slots:reservation_draws_and_never_waits "$(cat "$T/sl.r1" "$T/sl.r2") / $o / $o2 / $o3"
    D=$T/slots_nest; rm -rf "$D"; mkdir -p "$D"; printf 'ctx=8\n' > "$D/config"
    o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot --ctx 8 -- sh -c '
      RV=$1
      $RV --slot --ctx 7 -- sh -c "$RV --slot --ctx 7 -- sh -c \"echo inner_ok; sleep 4\" & sleep 1; $RV --slot --ctx 1 -- true; echo inner_extra=\$?; wait" &
      sleep 2
      $RV --slot --ctx 1 -- sh -c "echo sibling_ok"; $RV --slot --ctx 2 -- true; echo sibling2=$?
      wait' sh "$PWD/$RV" 2>&1)
    [ "$o" = 'inner_ok
{"err":"rigvk_slot","reason":"reservation_exceeded","reserved_ctx":7,"reserved_vram_mb":0,"used_ctx":7,"used_vram_mb":0,"ctx":1,"vram_mb":0}
inner_extra=125
sibling_ok
{"err":"rigvk_slot","reason":"reservation_exceeded","reserved_ctx":8,"reserved_vram_mb":0,"used_ctx":7,"used_vram_mb":0,"ctx":2,"vram_mb":0}
sibling2=125' ] && ok gpu:slots:nested_reservation || bad gpu:slots:nested_reservation "$o"
    D=$T/slots_kill; rm -rf "$D"
    RIGVK_GPU_SLOTS=1 RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 30000 0 0 > "$T/sl.a" 2>&1 & apid=$!
    slot_wait_open "$T/sl.a"
    t0=$(date +%s)
    RIGVK_GPU_SLOTS=1 RIGVK_GPU_SLOT_WAIT_MS=20000 RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 0 0 0 > "$T/sl.b" 2>&1 & bpid=$!
    sleep 1; pre=$(cat "$T/sl.b"); kill -9 $apid; wait $apid 2>/dev/null; wait $bpid; t1=$(date +%s)
    [ -z "$pre" ] && [ "$(head -1 "$T/sl.b")" = "open st=0" ] && [ $((t1 - t0)) -lt 15 ] && ok gpu:slots:killed_holder_frees || bad gpu:slots:killed_holder_frees "$((t1 - t0))s pre=$pre $(cat "$T/sl.b")"
    D=$T/slots_qkill; rm -rf "$D"
    RIGVK_GPU_SLOTS=1 RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 2000 0 0 > "$T/sl.a" 2>&1 & apid=$!
    slot_wait_open "$T/sl.a"
    RIGVK_GPU_SLOTS=1 RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 0 0 0 > "$T/sl.b" 2>&1 & bpid=$!
    sleep 0.5; pre=$(cat "$T/sl.b"); kill -9 $bpid; wait $bpid 2>/dev/null
    o=$(RIGVK_GPU_SLOTS=1 RIGVK_GPU_SLOT_WAIT_MS=20000 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>&1); wait $apid
    [ -z "$pre" ] && [ "$(echo "$o" | head -1)" = "open st=0" ] && [ "$(head -1 "$T/sl.a")" = "open st=0" ] && ok gpu:slots:dead_waiter_skipped || bad gpu:slots:dead_waiter_skipped "pre=$pre $o"
    D=$T/slots_to; rm -rf "$D"
    RIGVK_GPU_SLOTS=1 RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 3000 0 0 > "$T/sl.a" 2>&1 & apid=$!
    slot_wait_open "$T/sl.a"
    o=$(RIGVK_GPU_SLOTS=1 RIGVK_GPU_SLOT_WAIT_MS=300 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err"); wait $apid
    [ "$o" = "open st=-3" ] && grep -qxE '\{"err":"rigvk_slot","reason":"timeout","waited_ms":([3-9][0-9]{2}|[1-9][0-9]{3,}),"pos":1,"blocked":"ctx","ctx":1,"vram_mb":0,"ctx_used":1,"ctx_total":1,"vram_used_mb":0,"vram_total_mb":0\}' "$T/sl.err" && ok gpu:slots:wait_limit || bad gpu:slots:wait_limit "$o $(cat "$T/sl.err")"
    D=$T/slots_mc; rm -rf "$D"; F=$(cd "$T" && pwd)/slots_fake_node; : > "$F"
    sleep 300 7<"$F" & h1=$!; sleep 300 7<"$F" & h2=$!
    RIGVK_GPU_SLOTS=1 RIGVK_GPU_MAX_CLIENTS=2 RIGVK_TEST_CLIENT_NODE="$F" RIGVK_GPU_SLOT_WAIT_MS=20000 RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 0 0 0 > "$T/sl.b" 2>&1 & bpid=$!
    sleep 1.5; pre=$(cat "$T/sl.b"); t0=$(date +%s); kill $h1; wait $h1 2>/dev/null; wait $bpid; t1=$(date +%s)
    [ -z "$pre" ] && [ "$(head -1 "$T/sl.b")" = "open st=0" ] && [ $((t1 - t0)) -lt 30 ] && ok gpu:slots:max_clients_waits_then_admits || bad gpu:slots:max_clients_waits_then_admits "pre=$pre $(cat "$T/sl.b")"
    sleep 300 7<"$F" & h1=$!
    o=$(RIGVK_GPU_SLOTS=1 RIGVK_GPU_MAX_CLIENTS=2 RIGVK_TEST_CLIENT_NODE="$F" RIGVK_GPU_SLOT_WAIT_MS=300 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err")
    kill $h1 $h2; wait $h1 $h2 2>/dev/null
    [ "$o" = "open st=-3" ] && grep -qxE '\{"err":"rigvk_slot","reason":"timeout",'"$TL"',"blocked":"clients","ctx":1,"vram_mb":0,"ctx_used":0,"ctx_total":1,"vram_used_mb":0,"vram_total_mb":0,"clients":2,"max_clients":2\}' "$T/sl.err" && ok gpu:slots:max_clients_line || bad gpu:slots:max_clients_line "$o $(cat "$T/sl.err")"
    RIGVK_GPU_SLOTS=2 RIGVK_GPU_MAX_CLIENTS=1 RIGVK_TEST_CLIENT_NODE="$F" RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 1500 0 0 > "$T/sl.a" 2>&1 & apid=$!
    slot_wait_open "$T/sl.a"
    o=$(RIGVK_GPU_SLOTS=2 RIGVK_GPU_MAX_CLIENTS=1 RIGVK_TEST_CLIENT_NODE="$F" RIGVK_GPU_SLOT_WAIT_MS=300 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err"); wait $apid
    [ "$(head -1 "$T/sl.a")" = "open st=0" ] && [ "$o" = "open st=-3" ] && grep -q '"blocked":"clients".*"ctx_used":1,"ctx_total":2,.*"clients":1,"max_clients":1}' "$T/sl.err" && ok gpu:slots:max_clients_counts_holders || bad gpu:slots:max_clients_counts_holders "$(cat "$T/sl.a") / $o $(cat "$T/sl.err")"
    RN=/dev/nvidia0; [ -e $RN ] || RN=$(ls /dev/dri/renderD* 2>/dev/null | head -1)
    if [ -n "$RN" ]; then
      o=$(RIGVK_GPU_SLOTS=1 RIGVK_GPU_MAX_CLIENTS=100000 RIGVK_GPU_SLOT_WAIT_MS=20000 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>&1)
      sleep 300 7<"$RN" & h1=$!
      o2=$(RIGVK_GPU_SLOTS=1 RIGVK_GPU_MAX_CLIENTS=1 RIGVK_GPU_SLOT_WAIT_MS=0 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>&1); kill $h1; wait $h1 2>/dev/null
      [ "$o" = "open st=0
closed 0" ] && echo "$o2" | grep -qE '"reason":"timeout",.*"blocked":"clients",.*"clients":[1-9][0-9]*,"max_clients":1\}' && ok gpu:slots:max_clients_real_nodes || bad gpu:slots:max_clients_real_nodes "$o / $o2"
    else echo '{"test":"gpu:slots:max_clients_real_nodes","skipped":"no GPU device node"}'; fi
    if [ -x "$T/rigvk_vram" ]; then
      RVF=$T/rigvk_vram; FK="RIGVK_TEST_BUDGET_FAILS=0 RIGVK_TEST_DEVICE_INIT=1"
      D=$T/slots_cap1; rm -rf "$D"; mkdir -p "$D"; printf 'ctx=4\n' > "$D/config"
      t0=$(date +%s); o=$(env $FK RIGVK_TEST_DEVICE_FAILS=-1 RIGVK_VRAM_WAIT_MS=10000 RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RVF 0 0 0 2>"$T/sl.err"); t1=$(date +%s)
      [ "$o" = "open st=-3" ] && [ $((t1 - t0)) -lt 5 ] && grep -qxF '{"err":"rigvk_slot","reason":"capacity","ctx_total":4,"observed":0,"held":1}' "$T/sl.err" && [ "$(wc -l < "$T/sl.err")" = 1 ] && [ ! -e "$D/cap" ] \
        && ok gpu:slotcap:alone_fails_at_once || bad gpu:slotcap:alone_fails_at_once "$o $((t1 - t0))s $(cat "$T/sl.err") cap=$(cat "$D/cap" 2>/dev/null)"
      echo "1 $(cut -d. -f1 /proc/uptime)" > "$D/cap"; o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_CTX=2 RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>"$T/sl.err")
      [ "$o" = "open st=-3" ] && grep -qxF '{"err":"rigvk_slot","reason":"capacity","ctx":2,"ctx_total":4,"observed":1}' "$T/sl.err" && ok gpu:slotcap:cap_refuses_at_admission || bad gpu:slotcap:cap_refuses_at_admission "$o $(cat "$T/sl.err")"
      D=$T/slots_cap2; rm -rf "$D"; mkdir -p "$D"; printf 'ctx=4\n' > "$D/config"
      RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 8000 0 0 > "$T/sl.a" 2>&1 & apid=$!
      slot_wait_open "$T/sl.a"
      env $FK RIGVK_TEST_DEVICE_FAILS=1 RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" "$SH" $RVF 0 0 0 > "$T/sl.b" 2>"$T/sl.berr" & bpid=$!
      sleep 1.5; pre=$(cat "$T/sl.b"); wait $apid; wait $bpid
      [ -z "$pre" ] && [ "$(head -1 "$T/sl.b")" = "open st=0" ] && grep -qxF '{"rigvk_slot_requeued":true,"reason":"capacity","ctx_total":4,"observed":1,"held":2}' "$T/sl.berr" && grep -qxE '1 [0-9]+' "$D/cap" \
        && ok gpu:slotcap:requeue_until_room || bad gpu:slotcap:requeue_until_room "pre=$pre $(cat "$T/sl.b") $(cat "$T/sl.berr")"
      D=$T/slots_cap2b; rm -rf "$D"; mkdir -p "$D"; printf 'ctx=4\ncap_ttl_s=0\n' > "$D/config"
      RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 8000 0 0 > "$T/sl.a" 2>&1 & apid=$!
      slot_wait_open "$T/sl.a"
      t0=$(date +%s); o=$(env $FK RIGVK_TEST_DEVICE_FAILS=-1 RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RVF 0 0 0 2>"$T/sl.err"); t1=$(date +%s)
      kill $apid; wait $apid 2>/dev/null
      [ "$o" = "open st=-3" ] && [ $((t1 - t0)) -lt 5 ] && grep -qxF '{"err":"rigvk_slot","reason":"capacity","ctx_total":4,"observed":1,"held":2}' "$T/sl.err" && [ "$(wc -l < "$T/sl.err")" = 1 ] && [ ! -e "$D/cap" ] \
        && ok gpu:slotcap:learning_off_never_loops || bad gpu:slotcap:learning_off_never_loops "$o $((t1 - t0))s $(cat "$T/sl.err")"
      D=$T/slots_cap3; rm -rf "$D"; mkdir -p "$D"; printf 'ctx=4\ncap_ttl_s=2\n' > "$D/config"
      RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" "$SH" $RV 8000 0 0 > "$T/sl.a" 2>&1 & apid=$!
      slot_wait_open "$T/sl.a"; echo "1 $(cut -d. -f1 /proc/uptime)" > "$D/cap"
      t0=$(date +%s%N); o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" timeout 60 "$SH" $RV 0 0 0 2>&1); t1=$(date +%s%N); a=$(cat "$T/sl.a")
      kill $apid; wait $apid 2>/dev/null
      [ "$a" = "open st=0" ] && [ "$(echo "$o" | head -1)" = "open st=0" ] && [ $(( (t1 - t0) / 1000000 )) -ge 800 ] && ok gpu:slotcap:cap_decays || bad gpu:slotcap:cap_decays "$a / $o $(( (t1 - t0) / 1000000 ))ms"
      D=$T/slots_cap4; rm -rf "$D"; mkdir -p "$D"; printf 'ctx=3\n' > "$D/config"
      RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot --ctx 3 -- sleep 30 & hpid=$!
      slot_wait_file "$D/ticket"; sleep 0.3
      RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot --ctx 3 -- true 2>"$T/sl.err" & wpid=$!
      sleep 0.5; printf 'ctx=\n' > "$D/config"; sleep 1.5; kill -0 $wpid 2>/dev/null; alive=$?
      printf 'ctx=2\n' > "$D/config"; t0=$(date +%s); wait $wpid; c=$?; t1=$(date +%s)
      [ "$alive" = 0 ] && [ "$c" = 125 ] && [ $((t1 - t0)) -lt 4 ] && grep -qxF '{"err":"rigvk_slot","reason":"too_big","ctx":3,"vram_mb":0,"ctx_total":2,"vram_total_mb":6144}' "$T/sl.err" && ok gpu:slotcap:queued_too_big_fails || bad gpu:slotcap:queued_too_big_fails "$c $((t1 - t0))s $(cat "$T/sl.err")"
      printf 'ctx=4\n' > "$D/config"
      RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot --ctx 2 -- true 2>"$T/sl.err" & wpid=$!
      sleep 0.5; echo "1 $(cut -d. -f1 /proc/uptime)" > "$D/cap"; t0=$(date +%s); wait $wpid; c=$?; t1=$(date +%s)
      kill $hpid; wait $hpid 2>/dev/null
      [ "$c" = 125 ] && [ $((t1 - t0)) -lt 4 ] && grep -qxF '{"err":"rigvk_slot","reason":"capacity","ctx":2,"ctx_total":4,"observed":1}' "$T/sl.err" && ok gpu:slotcap:queued_over_cap_fails || bad gpu:slotcap:queued_over_cap_fails "$c $((t1 - t0))s $(cat "$T/sl.err")"
      D=$T/slots_cap5; rm -rf "$D"; mkdir -p "$D"; printf 'ctx=4\n' > "$D/config"
      t0=$(date +%s); o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot --ctx 2 -- env $FK RIGVK_TEST_DEVICE_FAILS=-1 RIGVK_VRAM_WAIT_MS=10000 timeout 60 "$SH" $RVF 0 0 0 2>"$T/sl.err"); t1=$(date +%s)
      [ "$o" = "open st=-3" ] && [ $((t1 - t0)) -lt 5 ] && grep -qxF '{"err":"rigvk_slot","reason":"capacity","ctx_total":4,"observed":0,"held":2}' "$T/sl.err" && [ ! -e "$D/cap" ] \
        && ok gpu:slotcap:reservation_fails_at_once || bad gpu:slotcap:reservation_fails_at_once "$o $((t1 - t0))s $(cat "$T/sl.err")"
      rm -f "$D/cap"
      o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot --ctx 3 -- sh -c '"$1" "$2" 6000 0 0 > "$4" 2>&1 & b=$!
        for _ in $(seq 300); do grep -q "open st=" "$4" && break; sleep 0.1; done
        env RIGVK_TEST_BUDGET_FAILS=0 RIGVK_TEST_DEVICE_INIT=1 RIGVK_TEST_DEVICE_FAILS=-1 timeout 60 "$1" "$3" 0 0 0; kill $b; wait $b 2>/dev/null' sh "$SH" "$RV" "$RVF" "$T/sl.c" 2>"$T/sl.err")
      [ "$(head -1 "$T/sl.c")" = "open st=0" ] && [ "$(echo "$o" | head -1)" = "open st=-3" ] && grep -qxF '{"err":"rigvk_slot","reason":"capacity","ctx_total":4,"observed":1,"held":3}' "$T/sl.err" && grep -qxE '1 [0-9]+' "$D/cap" \
        && ok gpu:slotcap:reservation_counts_live_siblings || bad gpu:slotcap:reservation_counts_live_siblings "$o $(cat "$T/sl.c") $(cat "$T/sl.err")"
      rm -f "$D/cap"
      t0=$(date +%s); o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot --ctx 2 -- env RIGVK_TEST_DEVICE_FAILS=-1 RIGVK_VRAM_WAIT_MS=10000 timeout 60 "$SH" $RVF 0 0 0 2>"$T/sl.err"); t1=$(date +%s)
      [ "$o" = "open st=-3" ] && [ $((t1 - t0)) -lt 5 ] && grep -qE '^\{"err":"vk","call":"vkCreateDevice\(pd, &dci, 0, &dev\)","result":-2,.*"waited_ms":0,"reason":"vram","attempts":1\}$' "$T/sl.err" && [ ! -e "$D/cap" ] \
        && ok gpu:slotcap:reservation_no_device_retry || bad gpu:slotcap:reservation_no_device_retry "$o $((t1 - t0))s $(cat "$T/sl.err")"
      o=$(RIGVK_GPU_SLOTS=machine RIGVK_GPU_SLOT_DIR="$D" $RV --slot --ctx 2 -- env RIGVK_TEST_DEVICE_FAILS=2 RIGVK_DEVICE_RETRIES=5 RIGVK_VRAM_WAIT_MS=10000 timeout 60 "$SH" $RVF 0 0 0 2>"$T/sl.err")
      [ "$(echo "$o" | head -1)" = "open st=0" ] && ok gpu:slotcap:reservation_explicit_retries || bad gpu:slotcap:reservation_explicit_retries "$o $(cat "$T/sl.err")"
    else echo '{"test":"gpu:slotcap","skipped":"no rigvk_vram"}'; fi
    "$SH" $RV 2000 0 0 > "$T/sl.a" 2>&1 & apid=$!
    slot_wait_open "$T/sl.a"; hp=$(pgrep -P $apid -x rigvk | head -1); nocx=""
    for f in /proc/$hp/fdinfo/*; do n=${f##*/}; [ "$n" -le 2 ] && continue; fl=$(awk '/^flags/{print $2}' "$f" 2>/dev/null); [ -n "$fl" ] && [ $((8#$fl & 8#2000000)) = 0 ] && nocx="$nocx $n:$(readlink /proc/$hp/fd/$n)"; done
    wait $apid
    [ -n "$hp" ] && [ -z "$nocx" ] && ok gpu:helper:all_fds_cloexec || bad gpu:helper:all_fds_cloexec "helper=$hp without cloexec:$nocx"
    for v in $SLV; do eval "[ -z \"\$sl_set_$v\" ] || export $v=\"\$sl_val_$v\""; done
  else bad gpu:slots:build failed; fi
  if cc -std=gnu11 -O2 -pthread tools/rigvk.c tests/gpu/driver_crash.c -Wl,--wrap=vkCreateComputePipelines -lvulkan -o "$T/rigvk_crash" && $R tests/gpu/driver_crash.rig -o "$T/driver_crash"; then
    o=$( (ulimit -c 0; RIGVK_PIPELINE_CACHE=off RIGVK_TEST_CRASH=1 timeout 30 "$T/driver_crash" "$T/rigvk_crash") 2>"$T/crash.err")
    [ "$o" = status=-8 ] && grep -qxF '{"err":"rigvk_driver_crash","signal":11,"entry":"crashme"}' "$T/crash.err" && ok gpu:driver_crash:reported || bad gpu:driver_crash:reported "$o $(cat "$T/crash.err")"
    o=$( (ulimit -c 0; RIGVK_PIPELINE_CACHE=off RIGVK_TEST_CRASH=crashme2 timeout 30 "$T/driver_crash" "$T/rigvk_crash" all) 2>"$T/crash.err")
    [ "$o" = status=-8 ] && grep -qxF '{"err":"rigvk_driver_crash","signal":11,"entry":"crashme2"}' "$T/crash.err" && ok gpu:driver_crash:prepare_all || bad gpu:driver_crash:prepare_all "$o $(cat "$T/crash.err")"
    o=$( (ulimit -c 0; RIGVK_PIPELINE_CACHE=off RIGVK_TEST_CRASH=1 RIGVK_TEST_CRASH_THREAD=1 timeout 30 "$T/driver_crash" "$T/rigvk_crash") 2>"$T/crash.err")
    [ "$o" = status=-8 ] && grep -qxF '{"err":"rigvk_driver_crash","signal":11,"entry":"crashme"}' "$T/crash.err" && ok gpu:driver_crash:driver_thread || bad gpu:driver_crash:driver_thread "$o $(cat "$T/crash.err")"
    o=$(RIGVK_PIPELINE_CACHE=off timeout 30 "$T/driver_crash" "$T/rigvk_crash" all 2>&1)
    [ "$o" = status=0 ] && ok gpu:driver_crash:no_crash_normal || bad gpu:driver_crash:no_crash_normal "$o"
    o=$(RIGVK_PIPELINE_CACHE=off RIGVK_COMPILE_MAX_S=1 RIGVK_TEST_COMPILE_SLEEP_MS=3000 timeout 30 "$T/driver_crash" "$T/rigvk_crash" 2>"$T/crash.err")
    [ "$o" = status=-9 ] && grep -qxE '\{"err":"rigvk_compile_limit","limit":"time","max_s":1,"elapsed_ms":1[0-9]{3},"entry":"crashme"\}' "$T/crash.err" && ok gpu:compile_limit:time || bad gpu:compile_limit:time "$o $(cat "$T/crash.err")"
    o=$(RIGVK_PIPELINE_CACHE=off RIGVK_COMPILE_MAX_MB=256 RIGVK_TEST_COMPILE_ALLOC_MB=512 timeout 30 "$T/driver_crash" "$T/rigvk_crash" 2>"$T/crash.err")
    [ "$o" = status=-9 ] && grep -qxE '\{"err":"rigvk_compile_limit","limit":"memory","max_mb":256,"rss_anon_mb":(25[7-9]|2[6-9][0-9]|[3-9][0-9]{2}),"entry":"crashme"\}' "$T/crash.err" && ok gpu:compile_limit:memory || bad gpu:compile_limit:memory "$o $(cat "$T/crash.err")"
    o=$(RIGVK_PIPELINE_CACHE=off RIGVK_COMPILE_MAX_MB=256 RIGVK_COMPILE_MAX_S=5 RIGVK_TEST_COMPILE_SLEEP_MS=300 timeout 30 "$T/driver_crash" "$T/rigvk_crash" all 2>&1)
    [ "$o" = status=0 ] && ok gpu:compile_limit:under || bad gpu:compile_limit:under "$o"
  else bad gpu:driver_crash:build failed; fi
  if cc tools/rigvk.c tests/gpu/texture_oom.c -Wl,--wrap=vkCreateImageView -lvulkan -o "$T/rigvk_texture_oom" &&
     $R tests/gpu/texture_oom.rig -o "$T/texture_oom" && (unset RIGVK_VRAM_WAIT_MS; timeout 15 "$T/texture_oom" "$T/rigvk_texture_oom"); then ok gpu:texture_oom
  else bad gpu:texture_oom failed; fi
  mkdir -p "$T/export"
  if cc -O1 tests/gpu/dmabuf_check.c -lvulkan -o "$T/dmabuf_check" && timeout 120 "$T/gpu_e2e_export" "$T/dmabuf_check" "$T/export" >"$T/export.out" && [ ! -s "$T/export.out" ]; then
    want=0; vi=$VI
    for e in VK_EXT_image_drm_format_modifier VK_EXT_external_memory_dma_buf VK_KHR_external_memory_fd VK_EXT_queue_family_foreign; do echo "$vi" | grep -q "$e" || want=x; done
    [ "$want" = 0 ] && want=6 || want=0
    n=$(ls "$T/export" | grep -c '\.txt$'); [ "$n" = "$want" ] && ok "gpu:e2e_export:dmabuf_import:$n" || bad gpu:e2e_export:dmabuf_import "$n manifests, want $want"
  else bad gpu:e2e_export:dmabuf_import failed; fi
  P="$T/pcache"; rm -rf "$P" "$T/pcache.err"
  pcrun() { RIGVK_PIPELINE_CACHE="$P" timeout 60 "$T/gpu_e2e_pcache" 2>>"$T/pcache.err"; }
  c0=$(pcrun); w0=$(pcrun); h0=${c0#* }
  case "$c0" in "pcache=2 hash="*) ok gpu:pcache:cold ;; *) bad gpu:pcache:cold "$c0" ;; esac
  [ "$w0" = "pcache=1 $h0" ] && ok gpu:pcache:warm_identical || bad gpu:pcache:warm_identical "$c0 / $w0"
  f=$(ls "$P"/rigvk-*.pc 2>/dev/null)
  [ -n "$f" ] && [ "$(ls "$P" | grep -c '\.pc$')" = 1 ] && [ "$(stat -c %s "$f")" -gt 4096 ] && ok gpu:pcache:one_file || bad gpu:pcache:one_file "$(ls -l "$P")"
  touch -d '9 days ago' "$P/rigvk-0000000000000000.pc" "$P/rigvk-0000000000000000.pc.lock"; touch -d '2 hours ago' "$f.1.1.tmp"
  for m in garbage truncate flip vendor key; do
    python3 tools/pcache_edit.py "$f" $m; r1=$(pcrun); r2=$(pcrun)
    [ "$r1" = "pcache=3 $h0" ] && [ "$r2" = "pcache=1 $h0" ] && ok "gpu:pcache:reject_$m" || bad "gpu:pcache:reject_$m" "$r1 / $r2"
  done
  [ "$(ls "$P" | grep -c '^rigvk-0000000000000000\|\.tmp$')" = 0 ] && [ -e "$f.lock" ] && ok gpu:pcache:prune || bad gpu:pcache:prune "$(ls "$P")"
  rm -rf "$P"
  pcp=""; for i in 1 2 3 4; do pcrun >"$T/pcache_par$i" & pcp="$pcp $!"; done; wait $pcp
  par=0; for i in 1 2 3 4; do case "$(cat "$T/pcache_par$i")" in "pcache=1 $h0"|"pcache=2 $h0") ;; *) par=1 ;; esac; done
  [ "$par" = 0 ] && [ "$(pcrun)" = "pcache=1 $h0" ] && [ "$(ls "$P" | grep -c '\.pc$')" = 1 ] && [ -z "$(ls "$P" | grep '\.tmp$')" ] && ok gpu:pcache:parallel_helpers || bad gpu:pcache:parallel_helpers "$(cat "$T"/pcache_par*) $(ls "$P")"
  rm -rf "$P"; P=off; r=$(pcrun); P="$T/pcache"
  [ "$r" = "pcache=0 $h0" ] && [ ! -e "$T/pcache" ] && ok gpu:pcache:off || bad gpu:pcache:off "$r"
  [ ! -s "$T/pcache.err" ] && ok gpu:pcache:quiet || bad gpu:pcache:quiet "$(head -3 "$T/pcache.err")"
  if ls /dev/dri/renderD* >/dev/null 2>&1; then
    echo "$VI" | grep -q VK_KHR_external_semaphore_fd && sw="mode=1" || sw="mode=2"
    s1=$(timeout 60 "$T/gpu_e2e_signal" 2>/dev/null); c1=$?
    s2=$(RIGVK_SYNC_CPU=1 timeout 60 "$T/gpu_e2e_signal" 2>/dev/null); c2=$?
    [ "$c1:$s1" = "0:$sw" ] && ok "gpu:signal:$sw" || bad gpu:signal "exit $c1 out $s1 want $sw"
    [ "$c2:$s2" = "0:mode=2" ] && ok gpu:signal:cpu_fallback || bad gpu:signal:cpu_fallback "exit $c2 out $s2"
    s3=$(timeout 60 "$T/gpu_e2e_signal" copy 2>/dev/null); c3=$?
    [ "$c3:$s3" = "0:mode=2" ] && ok gpu:signal:copy_mode || bad gpu:signal:copy_mode "exit $c3 out $s3"
  else echo '{"test":"gpu:signal","skipped":"no render node"}'; fi
  cw='{"err":"rigvk_invalid_step"}
{"gpu_contract":"check","fn":"chk","check":0,"gid":[5,0,0],"a":5,"b":5,"failures":1}'
  cl='{"err":"rigvk_chain","reason":"cpu_signal"}'
  ls /dev/dri/renderD* >/dev/null 2>&1 && rn=1 || rn=0
  for cm in default cpu; do
    if [ $cm = cpu ]; then co=$(RIGVK_SYNC_CPU=1 timeout 120 "$T/gpu_e2e_chain" 2>"$T/chain.err"); cc=$?; else co=$(timeout 120 "$T/gpu_e2e_chain" 2>"$T/chain.err"); cc=$?; fi
    ce=$(cat "$T/chain.err"); [ "$co" = mode=2 ] && cx="$cw
$cl" || cx=$cw
    case "$rn:$cm:$co" in 1:default:mode=1|1:default:mode=2|1:cpu:mode=2|0:*:mode=0) mo=1 ;; *) mo=0 ;; esac
    [ "$cc:$ce" = "0:$cx" ] && [ $mo = 1 ] && ok "gpu:chain:$cm:$co" || bad "gpu:chain:$cm" "exit $cc out $co err $(echo "$ce" | head -c 300)"
  done
  ce=$(timeout 60 "$T/gpu_e2e_chain" copy 2>&1 >/dev/null); cc=$?
  [ "$cc:$ce" = '0:{"err":"rigvk_chain","reason":"copy_mode"}' ] && ok gpu:chain:copy_mode_refused || bad gpu:chain:copy_mode_refused "exit $cc err $(echo "$ce" | head -c 300)"
  for seed in 11 22 33 44 55 66 77 88 99; do
    python3 tools/kcfgfuzz.py $seed 12 $([ $((seed % 2)) = 0 ] && echo mixed) > "$T/kcfg$seed.rig"
    if $R "$T/kcfg$seed.rig" -o "$T/kcfg$seed" --spirv "$T/kcfg$seed.spv" 2>"$T/kcfg$seed.err" && spirv-val --target-env vulkan1.2 "$T/kcfg$seed.spv" 2>>"$T/kcfg$seed.err" && timeout 60 "$T/kcfg$seed" >/dev/null 2>>"$T/kcfg$seed.err"; then ok "gpu:kcfgfuzz:seed$seed"
    else bad "gpu:kcfgfuzz:seed$seed" "$(head -c 300 "$T/kcfg$seed.err")"; fi
  done
  $R tests/gpu/lifecycle.rig -o "$T/gpu_lifecycle" && timeout 30 python3 tests/gpu/lifecycle.py "$T" && ok gpu:lifecycle || bad gpu:lifecycle failed
  . tests/gpu/video.sh
elif [ -n "$tier_failed" ]; then echo '{"test":"gpu:e2e","skipped":"no machine-queue reservation (gpu:tier failed)"}'
elif [ "$gpu_hw" = 1 ] && [ -f /usr/include/vulkan/vulkan.h ] && command -v vulkaninfo >/dev/null; then
  [ -z "$VI" ] && bad gpu:tier "GPU present but vulkaninfo failed for 60 s" || bad gpu:tier "make build/rigvk failed"
else echo '{"test":"gpu:e2e","skipped":"no vulkan headers/vulkaninfo/device"}'; fi
if [ -n "$gpu_res" ]; then kill -TERM $gpu_res; wait $gpu_res 2>/dev/null; trap - EXIT INT TERM HUP; unset RIGVK_GPU_SLOT_RESERVATION; fi
err not_in_kernel
err bad_literal_i32 bad_literal
err bad_literal_i32_neg bad_literal
err bad_literal_i32_wide bad_literal
err type_mismatch_i32 type_mismatch
err not_in_kernel_call not_in_kernel
out=$($R tests/err/not_in_kernel_call.rig -o "$T/nikc" 2>&1)
echo "$out" | grep -q '"line":3,"expected":"kernel-legal op (fn spl is called from a kernel[^"]*","got":"splat.f32x8"' && ok err:not_in_kernel_call:names || bad err:not_in_kernel_call:names "$out"
err kernel_recursion
err call_kernel_in_kernel call_sig
err undef_fn_kernel undef_fn
err undef_fn_math undef_fn
err kernel_only_helper kernel_only
err call_sig_kernel_helper call_sig
err kernel_sig
err kernel_sig_vec4 kernel_sig
err bad_lane bad_literal
err bad_swizzle bad_literal
err bad_shuffle bad_literal
err vec4_type type_mismatch
err kernel_sig_i32x4 kernel_sig
err f64x4_kernel_op not_in_kernel
err f64x4_kernel_vec4 not_in_kernel
err f64x4_kernel_sig kernel_sig
err f64x4_kernel_helper not_in_kernel
err f64x4_lane bad_literal
err f64x4_kernel_elem_ptr not_in_kernel
err shift_i32x4 bad_literal
err redefined_const
err undef_const
err const_cycle
err const_overflow
err const_overflow_i32 const_overflow
err const_overflow_shl const_overflow
err const_overflow_f32 const_overflow
err bad_op_type_const bad_op_type
err type_mismatch_const type_mismatch
err syntax_const syntax
err undef_fn_kcpu undef_fn
err undef_fn_cpud undef_fn
err call_sig_kernel_cpu call_sig
err not_in_kernel_cpud not_in_kernel
err kernel_cfg
err call_sig_kernel call_sig

LEGACY_INT_SSE='\s(pand|pandn|por|pxor|paddb|paddd|psubb|psubd|pmulld|pcmpeqb|pcmpeqd|pcmpgtb|pcmpgtd|pmovmskb|movdqa|movdqu|pbroadcastb|pbroadcastd|pminsd|pmaxsd|pminub|pmaxub|pslld|psrld|psrad)\s'
run vecint 61
ops vecint 'vpaddb +ymm[0-9]+,ymm[0-9]+,YMMWORD PTR \[r[a-z0-9]+\+0x1\]' 'vpsubb +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' 'vpcmpeqb +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' \
  'vpcmpgtb +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' 'vpmovmskb +[a-z0-9]+,ymm[0-9]+' 'vpbroadcastb +ymm[0-9]+,BYTE PTR \[rip\+0x' 'vpbroadcastd +ymm[0-9]+,DWORD PTR \[rip\+0x' \
  'vpmulld +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' 'vpaddd +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' 'vpsubd +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' 'vpcmpeqd +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' \
  'vpcmpgtd +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' 'vpand +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' 'vpor +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' 'vpxor +ymm[0-9]+,ymm[0-9]+,ymm[0-9]+' \
  'vmovdqa +ymm[0-9]+,YMMWORD PTR \[r[a-z0-9]+\]' 'vmovdqa +YMMWORD PTR \[r[a-z0-9]+\+0x40\],ymm[0-9]+' 'vmovdqu +YMMWORD PTR \[r[a-z0-9]+\+0x41\],ymm[0-9]+' \
  'vmovdqu +YMMWORD PTR \[r[a-z0-9]+\+0x20\],ymm[0-9]+' 'popcnt +r[a-z0-9]+,r[a-z0-9]+' 'tzcnt +r[a-z0-9]+,r[a-z0-9]+' 'lzcnt +r[a-z0-9]+,r[a-z0-9]+' \
  'cmovne +r[a-z0-9]+,r[a-z0-9]+'
nops vecint "$LEGACY_INT_SSE"
run vecint2 164
ops vecint2 'vmovd +xmm[0-9]+,edi' 'vmovd +xmm[0-9]+,r[0-9]+d' 'vpbroadcastb +ymm[0-9]+,xmm[0-9]+' 'vpbroadcastd +ymm[0-9]+,xmm[0-9]+' \
  'vpmulld +ymm0,ymm0,ymm1' 'vpaddb +ymm0,ymm0,ymm1' 'vmovdqa +ymm1[2-4],YMMWORD PTR \[r[a-z0-9]+\]' 'vmovaps +ymm0,ymm1[2-4]' \
  'vmovups +YMMWORD PTR \[rsp\+0x[0-9a-f]+\],ymm12' 'vmovups +ymm12,YMMWORD PTR \[rsp\+0x[0-9a-f]+\]' 'vpsubb +ymm[0-9]+,ymm1[2-4],ymm1[2-4]' \
  'vpcmpgtb +ymm[0-9]+,ymm[0-9]+,ymm1[2-4]' 'vpcmpeqd +ymm[0-9]+,ymm[0-9]+,YMMWORD PTR \[r[a-z0-9]+\+0x80\]' 'vmovdqu +ymm[0-9]+,YMMWORD PTR \[r[a-z0-9]+\+0x3\]' \
  'vmovaps +ymm15,ymm1[2-4]' 'vmovaps +ymm1[2-4],ymm15' 'cmove +r[a-z0-9]+,r[a-z0-9]+' 'cmovne +r[a-z0-9]+,r[a-z0-9]+' 'tzcnt' 'lzcnt' 'popcnt'
nops vecint2 "$LEGACY_INT_SSE"
$R tests/rig/vecint2.rig -o "$T/vecint2_r0" --regs 0 && "$T/vecint2_r0"; [ $? = 164 ] && ok vecint2:regs0:exit || bad vecint2:regs0:exit "$?"
d=$(dis "$T/vecint2_r0")
for want in 'vmovups +YMMWORD PTR \[rsp(\+0x[0-9a-f]+)?\],ymm15' 'vmovups +ymm15,YMMWORD PTR \[rsp' 'vpaddb +ymm15,ymm15,YMMWORD PTR \[rsp' 'vpbroadcastb +ymm15,BYTE PTR \[rsp' \
  'vpmovmskb +r11d,ymm15' 'popcnt +r11,QWORD PTR \[rsp' 'cmovne +r11,QWORD PTR \[rsp' 'push +QWORD PTR \[rsp'; do
  echo "$d" | grep -qE "$want" && ok "vecint2:regs0:op:$want" || bad "vecint2:regs0:op:$want" missing
done
run vecunroll 20
[ "$(dis "$T/vecunroll" | grep -cE 'vpaddb')" -ge 5 ] && ok vecunroll:unroll_inline || bad vecunroll:unroll_inline "unrolled u8x32 reduce missing"
nops vecunroll "$LEGACY_INT_SSE"
for regs in 99 0 2; do
  $R tests/rig/argsmain.rig -o "$T/argsmain" --regs $regs && env -i RIGTEST=1 "$T/argsmain" hello world; c=$?
  [ "$c" = 135 ] && ok argsmain:env:regs$regs || bad argsmain:env:regs$regs "exit $c"
  env -i "$T/argsmain" hi; c=$?
  [ "$c" = 22 ] && ok argsmain:noenv:regs$regs || bad argsmain:noenv:regs$regs "exit $c"
done
ops argsmain 'mov +rdi,QWORD PTR \[rsp\]' 'lea +rsi,\[rsp\+0x8\]' 'lea +rdx,\[rsi\+rdi\*8\+0x8\]' 'cmovne +r[a-z0-9]+,r[a-z0-9]+'
$R tests/rig/argsmain.rig --map | grep -q '"name":"main","params":\["i64","ptr","ptr"\],"ret":"i64"' && ok map:argsmain || bad map:argsmain "$($R tests/rig/argsmain.rig --map)"
err bad_op_type_vec bad_op_type
err vec_literal bad_literal
err main_sig
err not_in_kernel_popcnt not_in_kernel
err not_in_kernel_bswap not_in_kernel
run bswap 0
ops bswap '48 0f c8 +\sbswap +rax' '49 0f c8 +\sbswap +r8' '48 0f 38 f0 04 f7 +\smovbe +rax,QWORD PTR \[rdi\+rsi\*8\]' '4c 0f 38 f0 13 +\smovbe +r10,QWORD PTR \[rbx\]'
[ "$(dis "$T/bswap" | grep -cE '\s(bswap|movbe) ')" = 4 ] && ok bswap:const_folded || bad bswap:const_folded "$(dis "$T/bswap" | grep -cE '\s(bswap|movbe) ')"
$R tests/rig/bswap.rig -o "$T/bswap_r0" --regs 0 && "$T/bswap_r0"; [ $? = 0 ] && ok bswap:regs0:exit || bad bswap:regs0:exit "$?"
dis "$T/bswap_r0" | grep -qE '4c 0f 38 f0 1c 24 +\smovbe +r11,QWORD PTR \[rsp\]' && ok bswap:regs0:movbe_slot || bad bswap:regs0:movbe_slot missing
run mem16 16 'hi!'
ops mem16 'movzx +eax,WORD PTR \[rdi\+rsi\*1\]' 'movzx +r[0-9]+d,WORD PTR \[r[a-z0-9]+(\+0x2)?\]' 'mov +WORD PTR \[rdi\],si' '66 c7 [0-9a-f ]+\smov +WORD PTR \[r[a-z0-9]+\+0x2\],0x2345'
$R tests/rig/mem16.rig -o "$T/mem16_r0" --regs 0 2>/dev/null; d=$(dis "$T/mem16_r0")
echo "$d" | grep -qE '66 41 89 03 +\smov +WORD PTR \[r11\],ax' && ok mem16:regs0:store16_spilled || bad mem16:regs0:store16_spilled missing
echo "$d" | grep -qE 'push +ax' && bad mem16:regs0:no_push16 present || ok mem16:regs0:no_push16
err bad_escape bad_literal
err not_in_kernel_store8 not_in_kernel
err spec_outside_kernel kernel_only
err spec_id_range bad_literal
err spec_default_mismatch bad_literal
err spec_default_not_literal bad_literal

Y='ymm[0-9]+'
run vecfp 7 "$(python3 tools/vecref.py vecfp)"
ops vecfp "vminps +$Y,$Y,$Y" "vmaxps +$Y,$Y,$Y" "vandps +$Y,$Y,$Y" "vorps +$Y,$Y,$Y" "vxorps +$Y,$Y,$Y" "vandnps +$Y,$Y,$Y" \
  "c2 [0-9a-f]{2} 00 +\svcmpeqps +$Y,$Y,$Y" "c2 [0-9a-f]{2} 11 +\svcmplt_oqps +$Y,$Y,$Y" "c2 [0-9a-f]{2} 12 +\svcmple_oqps +$Y,$Y,$Y" \
  "c2 [0-9a-f]{2} 1e +\svcmpgt_oqps +$Y,$Y,$Y" "c2 [0-9a-f]{2} 1d +\svcmpge_oqps +$Y,$Y,$Y" "vsqrtps +$Y," "vroundps +$Y,$Y,0x9" \
  "vcvttps2dq +$Y,$Y" "vcvtdq2ps +$Y,$Y" "vblendvps +$Y,$Y,$Y,$Y" "vminps +$Y,$Y,YMMWORD PTR \[r[a-z0-9]+\]" \
  "vcmple_oqps +$Y,$Y,YMMWORD PTR \[r[a-z0-9]+(\+0x0)?\]" "vandnps +$Y,$Y,YMMWORD PTR \[r[a-z0-9]+(\+0x0)?\]"
nops vecfp "$LEGACY_INT_SSE"
$R tests/rig/vecfp.rig -o "$T/vecfp_r0" --regs 0 && d=$(dis "$T/vecfp_r0")
for want in 'vminps +ymm15,ymm15,YMMWORD PTR \[rsp\+0x[0-9a-f]+\]' 'vcmplt_oqps +ymm15,ymm15,YMMWORD PTR \[rsp' 'vandnps +ymm15,ymm15,YMMWORD PTR \[rsp' \
  'vsqrtps +ymm15,YMMWORD PTR \[rsp' 'vroundps +ymm15,YMMWORD PTR \[rsp\+0x[0-9a-f]+\],0x9' 'vcvttps2dq +ymm15,YMMWORD PTR \[rsp' 'vcvtdq2ps +ymm15,YMMWORD PTR \[rsp' \
  'vblendvps +ymm15,ymm0,YMMWORD PTR \[rsp\+0x[0-9a-f]+\],ymm1'; do
  echo "$d" | grep -qE "$want" && ok "vecfp:regs0:op:$want" || bad "vecfp:regs0:op:$want" missing
done
run f64x4 0 "$(python3 tools/vecref.py f64x4)"
ops f64x4 "vaddpd +$Y,$Y,$Y" "vsubpd +$Y,$Y,$Y" "vmulpd +$Y,$Y,$Y" "vdivpd +$Y,$Y,$Y" "vminpd +$Y,$Y,$Y" "vmaxpd +$Y,$Y,$Y" "vfmadd2[13]{2}pd +$Y,$Y,$Y" \
  "vpsllq +$Y,$Y,0x1" "vpsrlq +$Y,$Y,0x1" "vbroadcastsd +$Y,xmm[0-9]+" "vbroadcastsd +$Y,QWORD PTR \[rip" "vblendpd +$Y,$Y,$Y,0x[1248]" \
  "vextractf128 +xmm[0-9]+,$Y,0x1" "vpermilpd +xmm[0-9]+,xmm[0-9]+,0x1" "vmovaps +$Y,YMMWORD PTR \[r" "vmovups +YMMWORD PTR \[r[a-z0-9]+\+0x8\],$Y" "vmovups +$Y,YMMWORD PTR \[r[a-z0-9]+\+0x8\]"
nops f64x4 '\s(add|sub|mul|div|min|max)pd\s' "$LEGACY_INT_SSE" '\s(add|sub|mul|div|min|max)pd +ymm[0-9]+,ymm[0-9]+,YMMWORD PTR \[(r[a-rt-z0-9]|rs[^p])'
$R tests/rig/f64x4.rig -o "$T/f64x4_r0" --regs 0 && d=$(dis "$T/f64x4_r0")
for want in 'vaddpd +ymm15,ymm15,YMMWORD PTR \[rsp' 'vdivpd +ymm15,ymm15,YMMWORD PTR \[rsp' 'vfmadd231pd +ymm15,ymm[0-9]+,YMMWORD PTR \[rsp' 'vbroadcastsd +ymm15,QWORD PTR \[rsp' 'vblendpd +ymm[0-9]+,ymm[0-9]+,ymm15,0x[1248]'; do
  echo "$d" | grep -qE "$want" && ok "f64x4:regs0:op:$want" || bad "f64x4:regs0:op:$want" missing
done
run f64x4_misalign 139
run f64x4_misalign_store 139
run vecshift 9 "$(python3 tools/vecref.py vecshift)"
ops vecshift "vpslld +$Y,$Y,0x0\$" "vpslld +$Y,$Y,0x1f" "vpslld +$Y,$Y,0x20" "vpslld +$Y,$Y,0x21" "vpslld +$Y,$Y,0xff" "vpsrld +$Y,$Y,0x0\$" "vpsrld +$Y,$Y,0x1f" \
  "vpsrld +$Y,$Y,0x20" "vpsrld +$Y,$Y,0x21" "vpsrad +$Y,$Y,0x0\$" "vpsrad +$Y,$Y,0x1f" "vpsrad +$Y,$Y,0x20" "vpsrad +$Y,$Y,0x21" "vpsrad +$Y,$Y,0x4\$" "vpsrad +$Y,$Y,0xff" \
  "vpsllvd +$Y,$Y,$Y" "vpsrlvd +$Y,$Y,$Y" "vpsravd +$Y,$Y,$Y" "vpminsd +$Y,$Y,$Y" "vpmaxsd +$Y,$Y,$Y" "vpandn +$Y,$Y,$Y" "vpminub +$Y,$Y," "vpmaxub +$Y,$Y," \
  "vpsllvd +$Y,$Y,YMMWORD PTR \[r[a-z0-9]+\]" "vpminsd +$Y,$Y,YMMWORD PTR \[r[a-z0-9]+(\+0x0)?\]" "vpmaxub +$Y,$Y,YMMWORD PTR \[r[a-z0-9]+(\+0x0)?\]"
nops vecshift "$LEGACY_INT_SSE"
$R tests/rig/vecshift.rig -o "$T/vecshift_r0" --regs 0 && d=$(dis "$T/vecshift_r0")
for want in 'vpslld +ymm15,ymm15,0x21' 'vpsrad +ymm15,ymm15,0xff' 'vpsllvd +ymm15,ymm15,YMMWORD PTR \[rsp' 'vpsravd +ymm15,ymm15,YMMWORD PTR \[rsp' \
  'vpminsd +ymm15,ymm15,YMMWORD PTR \[rsp' 'vpminub +ymm15,ymm15,YMMWORD PTR \[rsp' 'vpandn +ymm15,ymm15,YMMWORD PTR \[rsp'; do
  echo "$d" | grep -qE "$want" && ok "vecshift:regs0:op:$want" || bad "vecshift:regs0:op:$want" missing
done
echo "$d" | grep -qE 'vps(ll|rl|ra)d +ymm[0-9]+,(\(bad\)|YMMWORD)' && bad vecshift:regs0:imm_shift_reg_only "memory form" || ok vecshift:regs0:imm_shift_reg_only
run i32 3 "$(python3 tools/vecref.py i32)"
ops i32 '89 3b +\smov +DWORD PTR \[rbx\],edi' 'c7 43 04 ef cd ab 89 +\smov +DWORD PTR \[rbx\+0x4\],0x89abcdef' '8b 7b 04 +\smov +edi,DWORD PTR \[rbx\+0x4\]' \
  '99 +\scdq' 'f7 fe +\sidiv +esi' '3b fe +\scmp +edi,esi' '81 ff e8 03 00 00 +\scmp +edi,0x3e8' '85 ff +\stest +edi,edi' '41 83 fa 0a +\scmp +r10d,0xa' \
  '48 63 fb +\smovsxd +rdi,ebx' 'c1 f8 05 +\ssar +eax,0x5' 'c1 e8 05 +\sshr +eax,0x5' 'c1 e0 05 +\sshl +eax,0x5' 'c4 e2 4a f7 c7 +\ssarx +eax,edi,esi' \
  'c4 e2 49 f7 c7 +\sshlx +eax,edi,esi' 'c4 e2 4b f7 c7 +\sshrx +eax,edi,esi' '6b c0 05 +\simul +eax,eax,0x5' '0f af c6 +\simul +eax,esi' \
  'c5 e2 2a db +\svcvtsi2ss +xmm3,xmm3,ebx' 'c5 e3 2a db +\svcvtsi2sd +xmm3,xmm3,ebx' 'c5 fb 2c f8 +\svcvttsd2si +edi,xmm0' 'c4 c1 7a 2c fc +\svcvttss2si +edi,xmm12'
run f32x4 4 "$(python3 tools/vecref.py f32x4)"
run vec4ops 5 "$(python3 tools/vecref.py vec4ops)"
ops vec4ops 'c4 e3 79 21 c1 10 +\svinsertps +xmm0,xmm0,xmm1,0x10' 'c4 c3 79 04 c4 c9 +\svpermilps +xmm0,xmm12,0xc9' 'c4 c1 18 c6 c5 44 +\svshufps +xmm0,xmm12,xmm13,0x44' \
  'c4 c1 10 c6 c4 1e +\svshufps +xmm0,xmm13,xmm12,0x1e' 'c4 c3 79 0c c7 0a +\svblendps +xmm0,xmm0,xmm15,0xa' 'c5 00 5c f8 +\svsubps +xmm15,xmm15,xmm0' \
  'c4 e3 79 21 c0 08 +\svinsertps +xmm0,xmm0,xmm0,0x8' 'c4 41 02 51 ff +\svsqrtss +xmm15,xmm15,xmm15' 'c4 c1 18 5e c7 +\svdivps +xmm0,xmm12,xmm15' \
  'c5 00 c2 f9 1e +\svcmpgt_oqps +xmm15,xmm15,xmm1' 'c4 c1 78 54 c7 +\svandps +xmm0,xmm0,xmm15' 'c4 62 71 b9 f9 +\svfmadd231ss +xmm15,xmm1,xmm1' \
  'c5 fb 11 07 +\svmovsd +QWORD PTR \[rdi\],xmm0' 'c4 e3 79 17 47 08 02 +\svextractps +DWORD PTR \[rdi\+0x8\],xmm0,0x2' \
  'c5 fb 10 47 04 +\svmovsd +xmm0,QWORD PTR \[rdi\+0x4\]' 'c4 e3 79 21 47 0c 20 +\svinsertps +xmm0,xmm0,DWORD PTR \[rdi\+0xc\],0x20'
run u32ops 6 "$(python3 tools/vecref.py u32ops)"
run half 7 "$(python3 tools/vecref.py half)"
run half8 8 "$(python3 tools/vecref.py half8)"
ops half8 'vcvtps2ph +XMMWORD PTR \[[a-z0-9]+\],ymm[0-9]+,0x0' 'vcvtph2ps +ymm[0-9]+,XMMWORD'
run clampfp 6 "$(python3 tools/vecref.py clampfp)"
run wave3ref 3 "$(python3 tools/vecref.py wave3)"
ops wave3ref 'vhaddps +xmm' 'vphaddd +xmm' 'vextractf128 +xmm' 'vextracti128 +xmm' 'vpsrlvd +xmm' 'vpsrlvd +ymm' 'vpand +xmm'
ops half 'c5 f9 ef c0 +\svpxor +xmm0,xmm0,xmm0' 'c4 e2 79 13 c0 +\svcvtph2ps +xmm0,xmm0' 'c5 f9 c4 83 fe 0f 00 +\svpinsrw +xmm0,xmm0,WORD PTR \[rbx\+0xffe\],0x0' 'c4 c3 79 1d c7 00 +\svcvtps2ph +xmm15,xmm0,0x0' \
  'c4 63 79 15 bb fe 0f +\svpextrw +WORD PTR \[rbx\+0xffe\],xmm15,0x0' 'c4 e2 79 13 83 f8 0f +\svcvtph2ps +xmm0,QWORD PTR \[rbx\+0xff8\]' \
  'c4 e3 79 1d 83 f8 0f +\svcvtps2ph +QWORD PTR \[rbx\+0xff8\],xmm0,0x0' '66 c7 03 00 7c +\smov +WORD PTR \[rbx\],0x7c00'
ops u32ops '41 0f 92 c2 +\ssetb +r10b' '41 0f 96 c1 +\ssetbe +r9b' '41 0f 97 c0 +\sseta +r8b' '40 0f 93 c7 +\ssetae +dil' '31 d2 +\sxor +edx,edx' \
  'f7 f5 +\sdiv +ebp' '48 f7 f5 +\sdiv +rbp' '76 01 +\sjbe ' '73 01 +\sjae ' '46 03 0c 97 +\sadd +r9d,DWORD PTR \[rdi\+r10\*4\]' \
  '46 33 0c 97 +\sxor +r9d,DWORD PTR \[rdi\+r10\*4\]' '42 39 14 97 +\scmp +DWORD PTR \[rdi\+r10\*4\],edx' '46 2b 0c 97 +\ssub +r9d,DWORD PTR \[rdi\+r10\*4\]'
run i32x4 7 "$(python3 tools/vecref.py i32x4)"
ops i32x4 'c5 f9 7f 03 +\svmovdqa +XMMWORD PTR \[rbx\],xmm0' 'c4 c2 19 40 c5 +\svpmulld +xmm0,xmm12,xmm13' 'c4 c1 19 df c5 +\svpandn +xmm0,xmm12,xmm13' \
  'c4 41 19 66 f5 +\svpcmpgtd +xmm14,xmm12,xmm13' 'c4 c2 19 39 c5 +\svpminsd +xmm0,xmm12,xmm13' 'c4 c1 79 72 f4 05 +\svpslld +xmm0,xmm12,0x5' \
  'c4 c2 19 46 c5 +\svpsravd +xmm0,xmm12,xmm13' 'c4 c3 11 4a c4 e0 +\svblendvps +xmm0,xmm13,xmm12,xmm14' 'c4 43 79 16 e1 03 +\svpextrd +r9d,xmm12,0x3' \
  'c4 e3 19 22 c3 01 +\svpinsrd +xmm0,xmm12,ebx,0x1' 'c4 42 79 58 ed +\svpbroadcastd +xmm13,xmm13' 'c5 fa 5b c0 +\svcvttps2dq +xmm0,xmm0' \
  'c4 c1 78 5b c4 +\svcvtdq2ps +xmm0,xmm12' 'c5 fa 7f 47 10 +\svmovdqu +XMMWORD PTR \[rdi\+0x10\],xmm0' 'c5 fa 6f 47 0c +\svmovdqu +xmm0,XMMWORD PTR \[rdi\+0xc\]'
run consts 8 "$(printf '0000000000001180\n0000000000001240\n0000010000000000\nfffffffffffffff4\n27d4eb2d\n7ffffffd\n3eaaaaab\n3fc999999999999a\n0000000000000240\n0000000000000030\nfffffffffffffff4')"
printf 'const K: i64 = 3:i64\nfn f() -> i64 {\nentry:\n  ret $K\n}\nfn main() -> i64 {\nentry:\n  %%r: i64 = call f()\n  ret %%r\n}\n' > "$T/constcache.rig"
rm -f "$T/constcache.cache"
$R "$T/constcache.rig" -o "$T/constcache" --cache "$T/constcache.cache" 2>/dev/null; "$T/constcache"; c1=$?
sed -i 's/= 3:i64/= 5:i64/' "$T/constcache.rig"
$R "$T/constcache.rig" -o "$T/constcache" --cache "$T/constcache.cache" 2>/dev/null; "$T/constcache"; c2=$?
[ "$c1$c2" = 35 ] && ok consts:cache_key || bad consts:cache_key "$c1$c2"
run data 0 "52 7 53 0 33 dafd726c79488d47 3 2.50 1234567890123 0 1"
dis "$T/data" | grep -qE 'lea +r[a-z0-9]+,\[rip\+0x' && ok data:op:lea_rip || bad data:op:lea_rip missing
run mxcsr 0 "$(printf '1f80 a2426 911a280\n9fc0 0 0\n1f80 a2426 911a280\n9f80 0 911a280\n1fc0 0 0')"
ops mxcsr 'vstmxcsr DWORD PTR \[rsp-0x8\]' 'vldmxcsr DWORD PTR \[rsp-0x8\]'
want=$(python3 tools/datagen.py 11 6000 "$T/datagen.rig")
for th in 1 8; do
  if $R "$T/datagen.rig" -o "$T/datagen$th" --threads $th 2>"$T/datagen.err"; then
    [ "$("$T/datagen$th")" = "$want" ] && ok "data:gen:t$th" || bad "data:gen:t$th" "$("$T/datagen$th") want $want"
  else bad "data:gen:t$th" "$(head -c 300 "$T/datagen.err")"; fi
done
rm -f "$T/datagen.cache"
$R "$T/datagen.rig" -o "$T/datagen_c1" --cache "$T/datagen.cache" && $R "$T/datagen.rig" -o "$T/datagen_c2" --cache "$T/datagen.cache" --threads 8 && cmp -s "$T/datagen1" "$T/datagen_c1" && cmp -s "$T/datagen1" "$T/datagen_c2" && ok data:gen:cache || bad data:gen:cache differs
sed 's/^data RECS: f32 \[/data RECS: f32 [ 1.0,/' "$T/datagen.rig" > "$T/datagen_edit.rig"
$R "$T/datagen_edit.rig" -o "$T/datagen_e" --cache "$T/datagen.cache" && [ "$("$T/datagen_e" | cut -d' ' -f1)" = $(( ${want%% *} + 4 )) ] && ok data:gen:cache_resize || bad data:gen:cache_resize "$("$T/datagen_e")"
python3 tools/datagen.py 12 6000 "$T/databad.rig" 4500 1500 >/dev/null
e1=$($R "$T/databad.rig" -o "$T/databad" --threads 1 2>&1); e8=$($R "$T/databad.rig" -o "$T/databad" --threads 8 2>&1)
[ "$e1" = "$e8" ] && echo "$e1" | grep -q '"err":"bad_literal".*"got":"bad1500"' && ok data:gen:first_error || bad data:gen:first_error "$e1 | $e8"
want=$(python3 -c "
import random, sys
r = random.Random(3)
with open(sys.argv[1], 'w') as f:
    for t in range(6):
        v = [r.randrange(256) for _ in range(450000)]
        f.write('data T%d: u8 [\\n' % t + ',\\n'.join(', '.join(map(str, v[i:i + 50])) for i in range(0, len(v), 50)) + '\\n]\\n')
    f.write('fn main() -> i64 {\\nentry:\\n  %n: i64 = sizeof T5\\n  %p: ptr = data T5\\n  %q: ptr = ptradd.ptr %p, 449999:i64\\n  %b: i64 = load8.i64 %q\\n  ret %b\\n}\\n')
print(v[-1])" "$T/datasix.rig")
$R "$T/datasix.rig" -o "$T/datasix" 2>"$T/datasix.err"; "$T/datasix"; c=$?
[ "$c" = "$want" ] && ok data:gen:12mb_six_tables || bad data:gen:12mb_six_tables "exit $c want $want $(head -c 200 "$T/datasix.err")"
python3 -c "print('\\n'.join(['const C%d: i64 = add.i64 \$C%d, 1:i64' % (i, i + 1) for i in range(5000)] + ['const C5000: i64 = 0:i64', 'fn main() -> i64 {', 'entry:', '  ret 0:i64', '}']))" > "$T/constdeep.rig"
$R "$T/constdeep.rig" -o "$T/constdeep" 2>&1 | grep -q '"err":"limit_exceeded"' && ok consts:deep_chain || bad consts:deep_chain "no limit_exceeded"
run ret_lit 127
run fold_fused 77
run reduce_dirty4 16
run reduce_dirty8 8
run div_self 1
run div_self32 1
ops f32x4 'c4 c1 18 5e c5 +\svdivps +xmm0,xmm12,xmm13' 'c4 c1 18 55 c5 +\svandnps +xmm0,xmm12,xmm13' 'c4 c1 18 c2 c5 04 +\svcmpneqps +xmm0,xmm12,xmm13' \
  'c4 c1 18 c2 c5 11 +\svcmplt_oqps +xmm0,xmm12,xmm13' 'c4 c1 78 51 c4 +\svsqrtps +xmm0,xmm12' 'c4 c3 79 08 c4 0b +\svroundps +xmm0,xmm12,0xb' \
  'c4 c1 79 72 f4 01 +\svpslld +xmm0,xmm12,0x1' 'c5 f9 72 d0 01 +\svpsrld +xmm0,xmm0,0x1' 'c4 c2 79 18 c5 +\svbroadcastss +xmm0,xmm13' \
  'vbroadcastss +xmm0,DWORD PTR \[rip\+0x' 'c4 c3 19 21 c5 20 +\svinsertps +xmm0,xmm12,xmm13,0x20' 'c4 c3 19 21 c7 30 +\svinsertps +xmm0,xmm12,xmm15,0x30' \
  'c4 c3 79 04 c4 03 +\svpermilps +xmm0,xmm12,0x3' 'c4 41 1a 59 fd +\svmulss +xmm15,xmm12,xmm13' 'c4 62 71 b9 fa +\svfmadd231ss +xmm15,xmm1,xmm2' \
  'vfmadd213ps +xmm0,xmm[0-9]+,xmm[0-9]+' 'vblendvps +xmm0,xmm2,xmm1,xmm0' 'c5 f8 29 03 +\svmovaps +XMMWORD PTR \[rbx\],xmm0' \
  'c5 f8 11 43 04 +\svmovups +XMMWORD PTR \[rbx\+0x4\],xmm0' 'c5 f8 28 07 +\svmovaps +xmm0,XMMWORD PTR \[rdi\]' 'vaddps +xmm0,xmm0,XMMWORD PTR \[rbx\+0x4\]'
run fpops 9 "$(python3 tools/vecref.py fpops)"
ops fpops 'c5 f8 2e c1 +\svucomiss +xmm0,xmm1' 'vblendvps +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+,xmm15' 'vblendvpd +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+,xmm15' 'neg +r11' 'vmovq +xmm15,r11' \
  'c4 c3 19 0b c4 0a +\svroundsd +xmm0,xmm12,xmm12,0xa' 'vroundsd +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+,0xb' 'vroundsd +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+,0x8' \
  'vroundss +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+,0xa' 'vroundss +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+,0xb' 'vroundss +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+,0x8' \
  'vroundps +ymm[0-9]+,ymm[0-9]+,0xa' 'vroundps +ymm[0-9]+,ymm[0-9]+,0xb' 'vroundps +ymm[0-9]+,ymm[0-9]+,0x8' \
  'c4 c1 79 73 f4 01 +\svpsllq +xmm0,xmm12,0x1' 'c5 f9 73 d0 01 +\svpsrlq +xmm0,xmm0,0x1' 'vpslld +xmm[0-9]+,xmm[0-9]+,0x1' 'vpsrld +xmm[0-9]+,xmm[0-9]+,0x1' \
  'vpslld +ymm[0-9]+,ymm[0-9]+,0x1' 'vpsrld +ymm[0-9]+,ymm[0-9]+,0x1' 'c4 c1 1c c2 c5 04 +\svcmpneqps +ymm0,ymm12,ymm13' \
  'c4 e1 fa 2a c7 +\svcvtsi2ss +xmm0,xmm0,rdi' 'vcvttss2si +r[a-z0-9]+,xmm[0-9]+' 'c5 f9 7e c7 +\svmovd +edi,xmm0' 'c5 f9 6e c7 +\svmovd +xmm0,edi' \
  'c4 e1 f9 7e c7 +\svmovq +rdi,xmm0' 'c4 e1 f9 6e c7 +\svmovq +xmm0,rdi'
d=$(dis "$T/fpops")
echo "$d" | grep -A1 vucomiss | grep -qE '\sj(be|b) ' && ok fpops:f32_br_fused || bad fpops:f32_br_fused "no jb/jbe right after vucomiss"
$R tests/rig/fpops.rig -o "$T/fpops_r0" --regs 0 && d=$(dis "$T/fpops_r0")
for want in 'vucomiss +xmm15,DWORD PTR \[rsp' 'vcvttss2si +r11,DWORD PTR \[rsp\+0x8\]' 'vcvtsi2ss +xmm15,xmm15,QWORD PTR \[rsp\]' 'vmovd +xmm15,DWORD PTR \[rsp\]' \
  'vroundss +xmm15,xmm15,DWORD PTR \[rsp\],0xa' 'vroundps +ymm15,YMMWORD PTR \[rsp\],0xb' 'vcmpneqps +ymm15,ymm15,YMMWORD PTR \[rsp\+0x20\]'; do
  echo "$d" | grep -qE "$want" && ok "fpops:regs0:op:$want" || bad "fpops:regs0:op:$want" missing
done
run scalarfp 5 "$(python3 tools/vecref.py scalarfp)"
ops scalarfp 'vminsd +xmm0,xmm0,xmm1' 'vmaxsd +xmm0,xmm0,xmm1' 'vminss +xmm0,xmm0,xmm1' 'vmaxss +xmm0,xmm0,xmm1' 'vsqrtsd +xmm0,xmm0,xmm0' 'vsqrtss +xmm0,xmm0,xmm0' \
  'c4 e3 79 0b c0 09 +\svroundsd +xmm0,xmm0,xmm0,0x9' 'c4 e3 79 0a c0 09 +\svroundss +xmm0,xmm0,xmm0,0x9' 'vminsd +xmm0,xmm0,QWORD PTR \[rdi\]' \
  'vmaxss +xmm1,xmm1,DWORD PTR \[rdi\+0x8\]' 'vminsd +xmm[0-9]+,xmm[0-9]+,QWORD PTR \[rip\+0x'
$R tests/rig/scalarfp.rig -o "$T/scalarfp_r0" --regs 0 && d=$(dis "$T/scalarfp_r0")
for want in 'vminsd +xmm15,xmm15,QWORD PTR \[rsp\+0x8\]' 'vmaxss +xmm15,xmm15,DWORD PTR \[rsp\+0x8\]' 'vsqrtsd +xmm15,xmm15,QWORD PTR \[rsp\]' \
  'vroundsd +xmm15,xmm15,QWORD PTR \[rsp\],0x9' 'vroundss +xmm15,xmm15,DWORD PTR \[rsp\],0x9' 'vsqrtss +xmm15,xmm15,DWORD PTR \[rsp\]'; do
  echo "$d" | grep -qE "$want" && ok "scalarfp:regs0:op:$want" || bad "scalarfp:regs0:op:$want" missing
done
err shift_count_type type_mismatch
err shift_count_var bad_literal
err vsel_bool_mask type_mismatch
err vsel_mask_type type_mismatch
err min_bool bad_op_type
err not_in_kernel_vmath not_in_kernel
err not_in_kernel_vsel not_in_kernel
spirv-dis "$T/kernels.spv" 2>/dev/null | grep -q 'ExtInst %double %1 Sqrt' && ok spirv:glsl_sqrt || { command -v spirv-dis >/dev/null && bad spirv:glsl_sqrt missing || echo '{"test":"spirv:glsl","skipped":"spirv-dis not installed"}'; }
for want in 'ExtInst %float %1 Floor' 'ExtInst %double %1 Floor' 'ExtInst %float %1 Sqrt' 'ExtInst %float %1 FMin' 'ExtInst %double %1 FMin' 'ExtInst %float %1 FMax' 'ExtInst %double %1 FMax'; do
  command -v spirv-dis >/dev/null || break
  spirv-dis "$T/kernels.spv" 2>/dev/null | grep -q "$want" && ok "spirv:glsl:$want" || bad "spirv:glsl:$want" missing
done

prof() {
  name=$1 want=$2
  out=$($R "tests/rig/$name.rig" -o "$T/prof_$name" --profile-json 2>&1)
  echo "$out" | grep -q "^{\"exit\":$want," && ok "profile:$name:exit" || bad "profile:$name:exit" "$out"
  echo "$out" | grep -qE '"task_clock_ns":[1-9][0-9]*' && ok "profile:$name:task_clock" || bad "profile:$name:task_clock" "$out"
  for c in cycles instructions branch_misses l1d_read_miss; do
    echo "$out" | grep -qE "\"counters\":\{.*\"$c\":[0-9]+|\"unavailable\":\{.*\"$c\":\"" && ok "profile:$name:$c" || bad "profile:$name:$c" "$out"
  done
  echo "$out" | grep -qE '"ipc":(null|[0-9.]+)' && ok "profile:$name:ipc" || bad "profile:$name:ipc" "$out"
  echo "$out" | python3 -c 'import json,sys; json.loads(sys.stdin.read())' 2>/dev/null && ok "profile:$name:json" || bad "profile:$name:json" "$out"
}
prof loop 21
prof threads 0

err import_not_found
err call_sig_spawn call_sig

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

run wave2_ops 42
ops wave2_ops 'cmovg +r[a-z0-9]+,r[a-z0-9]+' 'cmovl +r[a-z0-9]+,r[a-z0-9]+' 'cmova +r[a-z0-9]+,r[a-z0-9]+' 'cmovb +r[a-z0-9]+,r[a-z0-9]+' \
  'cmovs +[er][a-z0-9]+,[er][a-z0-9]+' 'cmovns +[er][a-z0-9]+,r11d?' 'neg +[er][a-z0-9]+' \
  'vmaxss +xmm0,xmm0,xmm1' 'vminss +xmm0,xmm0,xmm2' 'vmaxsd +xmm0,xmm0,xmm1' 'vminsd +xmm0,xmm0,xmm2' \
  'DWORD PTR \[rsi\+rdx\*4\]' 'QWORD PTR \[rdi\+rdx\*8\]'
ops wave2_ops 'cmovg +e[a-z0-9]+,e[a-z0-9]+' 'cmovl +e[a-z0-9]+,e[a-z0-9]+' 'cmova +e[a-z0-9]+,e[a-z0-9]+' 'cmovb +e[a-z0-9]+,e[a-z0-9]+' 'shl +r[a-z0-9]+,0x4$' 'shl +r[a-z0-9]+,0x5$'
$R tests/rig/wave2_ops.rig -o "$T/wave2_sg" --stack-guard && "$T/wave2_sg"; [ $? = 42 ] && ok wave2_ops:stack_guard || bad wave2_ops:stack_guard "exit $?"
cat > "$T/w2_oob.rig" <<'W2EOF'
fn main() -> i64 {
entry:
  %buf: ptr = alloca 64:i64
  %oob: ptr = elem_ptr.i64 %buf, 8:i64
  store.i64 %oob, 1:i64
  ret 0:i64
}
W2EOF
$R "$T/w2_oob.rig" -o "$T/w2_oob" --stack-guard && o=$("$T/w2_oob" 2>&1); c=$?
[ "$c" = 134 ] && python3 -c 'import json,sys; d=json.loads(sys.argv[1]); assert d["err"]=="stack_smash" and d["fn"]=="main" and d["alloca"]=="%buf" and d["buf_size"]==64 and d["smash_offset"]==64 and int(d["wrote_u32"],16)==1 and int(d["base_ptr"],16)>0' "$o" 2>/dev/null \
  && ok wave2_ops:elem_ptr_stack_smash || bad wave2_ops:elem_ptr_stack_smash "exit $c $o"

run wave3_ops 42
ops wave3_ops 'vextractf128 +xmm15,ymm[0-9]+,0x1' 'vextracti128 +xmm15,ymm[0-9]+,0x1' \
  'vaddps +xmm15,xmm15,xmm[0-9]+' 'vpaddd +xmm15,xmm15,xmm[0-9]+' \
  'vhaddps +xmm[0-9]+,xmm[0-9]+,xmm[0-9]+' 'vphaddd +xmm15,xmm[0-9]+,xmm[0-9]+' \
  'vpbroadcastd +ymm[0-9]+,xmm[0-9]+' 'vpsrlvd +ymm[0-9]+,ymm[0-9]+,YMMWORD PTR \[rip\+0x' \
  'vpand +ymm[0-9]+,ymm[0-9]+,YMMWORD PTR \[rip\+0x' 'vpmovzxbd +ymm[0-9]+,QWORD PTR \[' \
  'vcvtph2ps +ymm[0-9]+,XMMWORD PTR \[' 'vcvtps2ph +XMMWORD PTR \[.*\],ymm[0-9]+,0x0'
$R tests/rig/wave3_ops.rig -o "$T/wave3_sg" --stack-guard && "$T/wave3_sg"; [ $? = 42 ] && ok wave3_ops:stack_guard || bad wave3_ops:stack_guard "exit $?"
$R tests/gpu/wave3_spv.rig --spirv "$T/wave3_spv.spv" 2>"$T/w3spv.err" && $R tests/gpu/wave3_spv.rig --spirv "$T/wave3_spv2.spv" 2>>"$T/w3spv.err" \
  && cmp -s "$T/wave3_spv.spv" "$T/wave3_spv2.spv" && ok wave3_ops:spirv_deterministic || bad wave3_ops:spirv_deterministic "$(head -c 200 "$T/w3spv.err")"
if command -v spirv-val >/dev/null; then
  spirv-val --target-env vulkan1.2 "$T/wave3_spv.spv" 2>"$T/w3spv.val" && ok wave3_ops:spirv_val || bad wave3_ops:spirv_val "$(head -3 "$T/w3spv.val")"
fi
for w3case in "16:3735928559:0xdeadbeef" "20:305419896:0x12345678"; do
  w3off=${w3case%%:*}; w3r=${w3case#*:}; w3val=${w3r%%:*}; w3hex=${w3r#*:}
  cat > "$T/w3_sg_$w3off.rig" <<W3SG
fn smash4() -> i64 {
entry:
  %buf: ptr = alloca 16:i64
  %p: ptr = ptradd.ptr %buf, $w3off:i64
  store.i32 %p, $w3val:i32
  ret 0:i64
}
fn main() -> i64 {
entry:
  %r: i64 = call smash4()
  ret %r
}
W3SG
  $R "$T/w3_sg_$w3off.rig" -o "$T/w3_sg_$w3off" --stack-guard && o=$("$T/w3_sg_$w3off" 2>&1); c=$?
  [ "$c" = 134 ] && python3 -c 'import json,sys; d=json.loads(sys.argv[1]); assert d["err"]=="stack_smash" and d["fn"]=="smash4" and d["alloca"]=="%buf" and d["buf_size"]==16 and d["smash_offset"]==int(sys.argv[2]) and int(d["wrote_u32"],16)==int(sys.argv[3],16) and int(d["base_ptr"],16)>0' "$o" "$w3off" "$w3hex" 2>/dev/null \
    && ok "wave3_ops:sg_4byte_off$w3off" || bad "wave3_ops:sg_4byte_off$w3off" "exit $c $o"
done
python3 - "$T" <<'W3NAMES' && ok wave3_ops:sg_full_names || bad wave3_ops:sg_full_names failed
import json
from pathlib import Path
import subprocess
import sys

root = Path(sys.argv[1])
fn = "smash_" + "f" * 700
name = "%buf_" + "b" * 320
source = root / "w3_long.rig"
source.write_text(f"""fn {fn}() -> i64 {{
entry:
  {name}: ptr = alloca 16:i64
  store.ptr {name}, {name}
  %written: i64 = syscall 1:i64, 1:i64, {name}, 8:i64
  %end: ptr = ptradd.ptr {name}, 20:i64
  store.i32 %end, 305419896:i32
  ret 0:i64
}}
fn main() -> i64 {{
entry:
  %r: i64 = call {fn}()
  ret %r
}}
""")
exe = root / "w3_long"
subprocess.run(["build/rigc", source, "-o", exe, "--stack-guard"], check=True)
result = subprocess.run([exe], capture_output=True)
assert result.returncode == 134
report = json.loads(result.stderr)
assert report["fn"] == fn and report["alloca"] == name
assert len(result.stdout) == 8
assert int(report["base_ptr"], 16) == int.from_bytes(result.stdout, "little")
assert report["smash_offset"] == 20 and int(report["wrote_u32"], 16) == 0x12345678
W3NAMES
cat > "$T/w3_segv.rig" <<'W3SEGV'
fn main() -> i64 {
entry:
  %p: ptr = inttoptr.ptr 74560:i64
  %v: i64 = load.i64 %p
  ret %v
}
W3SEGV
$R "$T/w3_segv.rig" -o "$T/w3_segv_on" --stack-guard && o=$("$T/w3_segv_on" 2>&1); c=$?
[ "$c" = 139 ] && python3 -c 'import json,sys; d=json.loads(sys.argv[1]); assert d["err"]=="segfault" and int(d["fault_addr"],16)==74560 and int(d["rip"],16)>=0x400000' "$o" 2>/dev/null \
  && ok wave3_ops:sg_segfault_json || bad wave3_ops:sg_segfault_json "exit $c $o"
for f in "" "--regs 0 --threads 3 --chunk 1"; do
  $R tests/rig/sg_segv.rig -o "$T/sg_segv" --stack-guard $f && $R tests/rig/sg_segv.rig --stack-guard $f --map > "$T/sg_segv.map" || { bad "sg_segv:compile:$f" x; continue; }
  for m in "main_overflow rec" "thread_overflow:a rec" "thread_null:a:b t_null"; do
    set -- $m; nm=${1%%:*}; args=$(echo "$1" | cut -s -d: -f2- | tr : ' ')
    o=$(timeout 30 "$T/sg_segv" $args 2>&1); c=$?
    [ "$c" = 139 ] && python3 - "$o" "$T/sg_segv.map" "$2" "$nm" <<'PY' && ok "sg_segv:$nm:${f:-default}" || bad "sg_segv:$nm:${f:-default}" "exit $c $o"
import json, sys
o, mp, fn, nm = sys.argv[1:]
assert "\n" not in o
d = json.loads(o)
f = [x for x in json.load(open(mp))["fns"] if x["name"] == fn][0]
rip, fa = int(d["rip"], 16), int(d["fault_addr"], 16)
assert d["err"] == "segfault" and list(d) == ["err", "fault_addr", "rip"] and f["addr"] <= rip < f["addr"] + f["size"]
assert fa == 24 if nm == "thread_null" else fa > 0x7f0000000000
PY
  done
  o=$(timeout 30 "$T/sg_segv" a b c 2>&1); c=$?
  [ "$c" = 42 ] && [ -z "$o" ] && ok "sg_segv:guarded_thread_ok:${f:-default}" || bad "sg_segv:guarded_thread_ok:${f:-default}" "exit $c $o"
done
$R tests/rig/sg_segv.rig -o "$T/sg_segv_off" && o=$(timeout 30 "$T/sg_segv_off" a b c 2>&1); c=$?
[ "$c" = 42 ] && [ -z "$o" ] && ok sg_segv:plain_thread_ok || bad sg_segv:plain_thread_ok "exit $c $o"
printf 'fn main() -> i64 {\nentry:\n  %%z: ptr = inttoptr.ptr 24:i64\n  %%v: i64 = load.i64 %%z\n  ret %%v\n}\n' > "$T/sg_null.rig"
if command -v prlimit >/dev/null; then
  $R "$T/sg_null.rig" -o "$T/sg_null" --stack-guard && o=$(prlimit --as=196608 "$T/sg_null" 2>&1); c=$?
  [ "$c" = 139 ] && [ "$o" = '{"err":"segfault","fault_addr":"0x18","rip":"0x400086"}' ] && ok sg_segv:no_altstack_memory_still_reports || bad sg_segv:no_altstack_memory_still_reports "exit $c $o"
else echo '{"test":"sg_segv:no_altstack_memory_still_reports","skipped":"no prlimit"}'; fi
d=$(dis "$T/sg_segv"); n=$(echo "$d" | grep -cE 'mov +eax,0x83$')
[ "$n" = 4 ] && ! dis "$T/sg_segv_off" | grep -qE 'mov +eax,0x83$' && ok sg_segv:sigaltstack_only_guarded || bad sg_segv:sigaltstack_only_guarded "$n"
$R "$T/w3_segv.rig" -o "$T/w3_segv_off" && o_off=$("$T/w3_segv_off" 2>&1); c_off=$?
sz_on=$(wc -c < "$T/w3_segv_on"); sz_off=$(wc -c < "$T/w3_segv_off")
[ "$c_off" != 0 ] && [ -z "$o_off" ] && [ "$sz_off" -lt "$sz_on" ] && nops w3_segv_off 'a5 a5 a5 a5' && ok wave3_ops:sg_off_clean || bad wave3_ops:sg_off_clean "c=$c_off o=$o_off sz=$sz_off/$sz_on"

err_diag bad_op_type bad_op_type "" "valid: loadu.f32x4, loadu.f32x8, loadu.i32x4, loadu.i32x8, loadu.u8x32; scalars use load.i64"
err_diag min_bool bad_op_type "" "valid: min.f32, min.f32x4, min.f32x8, min.f64, min.i32, min.i32x4, min.i32x8, min.i64, min.u8x32"
err_diag uclamp_f32 bad_op_type "" "valid: uclamp.i32, uclamp.i64; floats use clamp.f32"
err_diag elem_ptr_bool bad_op_type "" "valid: elem_ptr.f32, elem_ptr.f32x4, elem_ptr.f32x8, elem_ptr.f64, elem_ptr.i32, elem_ptr.i32x4, elem_ptr.i32x8, elem_ptr.i64, elem_ptr.ptr, elem_ptr.u8x32"
err_diag reject_neg bad_op_type "" "no neg op; use sub.<type> 0:<type>, %x"
err_diag reject_not bad_op_type "" "no not op; use xor.bool %x, 1:bool or xor.i64 %x, -1:i64"
err_diag reject_inc bad_op_type "" "no inc/dec op; use add.<type> %x, 1:<type> or sub.<type> %x, 1:<type>"
err_diag reject_gid64 bad_op_type "" "valid: global_id, global_id.i32"
err_diag bad_op_type_vec bad_op_type "" "valid: mul.f32, mul.f32x4, mul.f32x8, mul.f64, mul.i32, mul.i32x4, mul.i32x8, mul.i64"
err_diag type_mismatch type_mismatch f64 "LHS declared f64 but op returns i64; declare ': i64' or convert with sitofp.f64"
err_diag type_mismatch_i32 type_mismatch i64 "use :i32 literal (e.g. 1:i32) or convert with trunc.i32"
err_diag type_mismatch_ssa type_mismatch i32 "convert with sext.i64 (signed) or zext.i64 (unsigned)"
err_diag type_mismatch_cast type_mismatch bool "sext.i64 accepts i32; to convert bool -> i64 use zext.i64"
err_diag vsel_bool_mask type_mismatch bool "vector select needs a lane mask"
err_diag undef_fn_typo undef_fn "" "did you mean: str_eq(ptr, i64, ptr, i64) -> bool"
err_diag undef_val_typo undef_value "" "did you mean: %acc:i64, %acc2:i64"
err_diag undef_val_fwd undef_value "" "%later is defined later on line 4"
err_diag use_not_dominated use_not_dominated "" "defined in block 'a', which does not dominate use in block 'b'"
err_diag redefined_value redefined_value "" "first defined on line 3 as i64"
err_diag effect_violation effect_violation "" "caused by call to noisy (does: syscall)"
err_diag call_sig call_sig "" "expected f(i64) -> i64, got (f64) -> i64"
err_diag block_args block_args "" "block 'l' expects (), got (i64)"
err_diag syntax_bare_lit syntax "" "integer literals require a :type suffix, e.g. 42:i64 or 42:i32"
err_diag syntax_br_if missing_terminator "" "no br_if; use 'br %cond, true_blk(args), false_blk(args)'"
err_diag syntax_label_colon syntax "" "block labels must end with ':'"
err_diag syntax_call_dot syntax "" "did you mean: str_eq(ptr, i64, ptr, i64) -> bool"
err_diag bad_op_cmp unknown_type "" "no cmp.<pred>; write <pred>.<type>"
err_diag bad_op_cast_dot unknown_type "" "valid: sext.i64(i32)"

map=$($R tests/rig/fib.rig --map)
echo "$map" | grep -q '"name":"fib","params":\["i64"\],"ret":"i64"' && ok map:fib || bad map:fib "$map"

map=$($R tests/rig/soa_fma.rig --map)
echo "$map" | grep -q '"soa":\[{"name":"Bodies","cap":16,"size":128,"fields":\[{"name":"px","type":"f32","off":0,"bytes":64},{"name":"vx","type":"f32","off":64,"bytes":64}\]}\]' && ok map:soa || bad map:soa "$map"

mdw='{"k_none":[],"k_cold":[{"fn":"big","path":["k_cold","mid","big"]},{"fn":"deep","path":["k_cold","mid","big","deep"]}],"k_direct":[{"fn":"deep","path":["k_direct","deep"]}],"k_plain":[]} []'
for fl in "" "--threads 3 --chunk 1"; do
  got=$($R tests/rig/map_dontinline.rig --map $fl 2>&1 | python3 -c 'import json,sys; m=json.load(sys.stdin); print(json.dumps({f["name"]: f["dontinline"] for f in m["fns"] if f.get("kernel")}, separators=(",",":")), [f["name"] for f in m["fns"] if "dontinline" in f and not f.get("kernel")])' 2>&1)
  [ "$got" = "$mdw" ] && ok "map:dontinline:${fl:-default}" || bad "map:dontinline:${fl:-default}" "$got"
done

python3 -c 'N=300; nm=lambda i: "f_"+"x"*180+"_%d"%i
for i in range(N): print("fn %s(%%x: i64) -> i64%s {\nentry:\n%s\n}\n" % (nm(i), " @noinline" if i in (N-1, N//2) else "", "  %%y: i64 = call %s(%%x)\n  ret %%y" % nm(i+1) if i+1<N else "  ret %x"))
for k in range(5): print("kernel fn k%d(%%p: ptr) -> void {\nentry:\n  %%v: i64 = load.i64 %%p\n  %%w: i64 = call %s(%%v)\n  store.i64 %%p, %%w\n  ret\n}\n" % (k, nm(0)))
print("fn main() -> i64 {\nentry:\n  ret 0:i64\n}")' > "$T/map_deep.rig"
got=$($R "$T/map_deep.rig" --map 2>&1 | python3 -c 'import json,sys; m=json.load(sys.stdin); print(*[[len(d["path"]) for d in f["dontinline"]] for f in m["fns"] if f.get("kernel")])' 2>&1)
[ "$got" = "[152, 301] [152, 301] [152, 301] [152, 301] [152, 301]" ] && ok map:dontinline:deep_paths || bad map:dontinline:deep_paths "$got"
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
python3 - "$T/gen2.rig" "$T/scanb.rig" "$T/scanbi.rig" <<'PY'
import sys
def pad(s):
    for tgt in (65536, 131073, 196607, 262144):
        i = s.find("\nfn ", tgt - 3000) + 1
        assert 0 < i <= tgt, (i, tgt)
        s = s[:i] + "\n" * (tgt - i) + s[i:]
        assert s[tgt:tgt + 3] == "fn " and s[tgt - 1] == "\n"
    return s
s = open(sys.argv[1]).read()
open(sys.argv[2], "w").write(pad(s))
open(sys.argv[3], "w").write(pad('import "std/mem.rig"\n' + s))
PY
for f in scanb scanbi; do
  sz=$(wc -c < "$T/$f.rig"); [ "$sz" -ge 262144 ] && ok "scan_par:$f:size" || bad "scan_par:$f:size" "$sz"
  $R "$T/$f.rig" -o "$T/${f}1" --threads 1 --time 2>"$T/${f}1.time" && "$T/${f}1" && ok "scan_par:$f:t1" || bad "scan_par:$f:t1" "$(cat "$T/${f}1.time")"
  for th in 2 3 8; do
    $R "$T/$f.rig" -o "$T/$f$th" --threads $th --time 2>"$T/$f$th.time" && cmp -s "$T/${f}1" "$T/$f$th" \
      && [ "$(grep -o '"lines":[0-9]*' "$T/${f}1.time")" = "$(grep -o '"lines":[0-9]*' "$T/$f$th.time")" ] \
      && ok "scan_par:$f:t$th" || bad "scan_par:$f:t$th" "differs from --threads 1"
  done
done
mkdir -p "$T/imp"
python3 - "$T/gen2.rig" "$T/imp" <<'PY'
import sys
s = open(sys.argv[1]).read(); i = s.index("\nfn main()")
d = sys.argv[2]
open(d + "/lib.rig", "w").write(s[:i + 1])
pad = "".join(f"fn pad{k}(%a: i64) -> i64 {{\nentry:\n" + "".join(f"  %v{j}: i64 = add.i64 %a, {j}:i64\n" for j in range(20)) + "  ret %v19\n}\n" for k in range(60))
open(d + "/mid.rig", "w").write('import "lib.rig"\n' + pad + s[i + 1:])
open(d + "/tiny.rig", "w").write('import "lib.rig"\n' + s[i + 1:])
PY
for f in mid tiny; do
  $R "$T/imp/$f.rig" -o "$T/imp/$f" --threads 3 --time 2>"$T/imp/$f.time" && "$T/imp/$f" && grep -q '"threads":3,' "$T/imp/$f.time" \
    && ok "imports:$f:threads3" || bad "imports:$f:threads3" "$(cat "$T/imp/$f.time")"
done
python3 - "$T/errmulti.rig" <<'PY'
import sys
o = ["fn e0(%a: i64) -> i64 {", "entry:", "  %x: i64 = add.i64 %nope, 1:i64", "  ret %x", "}"]
for k in range(1, 7):
    o += [f"fn big{k}(%a: i64) -> i64 {{", "entry:", "  %v0: i64 = add.i64 %a, 1:i64"]
    o += [f"  %v{i}: i64 = add.i64 %v{i - 1}, {i}:i64" for i in range(1, 400)]
    o += [f"  %bad: f64 = add.i64 %v399, 1:i64", "  ret %v399", "}"]
o += ["fn main() -> i64 {", "entry:", "  ret 0:i64", "}"]
open(sys.argv[1], "w").write("\n".join(o) + "\n")
PY
want=$($R "$T/errmulti.rig" -o "$T/errmulti" --threads 1 2>&1)
echo "$want" | grep -q '"err":"undef_value"' && ok errmulti:t1 || bad errmulti:t1 "$want"
for th in 2 3 8; do
  same=1
  for i in 1 2 3 4 5 6 7 8; do
    got=$($R "$T/errmulti.rig" -o "$T/errmulti" --threads $th --chunk 1 2>&1)
    [ "$got" = "$want" ] || { same=0; break; }
  done
  [ "$same" = 1 ] && ok "errmulti:t$th:first_error" || bad "errmulti:t$th:first_error" "$got"
done
for lim in 2400000 3300000; do
  got=$(sh -c "ulimit -v $lim; $R $T/errmulti.rig -o $T/errmulti --threads 2 --chunk 1" 2>&1); code=$?
  [ "$code" = 1 ] && echo "$got" | grep -qE '^\{"err":"(undef_value|mmap_failed)"' && ok "errmulti:vlimit$lim" || bad "errmulti:vlimit$lim" "exit $code $got"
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

if $R tests/rig/pause.rig -o "$T/busy"; then
  "$T/busy" & bp=$!
  n=0; while [ "$(readlink "/proc/$bp/exe" 2>/dev/null)" != "$(readlink -f "$T/busy")" ] && [ $n -lt 200 ]; do sleep 0.01; n=$((n+1)); done
  $R tests/rig/exit42.rig -o "$T/busy" 2>"$T/busy.err" && ok out:replace_running || bad out:replace_running "$(cat "$T/busy.err")"
  kill $bp 2>/dev/null; wait $bp 2>/dev/null
  timeout 5 "$T/busy"; rc=$?; [ "$rc" = 42 ] && ok out:replaced_runs || bad out:replaced_runs "$rc"
else bad out:replace_running "pause.rig did not compile"; fi

start=$(date +%s%N); "$T/fib"; end=$(date +%s%N)
echo "{\"bench\":\"fib35\",\"ms\":$(( (end - start) / 1000000 ))}"

exit $fail
