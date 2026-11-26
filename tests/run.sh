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
}

ops() {
  name=$1; shift
  dis=$(objdump -D -b binary -m i386:x86-64 -M intel --start-address=120 "$T/$name")
  for want in "$@"; do
    echo "$dis" | grep -qE "$want" && ok "$name:op:$want" || bad "$name:op:$want" "missing"
  done
  echo "$dis" | grep -qE '\s((add|sub|mul|div)(sd|ss|ps)|movsd|movss|movaps|movups|ucomisd|cvtsi2sd|cvttsd2si|cvtss2sd|cvtsd2ss|movq|movd|broadcastss)\s' \
    && bad "$name:no_legacy_sse" "legacy SSE found" || ok "$name:no_legacy_sse"
}

err() {
  name=$1 code_want=${2:-$1}
  out=$($R "tests/err/$name.rig" -o "$T/err_$name" 2>&1); code=$?
  [ "$code" = 1 ] && echo "$out" | grep -q "\"err\":\"$code_want\"" && ok "err:$name" || bad "err:$name" "$out"
}

run exit42 42
size=$(wc -c < "$T/exit42")
[ "$size" -lt 2048 ] && ok exit42:size || bad exit42:size "$size"
readelf -h "$T/exit42" | grep -q 'Advanced Micro Devices X86-64' && ok exit42:machine || bad exit42:machine readelf
readelf -l "$T/exit42" | grep -q 'LOAD' && ok exit42:load || bad exit42:load readelf
ops exit42 'push +rbp' 'mov +rbp,rsp' 'mov +rax,0x2a' 'leave' 'ret' 'mov +eax,0xe7' 'syscall'

run fib 1
ops fib 'push +rbx' 'pop +rbx' 'mov +rbx,rax' 'call' 'cmp +r(bx|1[2-5]),0x2' 'jge ' 'sub +r[a-z0-9]+,0x1' 'add +r[a-z0-9]+,r[a-z0-9]+' 'sete +al'

run arith 87
ops arith 'imul +r[a-z0-9]+,r[a-z0-9]+,0x6' 'cqo' 'idiv +rcx' 'mov +rax,rdx' 'shl +rax,cl' 'shr +rax,cl' 'sar +rax,cl' \
  'xor +r[a-z0-9]+,0xff' 'and +r[a-z0-9]+,0xf0' 'or +r[a-z0-9]+,0x5' 'movabs +r[a-z0-9]+,0x100000000'

run cmp 91
ops cmp 'setl' 'setle' 'setg' 'setge' 'sete' 'setne'

run f64 175
ops f64 'vaddsd +xmm0,xmm0,xmm1' 'vsubsd' 'vmulsd' 'vdivsd' 'vucomisd +xmm0,xmm1' 'vcvttsd2si +rax,xmm0' \
  'vcvtsi2sd +xmm0,xmm0,rax' 'vmovq +xmm[01],r11' 'vmovaps +xmm(8|9|1[0-5]),xmm0' 'seta' 'setae' 'setnp' 'setp'

run loop 21
ops loop 'jmp' 'cmp +r[a-z0-9]+,r[a-z0-9]+' 'mov +rax,r[a-z0-9]+' 'mov +r[a-z0-9]+,rax'

run calls 100
ops calls 'mov +r8,' 'mov +r9,' 'mov +rdi,' 'mov +rsi,' 'mov +rdx,' 'mov +rcx,' 'vmovq +xmm1,r11'

run syscall 33
ops syscall 'mov +r?ax,0x27' 'syscall'

run hello 0 hello
ops hello 'lea +rax,\[rip\+0x' 'syscall'

run mmap 48
ops mmap 'mov +r10,' 'mov +r8,' 'mov +r9,' 'mov +rax,QWORD PTR \[rcx\]' 'mov +QWORD PTR \[rcx\],rax'

run soa_fma 136
ops soa_fma 'vmovaps +ymm0,YMMWORD PTR \[rcx\]' 'vmovaps +YMMWORD PTR \[rcx\],ymm0' 'vfmadd231ps +ymm0,ymm1,ymm2' \
  'vbroadcastss +ymm0,xmm0' 'vaddps +ymm0,ymm0,ymm1' 'vmovups +ymm0,YMMWORD PTR \[rcx\]' 'vmovups +YMMWORD PTR \[rcx\],ymm0' 'lea +rax,\[rsp\+0x' 'and +rax,0xffffffffffffffc0' \
  'add +rax,0x40' 'vmovaps +ymm(8|9|1[0-5]),ymm0' 'vmovaps +ymm[012],ymm(8|9|1[0-5])' 'vmovss +DWORD PTR \[rcx\],xmm0' 'vmovss +xmm0,DWORD PTR \[rcx\]' 'vcvtsd2ss +xmm0,xmm0,xmm0' 'vcvtss2sd +xmm0,xmm0,xmm0'

run scalar_vec 40
ops scalar_vec 'vfmadd231sd +xmm0,xmm1,xmm2' 'vfmadd231ss +xmm0,xmm1,xmm2' 'vsubss' 'vmulss' 'vdivss' 'vdivps +ymm0,ymm0,ymm1' \
  'vmulps +ymm0,ymm0,ymm1' 'vsubps +ymm0,ymm0,ymm1'

run regalloc 224
ops regalloc 'push +r1[2-5]' 'mov +QWORD PTR \[rbp-0x' 'vmovsd +QWORD PTR \[rbp-0x' 'vmovups +YMMWORD PTR \[rbp-0x' \
  'mov +r(si|di|8|9|10),rax'

run vecswap 12
ops vecswap 'vmovaps +ymm0,ymm(8|9|1[0-5])' 'vmovaps +ymm(8|9|1[0-5]),ymm0'

run aluregs 34
ops aluregs 'imul +r[a-z0-9]+,r[a-z0-9]+$' 'xor +r[a-z0-9]+,r[a-z0-9]+$' 'and +r[a-z0-9]+,r[a-z0-9]+$' 'or +r[a-z0-9]+,r[a-z0-9]+$' 'sub +r[a-z0-9]+,r[a-z0-9]+$'

run fcmpbr 20
ops fcmpbr 'vucomisd' 'ja ' 'jae ' 'jb ' 'jbe '
objdump -D -b binary -m i386:x86-64 -M intel --start-address=120 "$T/fcmpbr" | grep -qE '\s(set[a-z]+|test)\s' && bad fcmpbr:fused "setcc/test left" || ok fcmpbr:fused

run atomics 140
ops atomics 'lock xadd QWORD PTR \[rcx\],rax' 'lock cmpxchg QWORD PTR \[rcx\],rdx' 'xchg +QWORD PTR \[rcx\],rax' 'mfence' \
  'call +r11' 'lea +rax,\[rip'

run threads 0
ops threads 'mov +rdi,0x350f00' 'mov +rax,0x38' 'xor +ebp,ebp' 'call +rax' 'call +r11'
fails=0
for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do timeout 10 "$T/threads"; [ $? = 0 ] || fails=$((fails+1)); done
[ "$fails" = 0 ] && ok threads:stress20 || bad threads:stress20 "$fails failures"

run narrow 0
ops narrow 'movzx +eax,BYTE PTR \[rcx\]' 'mov +eax,DWORD PTR \[rcx\]' 'mov +BYTE PTR \[rcx\],al' 'mov +DWORD PTR \[rcx\],eax'

run uring 0 "hello from io_uring"
[ "$(cat "$T/uring.txt")" = "rigc ring!" ] && ok uring:file || bad uring:file "$(cat "$T/uring.txt")"
fails=0
for i in 1 2 3 4 5 6 7 8 9 10; do "$T/uring" >/dev/null; [ $? = 0 ] || fails=$((fails+1)); done
[ "$fails" = 0 ] && ok uring:stress10 || bad uring:stress10 "$fails failures"

run contracts 156
ops contracts 'mov +rdi,0x86' 'mov +rax,0xe7'
for t in contract_req_fail:require:safe_div contract_ens_fail:ensure:bad_abs; do
  n=${t%%:*}; rest=${t#*:}; kind=${rest%%:*}; fn=${rest#*:}
  $R "tests/rig/$n.rig" -o "$T/$n" 2>/dev/null
  e=$("$T/$n" 2>&1 >/dev/null); c=$?
  [ "$c" = 134 ] && [ "$e" = "{\"contract\":\"$kind\",\"fn\":\"$fn\",\"check\":0}" ] && ok "contract:$n" || bad "contract:$n" "exit $c $e"
done
$R tests/rig/contract_ens_fail.rig -o "$T/nocontracts" --no-contracts && "$T/nocontracts"; c=$?
[ "$c" = 251 ] && ok contract:no_contracts || bad contract:no_contracts "exit $c"
map=$($R tests/rig/contracts.rig --map)
echo "$map" | grep -q '"name":"safe_div"[^}]*"effects":\["pure","no_syscall","no_alloc","leaf"\],"does":\[\],"require":1,"ensure":1' && ok map:effects || bad map:effects "$map"
echo "$map" | grep -q '"name":"main"[^}]*"does":\["call"\]' && ok map:does || bad map:does "$map"
err effect_violation
err effect_violation_pure effect_violation
err unknown_effect

if command -v spirv-val >/dev/null; then
  for k in kernels e2e; do
    if $R "tests/gpu/$k.rig" -o "$T/gpu_$k" --spirv "$T/$k.spv" 2>"$T/$k.err" && spirv-val --target-env vulkan1.2 "$T/$k.spv" 2>"$T/$k.val"; then
      ok "spirv_val:$k"
    else bad "spirv_val:$k" "$(cat "$T/$k.err" "$T/$k.val" | head -3)"; fi
  done
else echo '{"test":"spirv_val","skipped":"spirv-val not installed"}'; fi
if [ -f /usr/include/vulkan/vulkan.h ] && make -s build/rigvk >/dev/null 2>&1 && command -v vulkaninfo >/dev/null && vulkaninfo --summary >/dev/null 2>&1; then
  fails=0
  for i in 1 2 3 4 5; do timeout 60 "$T/gpu_e2e"; c=$?; [ "$c" = 12 ] || fails=$((fails+1)); done
  [ "$fails" = 0 ] && ok gpu:e2e5 || bad gpu:e2e5 "$fails failures (last exit $c)"
else echo '{"test":"gpu:e2e","skipped":"no vulkan headers/device"}'; fi
err not_in_kernel
err kernel_sig
err kernel_cfg
err call_sig_kernel call_sig

prof() {
  name=$1 want=$2
  out=$($R "tests/rig/$name.rig" -o "$T/prof_$name" --profile-json 2>&1)
  echo "$out" | grep -q "^{\"exit\":$want," && ok "profile:$name:exit" || bad "profile:$name:exit" "$out"
  echo "$out" | grep -qE '"task_clock_ns":[1-9][0-9]*' && ok "profile:$name:task_clock" || bad "profile:$name:task_clock" "$out"
  for c in cycles instructions branch_misses l1d_read_miss; do
    echo "$out" | grep -qE "\"counters\":\{.*\"$c\":[0-9]+|\"unavailable\":\{.*\"$c\":\"" && ok "profile:$name:$c" || bad "profile:$name:$c" "$out"
  done
  echo "$out" | grep -qE '"ipc":(null|[0-9.]+)' && ok "profile:$name:ipc" || bad "profile:$name:ipc" "$out"
}
prof loop 21
prof threads 0

err import_not_found
err call_sig_spawn call_sig

for e in use_not_dominated undef_value type_mismatch missing_terminator call_sig block_args no_main undef_soa undef_field bad_op_type; do err "$e"; done

map=$($R tests/rig/fib.rig --map)
echo "$map" | grep -q '"name":"fib","params":\["i64"\],"ret":"i64"' && ok map:fib || bad map:fib "$map"

map=$($R tests/rig/soa_fma.rig --map)
echo "$map" | grep -q '"soa":\[{"name":"Bodies","cap":16,"size":128,"fields":\[{"name":"px","type":"f32","off":0,"bytes":64},{"name":"vx","type":"f32","off":64,"bytes":64}\]}\]' && ok map:soa || bad map:soa "$map"

for seed in 2 3; do
  python3 tools/gen.py 10000 $seed > "$T/gen$seed.rig"
  if $R "$T/gen$seed.rig" -o "$T/gen$seed" 2>"$T/gen$seed.err"; then
    "$T/gen$seed"; c=$?
    [ "$c" = 0 ] && ok "gen10k:seed$seed" || bad "gen10k:seed$seed" "exit $c"
  else bad "gen10k:seed$seed" "$(cat "$T/gen$seed.err")"; fi
done

start=$(date +%s%N); "$T/fib"; end=$(date +%s%N)
echo "{\"bench\":\"fib35\",\"ms\":$(( (end - start) / 1000000 ))}"

exit $fail
