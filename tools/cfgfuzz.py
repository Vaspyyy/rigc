import random
import sys

M = (1 << 64) - 1


def s64(x):
    x &= M
    return x - (1 << 64) if x >> 63 else x


def tdiv(a, b):
    q = abs(a) // abs(b)
    return -q if (a < 0) != (b < 0) else q


def apply(op, a, b):
    if op == "add": return s64(a + b)
    if op == "sub": return s64(a - b)
    if op == "mul": return s64(a * b)
    if op == "and": return s64(a & b)
    if op == "or": return s64(a | b)
    if op == "xor": return s64(a ^ b)
    if op == "shl": return s64(a << (b & 63))
    if op == "shr": return s64((a & M) >> (b & 63))
    if op == "sar": return a >> (b & 63)
    if op == "div": return tdiv(a, b)
    if op == "rem": return a - b * tdiv(a, b)
    raise ValueError(op)


CMP = {"lt": lambda a, b: a < b, "le": lambda a, b: a <= b, "gt": lambda a, b: a > b, "ge": lambda a, b: a >= b, "eq": lambda a, b: a == b, "ne": lambda a, b: a != b}
OPS = ["add", "sub", "mul", "and", "or", "xor", "shl", "shr", "sar", "div", "rem"]


class Fn:
    def __init__(self, r, k, helpers):
        self.r, self.name, self.helpers = r, f"F{k}", helpers
        self.nb = r.randint(1, 6)
        self.fuel = r.randint(3, 30)
        self.entry = self.ops(["a", "b"], "e", r.randint(1, 4))
        self.glob = ["a", "b"] + [o[0] for o in self.entry]
        self.blks, self.mids = [], []
        for i in range(self.nb):
            body = self.ops(self.glob + ["x", "y", "f"], f"t{i}_", r.randint(1, 6))
            pool = self.glob + ["x", "y"] + [o[0] for o in body]
            self.blks.append((body, r.choice(pool), r.choice(pool), r.choice(pool)))
            mp = self.glob + ["x", "y"]
            self.mids.append((r.choice(list(CMP)), r.choice(mp), self.opnd(mp), r.randrange(self.nb), r.choice(mp), r.choice(mp), r.randrange(self.nb), r.choice(mp), r.choice(mp)))

    def opnd(self, pool):
        return self.r.choice(pool) if self.r.random() < 0.6 else self.r.randint(-300, 300)

    def ops(self, pool, prefix, n):
        pool, out = list(pool), []
        for i in range(n):
            name = f"{prefix}{i}"
            if self.helpers and self.r.random() < 0.15:
                out.append((name, "call", self.r.choice(self.helpers), self.r.choice(pool), self.opnd(pool)))
            else:
                op = self.r.choice(OPS)
                a = self.r.choice(pool)
                b = self.r.randint(2, 9) if op in ("div", "rem") else (self.r.randint(0, 70) if op in ("shl", "shr", "sar") and self.r.random() < 0.5 else self.opnd(pool))
                out.append((name, op, a, b))
            pool.append(name)
        return out

    def val(self, env, x):
        return env[x] if isinstance(x, str) else x

    def run_ops(self, env, ops, fns):
        for o in ops:
            if o[1] == "call": env[o[0]] = fns[o[2]].sim(self.val(env, o[3]), self.val(env, o[4]), fns)
            else: env[o[0]] = apply(o[1], self.val(env, o[2]), self.val(env, o[3]))

    def sim(self, a, b, fns):
        env = {"a": a, "b": b}
        self.run_ops(env, self.entry, fns)
        i, f, x, y = 0, self.fuel, a, env[self.entry[0][0]]
        while True:
            env.update({"f": f, "x": x, "y": y})
            body, res, na, nb = self.blks[i]
            self.run_ops(env, body, fns)
            f -= 1
            if f <= 0: return env[res]
            x, y = env[na], env[nb]
            env.update({"x": x, "y": y})
            c, ca, cb, j, ja, jb, k, ka, kb = self.mids[i]
            if CMP[c](env[ca], self.val(env, cb)): i, x, y = j, env[ja], env[jb]
            else: i, x, y = k, env[ka], env[kb]

    def o(self, x):
        return f"%{x}" if isinstance(x, str) else f"{x}:i64"

    def emit_ops(self, out, ops):
        for o in ops:
            if o[1] == "call": out.append(f"  %{o[0]}: i64 = call {o[2]}({self.o(o[3])}, {self.o(o[4])})")
            else: out.append(f"  %{o[0]}: i64 = {o[1]}.i64 {self.o(o[2])}, {self.o(o[3])}")

    def emit(self, out, hint):
        out.append(f"fn {self.name}(%a: i64, %b: i64) -> i64{hint} {{")
        out.append("entry:")
        self.emit_ops(out, self.entry)
        out.append(f"  br blk0({self.fuel}:i64, %a, %{self.entry[0][0]})")
        for i in range(self.nb):
            body, res, na, nb = self.blks[i]
            out.append(f"blk{i}(%f: i64, %x: i64, %y: i64):")
            ren = lambda v: v if not isinstance(v, str) or v in self.glob or v.startswith("t") else f"{v}_b{i}"
            sub = lambda ops: [tuple(ren(e) if n >= 2 and not (o[1] == "call" and n == 2) else e for n, e in enumerate(o)) for o in ops]
            lines = []
            self.emit_ops(lines, sub(body))
            hdr = f"blk{i}(%f_b{i}: i64, %x_b{i}: i64, %y_b{i}: i64):"
            out[-1] = hdr
            out.extend(lines)
            out.append(f"  %f2_b{i}: i64 = sub.i64 %f_b{i}, 1:i64")
            out.append(f"  %stop_b{i}: bool = le.i64 %f2_b{i}, 0:i64")
            out.append(f"  br %stop_b{i}, done(%{ren(res)}), mid{i}(%f2_b{i}, %{ren(na)}, %{ren(nb)})")
            c, ca, cb, j, ja, jb, k, ka, kb = self.mids[i]
            rm = lambda v: v if not isinstance(v, str) or v in self.glob else f"{v}_m{i}"
            out.append(f"mid{i}(%f_m{i}: i64, %x_m{i}: i64, %y_m{i}: i64):")
            out.append(f"  %c_m{i}: bool = {c}.i64 {self.o(rm(ca))}, {self.o(rm(cb))}")
            out.append(f"  br %c_m{i}, blk{j}(%f_m{i}, %{rm(ja)}, %{rm(jb)}), blk{k}(%f_m{i}, %{rm(ka)}, %{rm(kb)})")
        out.append("done(%r: i64):")
        out.append("  ret %r")
        out.append("}")
        out.append("")


def main():
    seed, nfn = int(sys.argv[1]), int(sys.argv[2])
    hints = len(sys.argv) > 3 and sys.argv[3] == "hints"
    r = random.Random(seed)
    fns, order, out = {}, [], []
    for k in range(nfn):
        f = Fn(r, k, order[:2] if k >= 2 else [])
        fns[f.name] = f
        order.append(f.name)
        f.emit(out, r.choice(["", "", " @inline"]) if hints else "")
    out += ["fn main() -> i64 {", "entry:"]
    h, prev = 0, None
    for n, name in enumerate(order):
        a, b = r.randint(-1000, 1000), r.randint(-1000, 1000)
        out.append(f"  %r{n}: i64 = call {name}({a}:i64, {b}:i64)")
        v = fns[name].sim(a, b, fns)
        if prev is None:
            out.append(f"  %h{n}: i64 = add.i64 %r{n}, 0:i64")
            h = v
        else:
            out.append(f"  %m{n}: i64 = mul.i64 %{prev}, 31:i64")
            out.append(f"  %h{n}: i64 = add.i64 %m{n}, %r{n}")
            h = s64(s64(h * 31) + v)
        prev = f"h{n}"
    out += [f"  %ok: bool = eq.i64 %{prev}, {h}:i64", "  br %ok, yes, no", "yes:", "  ret 0:i64", "no:", "  ret 1:i64", "}"]
    sys.stdout.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
