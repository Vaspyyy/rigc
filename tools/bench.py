import json
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
R = os.path.join(ROOT, "build", "rigc")
T = os.path.join(ROOT, "build", "b")
RUN = ["fib", "fib_inline", "saxpy", "dot", "dot_unroll", "loop", "mem", "calls", "calls_inline"]
GATES = {"compile_100k_ms": 100.0, "compile_100k_1t_ms": 100.0}
ROWS = [("compile_100k_ms", "compile 100k lines, all threads (ms)"), ("compile_100k_1t_ms", "compile 100k lines, 1 thread (ms)"),
        ("p1_front_ms", "- 1 thread: scan+lex+parse (ms)"), ("p1_analyze_ms", "- 1 thread: analyze+regalloc (ms)"),
        ("p1_codegen_ms", "- 1 thread: codegen (ms)"), ("p1_io_ms", "- 1 thread: read+link+write (ms)"),
        ("compile_100k_wall_ms", "compile 100k lines, whole process (ms)"), ("compile_100k_warm_wall_ms", "rebuild 100k lines, warm --cache (ms)"),
        ("compile_tiny_ms", "compile tiny file, whole process (ms)"), ("bytes_100k", "output size, 100k lines (bytes)"),
        ("fib_ms", "fib(35) (ms)"), ("fib_inline_ms", "fib(35) with @inline(2) (ms)"), ("saxpy_ms", "saxpy f32x8 (ms)"),
        ("dot_ms", "dot f32x8 (ms)"), ("dot_unroll_ms", "dot with @unroll(8) @reduce (ms)"), ("loop_ms", "integer loop (ms)"),
        ("mem_ms", "load/add/store loop (ms)"), ("calls_ms", "200M calls (ms)"), ("calls_inline_ms", "200M calls with @inline (ms)")]


def best(cmd, n, **kw):
    b, rc = 1e18, 0
    for _ in range(n):
        s = time.perf_counter()
        p = subprocess.run(cmd, **kw)
        b = min(b, time.perf_counter() - s)
        rc = p.returncode
    return b * 1e3, rc


def timed(cmd, n):
    bt, bl = 1e18, None
    for _ in range(n):
        p = subprocess.run(cmd + ["--time"], stderr=subprocess.PIPE, text=True)
        if p.returncode: return None, p.stderr.strip()
        j = json.loads(p.stderr.strip().splitlines()[-1])
        if j["us"]["total"] < bt: bt, bl = j["us"]["total"], j
    return bl, ""


def norm(us):
    g = lambda k: us.get(k, 0) / 1e3
    return {"p1_front_ms": g("scan") + g("lex") + g("parse"), "p1_analyze_ms": g("analyze"), "p1_codegen_ms": g("codegen"),
            "p1_io_ms": g("read") + g("elf") + g("link") + g("write")}


def main():
    args = sys.argv[1:]
    save = args[args.index("--save") + 1] if "--save" in args else None
    cmp_ = args[args.index("--compare") + 1] if "--compare" in args else None
    os.makedirs(T, exist_ok=True)
    res, fail = {}, 0

    def rec(name, val, ok=True, **extra):
        nonlocal fail
        res[name] = val if ok else None
        if not ok: fail = 1
        print(json.dumps({"bench": name, "value": val, "ok": ok, **extra}, separators=(",", ":")), flush=True)

    g = os.path.join(T, "g100k.rig")
    exe = os.path.join(T, "g100k")
    with open(g, "w") as f:
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "gen.py"), "100000", "1"], stdout=f, check=True)
    mt = subprocess.run([R, g, "-o", exe, "--threads", "1"], stderr=subprocess.DEVNULL).returncode == 0
    bl, errtxt = timed([R, g, "-o", exe], 25)
    if not bl: rec("compile_100k_ms", None, False, got=errtxt)
    else:
        rc = subprocess.run([exe]).returncode
        rec("compile_100k_ms", bl["us"]["total"] / 1e3, rc == 0, threads=bl.get("threads", 1), lines=bl["lines"], fns=bl["fns"])
        b1 = timed([R, g, "-o", exe, "--threads", "1"], 25)[0] if mt else bl
        rec("compile_100k_1t_ms", b1["us"]["total"] / 1e3, phases_us=b1["us"])
        res.update(norm(b1["us"]))
        rec("bytes_100k", bl["bytes"])
        rec("compile_100k_wall_ms", best([R, g, "-o", exe], 25)[0])
        c = os.path.join(T, "g100k.cache")
        if os.path.exists(c): os.remove(c)
        p = subprocess.run([R, g, "-o", exe, "--cache", c], stderr=subprocess.PIPE)
        if p.returncode == 0 and os.path.exists(c):
            w, _ = best([R, g, "-o", exe, "--cache", c], 25)
            rec("compile_100k_warm_wall_ms", w, subprocess.run([exe]).returncode == 0)

    tiny = os.path.join(ROOT, "tests", "rig", "exit42.rig")
    n = 500
    s = time.perf_counter()
    for _ in range(n): subprocess.run([R, tiny, "-o", os.path.join(T, "tiny")])
    rec("compile_tiny_ms", (time.perf_counter() - s) / n * 1e3)

    for name in RUN:
        srcp = os.path.join(ROOT, "bench", name + ".rig")
        if not os.path.exists(srcp): continue
        ex = os.path.join(T, name)
        p = subprocess.run([R, srcp, "-o", ex], stderr=subprocess.PIPE, text=True)
        if p.returncode: rec(name + "_ms", None, False, got=p.stderr.strip()); continue
        ms, rc = best([ex], 7)
        rec(name + "_ms", ms, rc == 0, exit=rc)

    for k, lim in GATES.items():
        if res.get(k) is not None and res[k] >= lim:
            print(json.dumps({"gate": k, "ok": False, "limit": lim, "got": res[k]}, separators=(",", ":")))
            fail = 1
    if save:
        with open(save, "w") as f: json.dump(res, f, indent=0, sort_keys=True)
    if cmp_:
        with open(cmp_) as f: old = json.load(f)
        if "p1_front_ms" not in old and "phase_parse_ms" in old:
            old.update({"p1_front_ms": old["phase_parse_ms"], "p1_analyze_ms": old["phase_analyze_ms"], "p1_codegen_ms": old["phase_codegen_ms"],
                        "p1_io_ms": old["phase_read_ms"] + old.get("phase_elf_ms", 0) + old["phase_write_ms"], "compile_100k_1t_ms": old["compile_100k_ms"]})
        print("| bench | before | after | speedup |")
        print("|---|---|---|---|")
        for k, label in ROWS:
            a, b = old.get(k), res.get(k)
            if a is None: a = old.get(k.replace("_inline", "").replace("_unroll", "").replace("_warm", ""))
            f = (lambda v: "-" if v is None else (f"{v:,.0f}" if k.startswith("bytes") else f"{v:.2f}"))
            sp = "-" if a is None or b is None or not b else f"{a / b:.1f}x"
            print(f"| {label} | {f(a)} | {f(b)} | {sp} |")
    print(json.dumps({"bench": "all", "ok": not fail}, separators=(",", ":")))
    sys.exit(fail)


if __name__ == "__main__":
    main()
