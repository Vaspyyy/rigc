import random
import sys

VARS = ["x", "y", "z", "c0", "c1", "c2"]
MIXED = len(sys.argv) > 3 and sys.argv[3] == "mixed"
OPS = ["add", "sub", "xor", "mul", "and", "or"]


class Gen:
    def __init__(s, r):
        s.r, s.n, s.t, s.blocks = r, 0, 0, []

    def lbl(s):
        s.n += 1
        return f"b{s.n}"

    def tmp(s):
        s.t += 1
        return f"%t{s.t}"

    def start(s, label, args=True):
        s.cur: list = [f"{label}(" + ", ".join(f"%{v}_{label}: i64" for v in VARS) + "):"]
        s.names = {v: f"%{v}_{label}" for v in VARS}

    def args(s, over=None):
        n = dict(s.names)
        if over:
            n.update(over)
        return "(" + ", ".join(n[v] for v in VARS) + ")"

    def finish(s, term):
        s.cur.append("  " + term)
        s.blocks.append(s.cur)
        s.cur = None

    def opnd(s):
        r = s.r
        return r.choice([s.names[r.choice(["x", "y", "z"])], f"{r.randint(-9, 99)}:i64"])

    def assign(s):
        r = s.r
        v = r.choice(["x", "y", "z"])
        op = r.choice(OPS)
        b = s.opnd() if op != "mul" else f"{r.randint(-5, 9)}:i64"
        t = s.tmp()
        s.cur.append(f"  {t}: i64 = {op}.i64 {s.names[r.choice(['x', 'y', 'z'])]}, {b}")
        if r.random() < 0.3:
            t2 = s.tmp()
            s.cur.append(f"  {t2}: i64 = shr.i64 {t}, {r.randint(1, 13)}:i64")
            t = t2
        s.names[v] = t

    def cond(s):
        r = s.r
        a = s.names[r.choice(["x", "y", "z"])]
        m = s.tmp()
        s.cur.append(f"  {m}: i64 = and.i64 {a}, {r.choice([1, 3, 7, 15])}:i64")
        c = s.tmp()
        s.cur.append(f"  {c}: bool = {r.choice(['eq', 'ne', 'lt', 'gt'])}.i64 {m}, {r.randint(0, 7)}:i64")
        return c

    def stmts(s, depth, loops):
        r = s.r
        n = r.randint(1, 4)
        for _ in range(n):
            k = r.random()
            if k < 0.35 or depth > 3:
                s.assign()
            elif k < 0.6:
                if s.gen_if(depth, loops):
                    return True
            elif k < 0.68 and len(loops) < 2:
                s.gen_hl(depth, loops)
            elif k < 0.8 and len(loops) < 3:
                s.gen_loop(depth, loops)
            elif loops:
                s.jump(loops)
                return True
            else:
                s.assign()
        return False

    def jump(s, loops):
        r = s.r
        k = r.random()
        if k < 0.4:
            h, ex, cont, d, direct = r.choice(loops)
            s.finish(f"br {ex}{s.args()}")
        elif k < 0.75:
            h, ex, cont, d, direct = r.choice(loops)
            if direct is None:
                direct = r.random() < 0.5
            if not direct:
                s.finish(f"br {cont}{s.args()}")
            else:
                t = s.tmp()
                s.cur.append(f"  {t}: i64 = add.i64 {s.names['c' + str(d)]}, 1:i64")
                s.finish(f"br {h}{s.args({'c' + str(d): t})}")
        else:
            t = s.tmp()
            s.cur.append(f"  {t}: i64 = xor.i64 {s.names['x']}, {s.names['y']}")
            s.finish(f"ret {t}")

    def gen_if(s, depth, loops):
        c = s.cond()
        a, b, j = s.lbl(), s.lbl(), s.lbl()
        s.finish(f"br {c}, {a}{s.args()}, {b}{s.args()}")
        s.start(a)
        ea = s.stmts(depth + 1, loops)
        if not ea:
            s.finish(f"br {j}{s.args()}")
        s.start(b)
        eb = s.stmts(depth + 1, loops)
        if not eb:
            s.finish(f"br {j}{s.args()}")
        if ea and eb:
            return True
        s.start(j)
        return False

    def gen_hl(s, depth, loops):
        r = s.r
        d = len(loops)
        cv, iv = "c" + str(d), "c" + str(d + 1)
        h, w, ih, ib, ex = s.lbl(), s.lbl(), s.lbl(), s.lbl(), s.lbl()
        s.finish(f"br {h}{s.args({cv: '0:i64'})}")
        s.start(h)
        c = s.tmp()
        s.cur.append(f"  {c}: bool = lt.i64 {s.names[cv]}, {r.randint(1, 4)}:i64")
        s.finish(f"br {c}, {w}{s.args()}, {ex}{s.args()}")
        s.start(w)
        s.assign()
        s.finish(f"br {ih}{s.args({iv: '0:i64'})}")
        s.start(ih)
        k = s.tmp()
        s.cur.append(f"  {k}: bool = lt.i64 {s.names[iv]}, {r.randint(1, 4)}:i64")
        t = s.tmp()
        s.cur.append(f"  {t}: i64 = add.i64 {s.names[cv]}, 1:i64")
        s.finish(f"br {k}, {ib}{s.args()}, {h}{s.args({cv: t})}")
        s.start(ib)
        s.assign()
        if r.random() < 0.4:
            cc = s.cond()
            b2 = s.lbl()
            s.finish(f"br {cc}, {ex}{s.args()}, {b2}{s.args()}")
            s.start(b2)
        if r.random() < 0.5 and depth < 3:
            if s.gen_if(depth + 1, loops + [(h, ex, None, d, True), (ih, ex, None, d + 1, True)]):
                s.start(s.lbl())
                s.assign()
        t2 = s.tmp()
        s.cur.append(f"  {t2}: i64 = add.i64 {s.names[iv]}, 1:i64")
        s.finish(f"br {ih}{s.args({iv: t2})}")
        s.start(ex)

    def gen_loop(s, depth, loops):
        r = s.r
        d = len(loops)
        cv = "c" + str(d)
        h, body, ex, cont = s.lbl(), s.lbl(), s.lbl(), s.lbl()
        s.finish(f"br {h}{s.args({cv: '0:i64'})}")
        s.start(h)
        lim = r.randint(1, 5)
        c = s.tmp()
        s.cur.append(f"  {c}: bool = lt.i64 {s.names[cv]}, {lim}:i64")
        dirx = loops and r.random() < 0.3
        if dirx:
            oh, oex, ocont, od, odir = r.choice(loops)
            t = s.tmp()
            s.cur.append(f"  {t}: i64 = add.i64 {s.names['c' + str(od)]}, 1:i64")
            s.finish(f"br {c}, {body}{s.args()}, {oh}{s.args({'c' + str(od): t})}")
            s.start(body)
            if r.random() < 0.5:
                b2 = s.lbl()
                cc = s.cond()
                s.finish(f"br {cc}, {ex}{s.args()}, {b2}{s.args()}")
                s.start(b2)
        else:
            s.finish(f"br {c}, {body}{s.args()}, {ex}{s.args()}")
            s.start(body)
        style = None if MIXED else r.random() < 0.4
        if not s.stmts(depth + 1, loops + [(h, ex, cont, d, style)]):
            s.finish(f"br {cont}{s.args()}")
        s.start(cont)
        t = s.tmp()
        s.cur.append(f"  {t}: i64 = add.i64 {s.names[cv]}, 1:i64")
        s.finish(f"br {h}{s.args({cv: t})}")
        s.start(ex)


def gen_fn(r, k):
    g = Gen(r)
    out = [f"fn G{k}(%a: i64, %b: i64) -> i64 {{", "entry:", f"  br b0(%a, %b, 1:i64, 0:i64, 0:i64, 0:i64)"]
    g.start("b0")
    if not g.stmts(0, []):
        t = g.tmp()
        g.cur.append(f"  {t}: i64 = mul.i64 {g.names['x']}, 31:i64")
        t2 = g.tmp()
        g.cur.append(f"  {t2}: i64 = add.i64 {t}, {g.names['y']}")
        t3 = g.tmp()
        g.cur.append(f"  {t3}: i64 = xor.i64 {t2}, {g.names['z']}")
        g.finish(f"ret {t3}")
    used = set()
    for b in g.blocks:
        for line in b[1:]:
            for tok in line.replace(",", " ").replace("(", " ").split():
                used.add(tok)
    for b in g.blocks:
        out.extend(b)
    out.append("}")
    return "\n".join(out)


def main():
    seed, nfn = int(sys.argv[1]), int(sys.argv[2])
    r = random.Random(seed)
    src = ['import "std/gpu.rig"', 'import "std/kcpu.rig"', ""]
    for k in range(nfn):
        src.append(gen_fn(r, k))
        src.append("")
    src.append("kernel fn kf(%out: ptr) -> void {")
    src.append("entry:")
    src.append("  %gi: i32 = global_id.i32 0:i64")
    src.append("  %g: i64 = sext.i64 %gi")
    src.append("  %a0: i64 = mul.i64 %g, 7:i64")
    src.append("  %a: i64 = add.i64 %a0, 1:i64")
    src.append("  %b: i64 = xor.i64 %g, 85:i64")
    src.append(f"  %base: i64 = mul.i64 %g, {8 * nfn}:i64")
    src.append("  %p: ptr = ptradd.ptr %out, %base")
    for k in range(nfn):
        src.append(f"  %r{k}: i64 = call G{k}(%a, %b)")
        src.append(f"  %q{k}: ptr = ptradd.ptr %p, {8 * k}:i64")
        src.append(f"  store.i64 %q{k}, %r{k}")
    src.append("  ret")
    src.append("}")
    n = 256 * nfn * 8
    src.append(f"""
fn same(%a: ptr, %b: ptr, %n: i64) -> bool {{
entry:
  br l(0:i64)
l(%i: i64):
  %m: bool = lt.i64 %i, %n
  br %m, c(%i), yes
c(%j: i64):
  %pa: ptr = ptradd.ptr %a, %j
  %pb: ptr = ptradd.ptr %b, %j
  %x: i64 = load.i64 %pa
  %y: i64 = load.i64 %pb
  %e: bool = eq.i64 %x, %y
  %j2: i64 = add.i64 %j, 8:i64
  br %e, l(%j2), no
yes:
  ret 1:bool
no:
  ret 0:bool
}}

fn main() -> i64 {{
entry:
  %helper: ptr = str "build/rigvk\\0"
  %g: ptr = call gpu_open(%helper, 4194304:i64, 0:i64)
  %null: bool = eq.ptr %g, 0:ptr
  br %null, e10, loaded
loaded:
  %mod: ptr = spirv_module
  %lr: i64 = call gpu_load(%g, %mod)
  %heap: ptr = call gpu_heap(%g)
  %cpu: ptr = ptradd.ptr %heap, 2097152:i64
  %pc: ptr = call gpu_pc(%g)
  %dh: ptr = call gpu_addr(%g, %heap)
  store.ptr %pc, %dh
  %name: ptr = str "kf\\0"
  %st: i64 = call gpu_dispatch(%g, %name, 4:i64, 1:i64, 1:i64)
  %stok: bool = eq.i64 %st, 0:i64
  br %stok, cpu_run, e11
cpu_run:
  %cpc: ptr = alloca 128:i64
  store.ptr %cpc, %cpu
  %r: i64 = cpu_dispatch kf, %cpc, 4:i64, 1:i64, 1:i64
  %ok: bool = call same(%heap, %cpu, {n}:i64)
  call gpu_close(%g)
  br %ok, fin, e12
fin:
  ret 0:i64
e10:
  ret 10:i64
e11:
  call gpu_close(%g)
  ret 11:i64
e12:
  ret 12:i64
}}""")
    print("\n".join(src))


main()
