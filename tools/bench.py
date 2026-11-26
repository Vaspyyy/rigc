import json
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
R = os.path.join(ROOT, "build", "rigc")
T = os.path.join(ROOT, "build", "b")
RUN = ["fib", "fib_inline", "saxpy", "dot", "dot_unroll", "loop", "mem", "calls", "calls_inline"]
GATES = {"compile_100k_ms": 100.0}


def best(cmd, n, **kw):
    b, rc = 1e18, 0
    for _ in range(n):
        s = time.perf_counter()
        p = subprocess.run(cmd, **kw)
        b = min(b, time.perf_counter() - s)
        rc = p.returncode
    return b * 1e3, rc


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
    with open(g, "w") as f:
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "gen.py"), "100000", "1"], stdout=f, check=True)
    bt, bl = 1e18, None
    for _ in range(15):
        p = subprocess.run([R, g, "-o", os.path.join(T, "g100k"), "--time"], stderr=subprocess.PIPE, text=True)
        if p.returncode: rec("compile_100k_ms", None, False, got=p.stderr.strip()); break
        j = json.loads(p.stderr.strip().splitlines()[-1])
        if j["us"]["total"] < bt: bt, bl = j["us"]["total"], j
    if bl:
        rc = subprocess.run([os.path.join(T, "g100k")]).returncode
        rec("compile_100k_ms", bt / 1e3, rc == 0, phases_us=bl["us"], lines=bl["lines"], fns=bl["fns"])
        for k, v in bl["us"].items():
            if k != "total": res["phase_" + k + "_ms"] = v / 1e3
        res["bytes_100k"] = bl["bytes"]
        w, _ = best([R, g, "-o", os.path.join(T, "g100k")], 15)
        rec("compile_100k_wall_ms", w)
        rec("bytes_100k", bl["bytes"])
        c = os.path.join(T, "g100k.cache")
        if os.path.exists(c): os.remove(c)
        p = subprocess.run([R, g, "-o", os.path.join(T, "g100k"), "--cache", c], stderr=subprocess.PIPE)
        if p.returncode == 0 and os.path.exists(c):
            w, _ = best([R, g, "-o", os.path.join(T, "g100k"), "--cache", c], 15)
            rc = subprocess.run([os.path.join(T, "g100k")]).returncode
            rec("compile_100k_warm_wall_ms", w, rc == 0)

    tiny = os.path.join(ROOT, "tests", "rig", "exit42.rig")
    n = 400
    s = time.perf_counter()
    for _ in range(n): subprocess.run([R, tiny, "-o", os.path.join(T, "tiny")])
    rec("compile_tiny_ms", (time.perf_counter() - s) / n * 1e3)

    for name in RUN:
        srcp = os.path.join(ROOT, "bench", name + ".rig")
        if not os.path.exists(srcp): continue
        exe = os.path.join(T, name)
        p = subprocess.run([R, srcp, "-o", exe], stderr=subprocess.PIPE, text=True)
        if p.returncode: rec(name + "_ms", None, False, got=p.stderr.strip()); continue
        ms, rc = best([exe], 5)
        rec(name + "_ms", ms, rc == 0, exit=rc)

    for k, lim in GATES.items():
        if res.get(k) is not None and res[k] >= lim:
            print(json.dumps({"gate": k, "ok": False, "limit": lim, "got": res[k]}, separators=(",", ":")))
            fail = 1
    if save:
        with open(save, "w") as f: json.dump(res, f, indent=0, sort_keys=True)
    if cmp_:
        with open(cmp_) as f: old = json.load(f)
        print("| bench | before | after | speedup |")
        print("|---|---|---|---|")
        for k in res:
            a, b = old.get(k), res.get(k)
            if k.endswith("_inline_ms") or k.endswith("_unroll_ms"):
                a = old.get(k.replace("_inline", "").replace("_unroll", "")) if a is None else a
            if a is None or b is None: print(f"| {k} | {'-' if a is None else f'{a:.3f}'} | {'-' if b is None else f'{b:.3f}'} | - |"); continue
            print(f"| {k} | {a:.3f} | {b:.3f} | {a / b:.2f}x |")
    print(json.dumps({"bench": "all", "ok": not fail}, separators=(",", ":")))
    sys.exit(fail)


if __name__ == "__main__":
    main()
