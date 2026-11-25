#!/bin/sh
set -u
T=build/t
mkdir -p "$T"
fail=0
ok() { echo "{\"test\":\"$1\",\"ok\":true}"; }
bad() { echo "{\"test\":\"$1\",\"ok\":false,\"got\":\"$2\"}"; fail=1; }

build/rigc -o "$T/hello" || bad slice1_build "rigc exited nonzero"

got=$("$T/hello"); code=$?
[ "$got" = "hello" ] && ok slice1_stdout || bad slice1_stdout "$got"
[ "$code" = 42 ] && ok slice1_exit || bad slice1_exit "$code"

size=$(wc -c < "$T/hello")
[ "$size" -lt 2048 ] && ok slice1_size || bad slice1_size "$size"

readelf -h "$T/hello" | grep -q 'Advanced Micro Devices X86-64' && ok slice1_machine || bad slice1_machine "readelf -h"
readelf -l "$T/hello" | grep -q 'LOAD' && ok slice1_load || bad slice1_load "readelf -l"

dis=$(objdump -D -b binary -m i386:x86-64 -M intel --start-address=120 --stop-address=152 "$T/hello")
for want in 'mov    eax,0x1' 'mov    edi,0x1' 'lea    rsi,\[rip+0x' 'mov    edx,0x6' 'syscall' 'mov    eax,0x3c' 'mov    edi,0x2a'; do
  echo "$dis" | grep -q "$want" && ok "slice1_op:$want" || bad "slice1_op:$want" "missing"
done

exit $fail
