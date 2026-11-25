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
  name=$1 want=$2
  if ! $R "tests/rig/$name.rig" -o "$T/$name" 2>"$T/$name.err"; then bad "$name:compile" "$(cat "$T/$name.err")"; return; fi
  "$T/$name" >/dev/null; code=$?
  [ "$code" = "$want" ] && ok "$name:exit" || bad "$name:exit" "$code"
}

ops() {
  name=$1; shift
  dis=$(objdump -D -b binary -m i386:x86-64 -M intel --start-address=120 "$T/$name")
  for want in "$@"; do
    echo "$dis" | grep -qE "$want" && ok "$name:op:$want" || bad "$name:op:$want" "missing"
  done
  echo "$dis" | grep -qE '\s(addsd|subsd|mulsd|divsd|movsd|ucomisd|cvtsi2sd|cvttsd2si|movq)\s' \
    && bad "$name:no_legacy_sse" "legacy SSE found" || ok "$name:no_legacy_sse"
}

err() {
  name=$1
  out=$($R "tests/err/$name.rig" -o "$T/err_$name" 2>&1); code=$?
  [ "$code" = 1 ] && echo "$out" | grep -q "\"err\":\"$name\"" && ok "err:$name" || bad "err:$name" "$out"
}

run exit42 42
size=$(wc -c < "$T/exit42")
[ "$size" -lt 2048 ] && ok exit42:size || bad exit42:size "$size"
readelf -h "$T/exit42" | grep -q 'Advanced Micro Devices X86-64' && ok exit42:machine || bad exit42:machine readelf
readelf -l "$T/exit42" | grep -q 'LOAD' && ok exit42:load || bad exit42:load readelf
ops exit42 'push +rbp' 'mov +rbp,rsp' 'mov +rax,0x2a' 'leave' 'ret' 'mov +eax,0x3c' 'syscall'

run fib 1
ops fib 'call' 'cmp +rax,rcx' 'setl +al' 'movzx +eax,al' 'test +rax,rax' 'je ' 'sub +rax,rcx' 'add +rax,rcx' 'sete +al'

run arith 87
ops arith 'imul +rax,rcx' 'cqo' 'idiv +rcx' 'mov +rax,rdx' 'shl +rax,cl' 'shr +rax,cl' 'sar +rax,cl' \
  'xor +rax,rcx' 'and +rax,rcx' 'or +rax,rcx' 'movabs +rax,0x100000000'

run cmp 91
ops cmp 'setl' 'setle' 'setg' 'setge' 'sete' 'setne'

run f64 175
ops f64 'vaddsd +xmm0,xmm0,xmm1' 'vsubsd' 'vmulsd' 'vdivsd' 'vucomisd +xmm0,xmm1' 'vcvttsd2si +rax,xmm0' \
  'vcvtsi2sd +xmm0,xmm0,rax' 'vmovq +xmm[01],rax' 'vmovsd +QWORD PTR \[rbp-0x' 'seta' 'setae' 'setnp' 'setp'

run loop 21
ops loop 'push +rax' 'pop +rax' 'jmp'

run calls 100
ops calls 'mov +r8,' 'mov +r9,' 'mov +rdi,' 'mov +rsi,' 'mov +rdx,' 'mov +rcx,' 'vmovsd +xmm1,QWORD PTR'

run syscall 33
ops syscall 'mov +r?ax,0x27' 'syscall'

for e in undef_value type_mismatch missing_terminator call_sig block_args no_main; do err "$e"; done

map=$($R tests/rig/fib.rig --map)
echo "$map" | grep -q '"name":"fib","params":\["i64"\],"ret":"i64"' && ok map:fib || bad map:fib "$map"

start=$(date +%s%N); "$T/fib"; end=$(date +%s%N)
echo "{\"bench\":\"fib35\",\"ms\":$(( (end - start) / 1000000 ))}"

exit $fail
