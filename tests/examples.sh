#!/bin/sh
set -u
cd "$(dirname "$0")/.."
R=${RIGC:-build/rigc}
T=build/t
X="$T/ex"
mkdir -p "$X"
fail=0
ok() { echo "{\"test\":\"$1\",\"ok\":true}"; }
bad() { echo "{\"test\":\"$1\",\"ok\":false,\"got\":\"$(printf '%s' "$2" | tr '\n"\\' ' __')\"}"; fail=1; }
dis() { objdump -D -b binary -m i386:x86-64 -M intel --start-address=128 "$1"; }
norm() { LC_ALL=C sort -t: -k1,1 -k2,2n; }

cat > "$X/ttydrive.py" <<'EOF'
import os, pty, sys, time, select, termios, struct, fcntl
key = sys.argv[1].encode().decode('unicode_escape').encode('latin1')
delay = float(sys.argv[2])
needle = sys.argv[3].encode()
argv = sys.argv[4:]
pid, fd = pty.fork()
if pid == 0:
    os.execv(argv[0], argv)
fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack('HHHH', 30, 100, 0, 0))
out = b''
t0 = time.time()
sent = False
while True:
    r, _, _ = select.select([fd], [], [], 0.05)
    if r:
        try:
            d = os.read(fd, 65536)
        except OSError:
            break
        if not d:
            break
        out += d
    if not sent and time.time() - t0 > delay:
        os.write(fd, key)
        sent = True
    if time.time() - t0 > delay + 5:
        os.kill(pid, 9)
        break
_, st = os.waitpid(pid, 0)
code = os.WEXITSTATUS(st) if os.WIFEXITED(st) else -os.WTERMSIG(st)
want = termios.ICANON | termios.ECHO | termios.ISIG
try:
    restored = int((termios.tcgetattr(fd)[3] & want) == want)
except termios.error:
    restored = -1
print("code=%d restored=%d has=%d cursor=%d" % (code, restored, int(needle in out), int(b'\x1b[?25h' in out)))
EOF

F="$T/seekfix"
rm -rf "$F"
mkdir -p "$F/sub/deeper" "$F/.git/objects" "$F/empty_dir"
printf 'needle on the first line\nmiddle\nlast line has needle' > "$F/a.txt"
printf 'zzz\nneedle and needle twice\n\n' > "$F/sub/b.txt"
printf 'x\r\nfoo needle\r\nbar\r\n' > "$F/sub/deeper/crlf.txt"
printf '123456789012345678901234567890needle across 32\n%s\nab needle\n' "$(printf '%060d' 0)" > "$F/sub/deeper/span.txt"
printf 'needle in git config\n' > "$F/.git/config"
printf 'needle in git object\n' > "$F/.git/objects/x"
printf 'needle\000binary\nneedle again\n' > "$F/bin.dat"
printf 'no match here\n' > "$F/nomatch.txt"
: > "$F/empty.txt"
printf 'needle in a file with a space\n' > "$F/sp ace.txt"
ln -s a.txt "$F/link.txt"
ln -s sub "$F/linkdir"
python3 -c '
import sys
with open(sys.argv[1], "w") as f:
    for i in range(3000):
        f.write(("w%d " % i) * (i % 23) + ("needle" if i % 7 == 3 else "hay") + "\n")
' "$F/sub/big.txt"

for cfg in base r0 t3; do
  case $cfg in
    base) flags="" ;;
    r0) flags="--regs 0" ;;
    t3) flags="--threads 3 --chunk 1" ;;
  esac
  D="$X/$cfg"
  mkdir -p "$D"
  for p in life pulse seek; do
    if $R "examples/$p.rig" -o "$D/$p" $flags 2>"$D/$p.err"; then ok "ex:$p:$cfg:compile"; else bad "ex:$p:$cfg:compile" "$(cat "$D/$p.err")"; fi
  done

  for a in "--frames 100 --size 64x48 --seed 1" "--frames 37 --size 96x20 --seed 12345" "--frames 4 --size 32x8 --pattern glider --dump"; do
    got=$("$D/life" --headless $a 2>&1); code=$?
    want=$(python3 tools/life_ref.py --headless $a)
    [ "$code" = 0 ] && [ "$got" = "$want" ] && ok "ex:life:$cfg:ref:$a" || bad "ex:life:$cfg:ref:$a" "$code $got / $want"
  done
  "$D/life" --headless --frames 0 --size 32x8 --pattern glider --dump > "$X/g0.txt"
  "$D/life" --headless --frames 4 --size 32x8 --pattern glider --dump > "$X/g4.txt"
  r=$(python3 -c '
import sys
def cells(p):
    rows = open(p).read().split("\n")[1:]
    return {(x, y) for y, r in enumerate(rows) for x, c in enumerate(r) if c == "#"}
a, b = cells(sys.argv[1]), cells(sys.argv[2])
print("ok" if len(a) == 5 and b == {(x + 1, y + 1) for x, y in a} else "bad %r %r" % (sorted(a), sorted(b)))
' "$X/g0.txt" "$X/g4.txt")
  [ "$r" = ok ] && ok "ex:life:$cfg:glider" || bad "ex:life:$cfg:glider" "$r"
  "$D/life" --size 33x8 --headless 2>/dev/null; code=$?
  [ "$code" = 2 ] && ok "ex:life:$cfg:usage" || bad "ex:life:$cfg:usage" "$code"
  r=$(python3 -I "$X/ttydrive.py" q 0.4 "| q quits" "$D/life")
  [ "$r" = "code=0 restored=1 has=1 cursor=1" ] && ok "ex:life:$cfg:tty_q" || bad "ex:life:$cfg:tty_q" "$r"
  r=$(python3 -I "$X/ttydrive.py" '\x03' 0.4 "| q quits" "$D/life" --size 32x10)
  [ "$r" = "code=0 restored=1 has=1 cursor=1" ] && ok "ex:life:$cfg:tty_ctrlc" || bad "ex:life:$cfg:tty_ctrlc" "$r"

  js=$("$D/pulse" --once --interval 100); code=$?
  r=$(printf '%s' "$js" | python3 -c '
import json, os, sys
d = json.loads(sys.stdin.read())
keys = ["cpu_pct", "mem_total_kb", "mem_avail_kb", "load1", "procs", "top"]
assert all(k in d for k in keys), "keys"
assert 0 <= d["cpu_pct"] <= 100 * os.cpu_count(), "cpu"
mt = [int(l.split()[1]) for l in open("/proc/meminfo") if l.startswith("MemTotal:")][0]
assert d["mem_total_kb"] == mt, "memtotal"
assert 0 < d["mem_avail_kb"] <= mt, "memavail"
assert d["load1"] >= 0, "load"
n = sum(1 for e in os.listdir("/proc") if e.isdigit())
assert d["procs"] > 0 and abs(d["procs"] - n) <= max(3, n // 10), "procs %d vs %d" % (d["procs"], n)
t = d["top"]
assert 0 < len(t) <= 10, "top len"
for e in t:
    assert set(e) == {"pid", "comm", "cpu_pct", "rss_kb"}, "entry keys"
    assert e["pid"] > 0 and e["cpu_pct"] >= 0 and e["rss_kb"] >= 0, "entry vals"
assert all(t[i]["cpu_pct"] >= t[i + 1]["cpu_pct"] for i in range(len(t) - 1)), "sorted"
print("ok")
' 2>&1)
  [ "$code" = 0 ] && [ "$r" = ok ] && ok "ex:pulse:$cfg:once" || bad "ex:pulse:$cfg:once" "$code $r $js"
  sh -c 'i=0; while [ $i -lt 3000000 ]; do i=$((i+1)); done' & spin=$!
  js=$("$D/pulse" --once --interval 300)
  kill $spin 2>/dev/null; wait $spin 2>/dev/null
  r=$(printf '%s' "$js" | python3 -c '
import json, sys
d = json.loads(sys.stdin.read())
t = d["top"][0]
print("ok" if t["cpu_pct"] > 30 and d["cpu_pct"] > 0 else "bad %r" % t)
' "$spin" 2>&1)
  [ "$r" = ok ] && ok "ex:pulse:$cfg:busy" || bad "ex:pulse:$cfg:busy" "$r"
  "$D/pulse" --interval 0 2>/dev/null; code=$?
  [ "$code" = 2 ] && ok "ex:pulse:$cfg:usage" || bad "ex:pulse:$cfg:usage" "$code"
  r=$(python3 -I "$X/ttydrive.py" '\x03' 0.5 "COMMAND" "$D/pulse" --interval 150)
  [ "$r" = "code=0 restored=1 has=1 cursor=1" ] && ok "ex:pulse:$cfg:tty" || bad "ex:pulse:$cfg:tty" "$r"

  for pat in needle 'needle across' 'e' 'hay' 'w12 w12'; do
    got=$("$D/seek" "$pat" "$F" | norm); code=$?
    "$D/seek" "$pat" "$F" >/dev/null; code=$?
    want=$(LC_ALL=C grep -rn -F --exclude-dir=.git -I -- "$pat" "$F" | norm)
    [ "$code" = 0 ] && [ "$got" = "$want" ] && ok "ex:seek:$cfg:fix:$pat" || bad "ex:seek:$cfg:fix:$pat" "$code $(printf '%s' "$got" | head -c 300) / $(printf '%s' "$want" | head -c 300)"
  done
  got=$(cd "$F" && "$OLDPWD/$D/seek" needle | norm)
  want=$(cd "$F" && LC_ALL=C grep -rn -F --exclude-dir=.git -I needle | norm)
  [ "$got" = "$want" ] && ok "ex:seek:$cfg:cwd" || bad "ex:seek:$cfg:cwd" "$got / $want"
  got=$("$D/seek" needle "$F" | head -n 1)
  [ "$got" = "$F/a.txt:1:needle on the first line" ] && ok "ex:seek:$cfg:order" || bad "ex:seek:$cfg:order" "$got"
  "$D/seek" needle "$F" | grep -q -e '\.git' -e 'bin\.dat' -e 'link' && bad "ex:seek:$cfg:skips" "skipped file printed" || ok "ex:seek:$cfg:skips"
  n=$("$D/seek" needle "$F" | grep -c 'needle and needle twice')
  [ "$n" = 1 ] && ok "ex:seek:$cfg:twice_once" || bad "ex:seek:$cfg:twice_once" "$n"
  "$D/seek" 'no_such_pattern_qq' "$F" >/dev/null; code=$?
  [ "$code" = 1 ] && ok "ex:seek:$cfg:exit1" || bad "ex:seek:$cfg:exit1" "$code"
  "$D/seek" needle "$F/does_not_exist" >/dev/null 2>&1; code=$?
  [ "$code" = 2 ] && ok "ex:seek:$cfg:exit2" || bad "ex:seek:$cfg:exit2" "$code"
  "$D/seek" >/dev/null 2>&1; code=$?
  [ "$code" = 2 ] && ok "ex:seek:$cfg:usage" || bad "ex:seek:$cfg:usage" "$code"
  got=$("$D/seek" thr_parallel_for "$PWD/std" | norm)
  want=$(LC_ALL=C grep -rn -F --exclude-dir=.git -I thr_parallel_for "$PWD/std" | norm)
  [ -n "$got" ] && [ "$got" = "$want" ] && ok "ex:seek:$cfg:repo_std" || bad "ex:seek:$cfg:repo_std" "$got / $want"
  got=$("$D/seek" '%i' . | norm)
  want=$(LC_ALL=C grep -rn -F --exclude-dir=.git -I '%i' . | norm)
  [ -n "$got" ] && [ "$got" = "$want" ] && ok "ex:seek:$cfg:repo" || bad "ex:seek:$cfg:repo" "$(printf '%s\n' "$got" | wc -l) vs $(printf '%s\n' "$want" | wc -l) lines"
  a=$("$D/seek" needle "$F" | md5sum); b=$("$D/seek" needle "$F" | md5sum)
  [ "$a" = "$b" ] && ok "ex:seek:$cfg:deterministic" || bad "ex:seek:$cfg:deterministic" differs
done

dis "$X/base/life" | grep -q 'vpcmpeqb' && ok ex:life:vpcmpeqb || bad ex:life:vpcmpeqb missing
dis "$X/base/life" | grep -q 'vpaddb' && ok ex:life:vpaddb || bad ex:life:vpaddb missing
dis "$X/base/seek" | grep -q 'vpmovmskb' && ok ex:seek:vpmovmskb || bad ex:seek:vpmovmskb missing
for p in life pulse seek; do
  dis "$X/base/$p" | grep -qE '\s((add|sub|mul|div)(sd|ss|ps)|movsd|movss|movaps|movups|ucomisd|cvtsi2sd|cvttsd2si|cvtss2sd|cvtsd2ss|movq|movd|broadcastss)\s' \
    && bad "ex:$p:no_legacy_sse" "legacy SSE found" || ok "ex:$p:no_legacy_sse"
done

exit $fail
