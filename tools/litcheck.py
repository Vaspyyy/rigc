import random
import struct
import subprocess
import sys
from fractions import Fraction


def f32_bits(txt):
    x = Fraction(txt)
    neg = x < 0 or txt.startswith("-")
    a = abs(x)
    if a == 0: return 0x80000000 if neg else 0
    lo, hi = 0, 0x7F800000
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if Fraction(struct.unpack("<f", struct.pack("<I", mid))[0]) <= a: lo = mid
        else: hi = mid
    fl = Fraction(struct.unpack("<f", struct.pack("<I", lo))[0])
    fh = Fraction(2) ** 128 if hi == 0x7F800000 else Fraction(struct.unpack("<f", struct.pack("<I", hi))[0])
    d1, d2 = a - fl, fh - a
    b = lo if d1 < d2 or (d1 == d2 and lo % 2 == 0) else hi
    return b | (0x80000000 if neg else 0)


def main():
    rigc, n, seed = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    r = random.Random(seed)
    cases = ["0:f64", "-0.0:f64", "1:f64", "0.1:f64", "1e308:f64", "1.7976931348623157e308:f64", "1.7976931348623159e308:f64", "4.9e-324:f64",
             "2.4703282292062327e-324:f64", "2.4703282292062328e-324:f64", "2.2250738585072011e-308:f64", "2.2250738585072014e-308:f64",
             "9007199254740993:f64", "9007199254740992.5:f64", "0.1:f32", "3.4028235e38:f32", "3.4028236e38:f32", "1e-45:f32", "7e-46:f32",
             "16777217:f32", "16777217.5:f32", "1.17549435e-38:f32", "0.000001:f32", "inf:f64", "-inf:f32", "1e400:f64", "1e-400:f64",
             "123456789012345678901234567890:f64", "0.30000000000000004:f64", "5e-324:f64", "1e23:f64", "8.5e22:f32"]
    for _ in range(n):
        nd = r.choice([1, 2, 5, 9, 15, 17, 19, 20, 25, 40])
        digs = "".join(r.choice("0123456789") for _ in range(nd))
        dot = r.randint(0, nd)
        m = (digs[:dot] or "0") + ("." + digs[dot:] if dot < nd else "")
        if r.random() < 0.6: m += "e" + str(r.randint(-340, 320) if r.random() < 0.5 else r.randint(-40, 40))
        if r.random() < 0.2: m = "-" + m
        cases.append(m + ":" + r.choice(["f64", "f32"]))
    for _ in range(n // 2):
        if r.random() < 0.5:
            b = r.randrange(0x322BCC77, 0x4CBEBC20) if r.random() < 0.5 else r.randrange(0x00800000, 0x7F7FFFFF)
            lo, hi = (Fraction(struct.unpack("<f", struct.pack("<I", k))[0]) for k in (b, b + 1))
            t = "f32"
        else:
            b = r.randrange(0x3E45798EE2308C3A, 0x4197D78400000000) if r.random() < 0.5 else r.randrange(0x0010000000000000, 0x7FEFFFFFFFFFFFFF)
            lo, hi = (Fraction(struct.unpack("<d", struct.pack("<Q", k))[0]) for k in (b, b + 1))
            t = "f64"
        mid = (lo + hi) / 2 + (hi - lo) * Fraction(r.choice([0, 0, 1, -1, 3, -3]), 10 ** r.randint(3, 12))
        nd = r.randint(9, 19)
        e = mid.numerator.bit_length() - mid.denominator.bit_length()
        k = nd - 1 - int(e * 0.30103)
        q = round(mid * Fraction(10) ** k) if k >= 0 else round(mid / Fraction(10) ** -k)
        cases.append("%de%d:%s" % (q, -k, t))
    for _ in range(n // 10):
        v = r.choice([r.getrandbits(64), r.randint(0, 99999), 2 ** 63, 2 ** 64 - 1])
        cases.append((hex(v) if r.random() < 0.3 else str(v)) + ":i64")
        cases.append(str(-r.randint(0, 2 ** 63)) + ":i64")
    path = sys.argv[4]
    with open(path, "w") as f: f.write("\n".join(cases) + "\n")
    out = subprocess.run([rigc, path, "--lits"], stdout=subprocess.PIPE, text=True).stdout.split("\n")
    bad = 0
    for c, got in zip(cases, out):
        txt, t = c.rsplit(":", 1)
        if t == "i64": want = int(txt, 0) & (2 ** 64 - 1)
        elif txt in ("inf", "-inf"): want = (0x7FF0000000000000 if t == "f64" else 0x7F800000) | ((1 << (63 if t == "f64" else 31)) if txt[0] == "-" else 0)
        elif t == "f64": want = struct.unpack("<Q", struct.pack("<d", float(txt)))[0]
        else: want = f32_bits(txt)
        if got != "%016x" % want:
            bad += 1
            if bad <= 5: print('{"test":"lits","ok":false,"got":"%s -> %s want %016x"}' % (c, got, want))
    print('{"test":"lits","ok":%s,"cases":%d}' % ("true" if not bad else "false", len(cases)))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
