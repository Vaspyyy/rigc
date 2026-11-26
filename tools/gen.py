import random
import sys

M = (1 << 64) - 1


def s64(x):
    x &= M
    return x - (1 << 64) if x >> 63 else x


def tdiv(a, b):
    q = abs(a) // abs(b)
    return -q if (a < 0) != (b < 0) else q


OPS = ["add", "sub", "mul", "and", "or", "xor", "shl", "shr", "sar", "div", "rem"]


def apply(op, a, b):
    if op == "add": return s64(a + b)
    if op == "sub": return s64(a - b)
    if op == "mul": return s64(a * b)
    if op == "and": return s64(a & b)
    if op == "or": return s64(a | b)
    if op == "xor": return s64(a ^ b)
    if op == "shl": return s64(a << b)
    if op == "shr": return s64((a & M) >> b)
    if op == "sar": return a >> b
    if op == "div": return tdiv(a, b)
    if op == "rem": return a - b * tdiv(a, b)
    raise ValueError(op)


class Gen:
    def __init__(self, seed, hints=False):
        self.hints = hints
        self.h = random.Random(seed + 77)
        self.r = random.Random(seed)
        self.out = []
        self.lines = 0
        self.leaves = []
        self.roots = []

    def w(self, s):
        self.out.append(s)
        self.lines += 1

    def rhs_const(self, op):
        if op in ("shl", "shr", "sar"): return self.r.randint(1, 13)
        if op in ("div", "rem"): return self.r.randint(2, 9)
        return self.r.randint(-1000, 1000)

    def chain(self, env, n, prefix):
        names = list(env)
        for i in range(n):
            op = self.r.choice(OPS)
            a = self.r.choice(names[-6:])
            if op in ("shl", "shr", "sar", "div", "rem") or self.r.random() < 0.4:
                c = self.rhs_const(op)
                bs, bv = f"{c}:i64", c
            else:
                b = self.r.choice(names[-6:])
                bs, bv = f"%{b}", env[b]
            name = f"{prefix}{i}"
            self.w(f"  %{name}: i64 = {op}.i64 %{a}, {bs}")
            env[name] = apply(op, env[a], bv)
            names.append(name)
        return names[-1]

    def loop(self, env, start, tag):
        iters = self.r.randint(2, 6)
        nops = self.r.randint(2, 5)
        ops = [(self.r.choice(["add", "sub", "xor", "mul", "or"]), self.r.randint(-50, 50)) for _ in range(nops)]
        self.w(f"  br {tag}(0:i64, %{start})")
        un = f" @unroll({self.r.randint(2, 5)})" if self.hints and self.r.random() < 0.6 else ""
        self.w(f"{tag}(%{tag}i: i64, %{tag}acc: i64){un}:")
        self.w(f"  %{tag}t0: i64 = add.i64 %{tag}acc, %{tag}i")
        for k, (op, c) in enumerate(ops):
            self.w(f"  %{tag}t{k + 1}: i64 = {op}.i64 %{tag}t{k}, {c}:i64")
        self.w(f"  %{tag}i2: i64 = add.i64 %{tag}i, 1:i64")
        self.w(f"  %{tag}more: bool = lt.i64 %{tag}i2, {iters}:i64")
        self.w(f"  br %{tag}more, {tag}(%{tag}i2, %{tag}t{nops}), {tag}d(%{tag}t{nops})")
        self.w(f"{tag}d(%{tag}r: i64):")
        acc = env[start]
        for i in range(iters):
            t = s64(acc + i)
            for op, c in ops: t = apply(op, t, c)
            acc = t
        env[f"{tag}r"] = acc
        return f"{tag}r"

    def leaf(self, k):
        name = f"L{k}"
        inl = self.h.choice(["", " @inline", " @inline(1)"]) if self.hints else ""
        self.w(f"fn {name}(%a: i64, %b: i64) -> i64{inl} {{")
        self.w("entry:")
        body = []
        def sim(a, b):
            env = {"a": a, "b": b}
            saved, self.out, self.lines = (self.out, self.lines), [], 0
            st = self.r.getstate()
            self.r.setstate(seed_state)
            last = self.chain(env, n1, "v")
            res = self.loop(env, last, "lp")
            self.w(f"  ret %{res}")
            text = self.out
            self.r.setstate(st)
            self.out, self.lines = saved
            return env[res], text
        seed_state = self.r.getstate()
        n1 = self.r.randint(8, 20)
        _, text = sim(1, 2)
        self.r.random()
        for t in text: self.w(t)
        self.w("}")
        self.w("")
        self.leaves.append((name, sim))

    def caller(self, k):
        name = f"B{k}"
        leaf_name, leaf_sim = self.r.choice(self.leaves)
        n1, n2 = self.r.randint(5, 12), self.r.randint(3, 8)
        cmp = self.r.choice(["lt", "le", "gt", "ge", "eq", "ne"])
        seed_state = self.r.getstate()

        def sim(a, b, emit):
            saved = (self.out, self.lines)
            self.out, self.lines = [], 0
            st = self.r.getstate()
            self.r.setstate(seed_state)
            env = {"a": a, "b": b}
            x = self.chain(env, n1, "p")
            y = self.chain(env, n2, "q")
            res, _ = leaf_sim(env[x], env[y])
            self.w(f"  %c: i64 = call {leaf_name}(%{x}, %{y})")
            env["c"] = res
            self.w(f"  %cond: bool = {cmp}.i64 %c, %{y}")
            cv = {"lt": res < env[y], "le": res <= env[y], "gt": res > env[y], "ge": res >= env[y], "eq": res == env[y], "ne": res != env[y]}[cmp]
            self.w("  br %cond, th, el")
            self.w("th:")
            self.w(f"  %tv: i64 = add.i64 %c, %{x}")
            self.w("  br join(%tv)")
            self.w("el:")
            self.w(f"  %ev: i64 = xor.i64 %c, %{y}")
            self.w("  br join(%ev)")
            self.w("join(%j: i64):")
            env["j"] = s64(res + env[x]) if cv else s64(res ^ env[y])
            r = self.loop(env, "j", "lp")
            self.w(f"  ret %{r}")
            text = self.out
            self.r.setstate(st)
            self.out, self.lines = saved
            return env[r], text

        self.w(f"fn {name}(%a: i64, %b: i64) -> i64 {{")
        self.w("entry:")
        _, text = sim(1, 2, True)
        for t in text: self.w(t)
        self.w("}")
        self.w("")
        self.roots.append((name, lambda a, b, sim=sim: sim(a, b, False)[0], "ii"))

    def simd(self, k):
        name, soa = f"V{k}", f"S{k}"
        K, C = self.r.randint(1, 9), self.r.randint(1, 9)
        self.w(f"soa {soa}[16] {{ x: f32, y: f32 }}")
        self.w("")
        for line in f"""fn {name}(%s: i64) -> i64 {{
entry:
  %buf: ptr = alloca {soa}
  %px: ptr = field {soa}.x, %buf
  %py: ptr = field {soa}.y, %buf
  %m: i64 = and.i64 %s, 7:i64
  br fill(0:i64)
fill(%i: i64):
  %o: i64 = mul.i64 %i, 4:i64
  %pp: ptr = ptradd.ptr %px, %o
  %qq: ptr = ptradd.ptr %py, %o
  %iv: i64 = add.i64 %i, %m
  %fd: f64 = sitofp.f64 %iv
  %f: f32 = fptrunc.f32 %fd
  store.f32 %pp, %f
  store.f32 %qq, {C}.0:f32
  %i2: i64 = add.i64 %i, 1:i64
  %more: bool = lt.i64 %i2, 16:i64
  br %more, fill(%i2), go
go:
  %kv: f32x8 = splat.f32x8 {K}.0:f32
  %z: f32x8 = splat.f32x8 0.0:f32
  br vl(0:i64, %z)
vl(%j: i64, %acc: f32x8):
  %o2: i64 = mul.i64 %j, 4:i64
  %a1: ptr = ptradd.ptr %px, %o2
  %b1: ptr = ptradd.ptr %py, %o2
  %xa: f32x8 = load.f32x8 %a1
  %yb: f32x8 = load.f32x8 %b1
  %t: f32x8 = fma.f32x8 %xa, %kv, %yb
  %acc2: f32x8 = add.f32x8 %acc, %t
  %j2: i64 = add.i64 %j, 8:i64
  %more2: bool = lt.i64 %j2, 16:i64
  br %more2, vl(%j2, %acc2), out(%acc2)
out(%v: f32x8):
  %tmp: ptr = alloca 32:i64
  store.f32x8 %tmp, %v
  %l0: f32 = load.f32 %tmp
  %p7: ptr = ptradd.ptr %tmp, 28:i64
  %l7: f32 = load.f32 %p7
  %sum: f32 = add.f32 %l0, %l7
  %sd: f64 = fpext.f64 %sum
  %si: i64 = fptosi.i64 %sd
  ret %si
}}
""".split("\n"):
            self.w(line)

        def sim(s):
            x = [i + (s & 7) for i in range(16)]
            lane = lambda L: (x[L] * K + C) + (x[L + 8] * K + C)
            return lane(0) + lane(7)
        self.roots.append((name, sim, "i"))

    def main(self):
        self.w("fn main() -> i64 {")
        self.w("entry:")
        h, prev = 0, None
        for n, (name, sim, sig) in enumerate(self.roots):
            if sig == "ii":
                a, b = self.r.randint(-10000, 10000), self.r.randint(-10000, 10000)
                self.w(f"  %r{n}: i64 = call {name}({a}:i64, {b}:i64)")
                v = sim(a, b)
            else:
                a = self.r.randint(0, 1000)
                self.w(f"  %r{n}: i64 = call {name}({a}:i64)")
                v = sim(a)
            if prev is None:
                self.w(f"  %h{n}: i64 = add.i64 %r{n}, 0:i64")
                h = v
            else:
                self.w(f"  %m{n}: i64 = mul.i64 %{prev}, 31:i64")
                self.w(f"  %h{n}: i64 = add.i64 %m{n}, %r{n}")
                h = s64(s64(h * 31) + v)
            prev = f"h{n}"
        self.w(f"  %ok: bool = eq.i64 %{prev}, {h}:i64")
        self.w("  br %ok, yes, no")
        self.w("yes:")
        self.w("  ret 0:i64")
        self.w("no:")
        self.w("  ret 1:i64")
        self.w("}")

    def run(self, target):
        k = 0
        self.leaf(k)
        while self.lines < target:
            k += 1
            x = self.r.random()
            if x < 0.4: self.leaf(k)
            elif x < 0.8: self.caller(k)
            else: self.simd(k)
        self.main()
        return "\n".join(self.out) + "\n"


if __name__ == "__main__":
    target = int(sys.argv[1]) if len(sys.argv) > 1 else 100000
    seed = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    sys.stdout.write(Gen(seed, len(sys.argv) > 3 and sys.argv[3] == "hints").run(target))
