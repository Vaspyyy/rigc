import math
import struct
import sys
from decimal import Decimal, getcontext, localcontext

getcontext().prec = 80
NAMES = ['sin', 'cos', 'sin_big', 'cos_big', 'exp', 'exp_small', 'log', 'log_near1', 'log_denormal', 'atan', 'atan_small', 'atan2',
         'sin_huge', 'cos_huge', 'sin_halfpi', 'cos_halfpi', 'tanh', 'tanh_small', 'pow', 'pow_near1', 'pow_big', 'pow_negint',
         'log1p', 'log1p_tiny', 'asinh', 'asinh_wide', 'pow_overflow', 'pow_sqrt2', 'asinh_band',
         'tan', 'tan_small', 'tan_big', 'tan_halfpi', 'tan_huge']
BOUND = {'tan': 1.0, 'tan_small': 1.0, 'tan_big': 1.0, 'tan_halfpi': 1.0, 'tan_huge': 1.0, 'sin': 1.0, 'cos': 1.0, 'sin_big': 1.0, 'cos_big': 1.0, 'exp': 1.0, 'exp_small': 1.0, 'log': 1.0, 'log_near1': 1.0,
         'log_denormal': 1.0, 'atan': 1.0, 'atan_small': 1.0, 'atan2': 2.0, 'sin_huge': 1.0, 'cos_huge': 1.0, 'sin_halfpi': 1.0, 'cos_halfpi': 1.0,
         'tanh': 1.5, 'tanh_small': 1.5, 'pow': 2.0, 'pow_near1': 2.0, 'pow_big': 2.0, 'pow_negint': 2.0,
         'log1p': 1.0, 'log1p_tiny': 1.0, 'asinh': 2.0, 'asinh_wide': 2.0, 'pow_overflow': 2.0, 'pow_sqrt2': 2.0, 'asinh_band': 2.0}


def f64(h): return struct.unpack('<d', struct.pack('<Q', int(h, 16)))[0]


def machin():
    def acot(n):
        x = Decimal(1) / n
        x2, s, t, k = x * x, x, x, 1
        while True:
            t = -t * x2
            k += 2
            d = t / k
            if abs(d) < Decimal(10) ** -70: return s
            s += d
    return 16 * acot(5) - 4 * acot(239)


PI = machin()


def dsin(x):
    x = Decimal(x)
    q = (x / (PI / 2)).to_integral_value()
    r = x - q * (PI / 2)
    r2, s, t, k = r * r, r, r, 1
    while abs(t) > Decimal(10) ** -70:
        t = -t * r2 / ((k + 1) * (k + 2))
        k += 2
        s += t
    c, t, k = Decimal(1), Decimal(1), 0
    while abs(t) > Decimal(10) ** -70:
        t = -t * r2 / ((k + 1) * (k + 2))
        k += 2
        c += t
    return [s, c, -s, -c][int(q) % 4]


def dcos(x): return dsin(Decimal(x) + PI / 2) if abs(x) > 1e-300 else Decimal(1)


def datan(x):
    x = Decimal(x)
    if x < 0: return -datan(-x)
    if x > 1: return PI / 2 - datan(1 / x)
    for _ in range(3): x = x / (1 + (1 + x * x).sqrt())
    x2, s, t, k = x * x, x, x, 1
    while abs(t) > Decimal(10) ** -70:
        t = -t * x2
        k += 2
        s += t / k
    return 8 * s


def datan2(y, x):
    if x > 0: return datan(Decimal(y) / Decimal(x))
    if x < 0: return datan(Decimal(y) / Decimal(x)) + (PI if math.copysign(1, y) > 0 else -PI)
    return PI / 2 if y > 0 else -PI / 2


def ref(name, x, y):
    b = name.split('_')[0]
    if b == 'sin': return dsin(x)
    if b == 'tan': return dsin(x) / dcos(x)
    if b == 'cos': return dcos(x)
    if b == 'exp': return Decimal(x).exp()
    if b == 'log': return Decimal(x).ln()
    if b == 'atan2': return datan2(y, x)
    if b == 'log1p':
        with localcontext() as c:
            c.prec = 80 + max(0, -Decimal(x).adjusted())
            return +(1 + Decimal(x)).ln()
    if b == 'asinh':
        a = abs(Decimal(x))
        with localcontext() as c:
            c.prec = 80 + max(0, -a.adjusted())
            v = +(a + (a * a + 1).sqrt()).ln()
        return v if x > 0 else -v
    if b == 'tanh':
        with localcontext() as c:
            c.prec = 80 + max(0, -Decimal(x).adjusted())
            e = (2 * Decimal(x)).exp()
            return +((e - 1) / (e + 1))
    if b == 'pow':
        if x < 0: return (-1 if int(y) % 2 else 1) * Decimal(-x) ** int(y)
        return Decimal(x) ** Decimal(y)
    if b == 'atan': return datan(x)


def ulps(got, want):
    w = float(want)
    if math.isinf(w):
        return 0.0 if got == w else float('inf')
    if math.isnan(got) or math.isinf(got): return float('inf')
    a = abs(w)
    e = math.frexp(a)[1]
    if a > 0 and Decimal(2) ** (e - 1) > abs(want): e -= 1
    e = e - 53 if a >= 2.0 ** -1022 else -1074
    return float(abs(Decimal(got) - want) / Decimal(2) ** e)


SPECIAL = [
    (0, 1e20, math.nan), (0, -1e300, math.nan), (1, 1e20, math.nan), (0, 0.0, 0.0), (0, -0.0, -0.0), (0, math.inf, math.nan), (0, math.nan, math.nan), (0, 1e-300, 1e-300),
    (1, 0.0, 1.0), (1, -math.inf, math.nan),
    (4, 0.0, 1.0), (4, -0.0, 1.0), (4, math.inf, math.inf), (4, -math.inf, 0.0), (4, math.nan, math.nan), (4, 709.79, math.inf),
    (4, 1000.0, math.inf), (4, -745.2, 0.0), (4, -1000.0, 0.0),
    (6, 1.0, 0.0), (6, 0.0, -math.inf), (6, -0.0, -math.inf), (6, -1.0, math.nan), (6, math.inf, math.inf), (6, -math.inf, math.nan),
    (6, math.nan, math.nan),
    (16, 0.0, 0.0), (16, -0.0, -0.0), (16, math.inf, 1.0), (16, math.nan, math.nan), (16, 22.0, 1.0), (16, -22.0, -1.0),
    (16, 1e-300, 1e-300), (16, 710.0, 1.0), (16, -math.inf, -1.0),
    (22, -1.0, -math.inf), (22, -2.0, math.nan), (22, math.inf, math.inf), (22, -0.0, -0.0), (22, 0.0, 0.0), (22, math.nan, math.nan),
    (22, -math.inf, math.nan), (22, 1e-300, 1e-300),
    (24, 0.0, 0.0), (24, -0.0, -0.0), (24, math.inf, math.inf), (24, -math.inf, -math.inf), (24, math.nan, math.nan), (24, 1e-300, 1e-300),
    (29, 0.0, 0.0), (29, -0.0, -0.0), (29, math.inf, math.nan), (29, -math.inf, math.nan), (29, math.nan, math.nan),
    (29, 1e-300, 1e-300), (29, -1e-300, -1e-300), (29, 1e20, math.nan),
    (9, 0.0, 0.0), (9, -0.0, -0.0), (9, math.inf, math.pi / 2), (9, -math.inf, -math.pi / 2), (9, math.nan, math.nan), (9, 1e-300, 1e-300)
]
SPECIAL2 = [
    (0.0, 0.0, 0.0), (0.0, -0.0, -0.0), (-0.0, 0.0, math.pi), (-0.0, -0.0, -math.pi), (1.0, 0.0, 0.0), (1.0, -0.0, -0.0),
    (-1.0, 0.0, math.pi), (0.0, 1.0, math.pi / 2), (math.inf, 1.0, 0.0), (-math.inf, 1.0, math.pi), (-math.inf, -1.0, -math.pi),
    (1.0, math.inf, math.pi / 2), (1.0, -math.inf, -math.pi / 2), (-1.0, -math.inf, -math.pi / 2), (math.inf, math.inf, math.nan),
    (math.nan, 1.0, math.nan), (1.0, math.nan, math.nan), (0.0, math.nan, math.nan), (-0.0, math.nan, math.nan),
    (math.nan, 0.0, math.nan), (math.nan, math.nan, math.nan),
]


def key(v): return struct.pack('<d', v)


POWSP = [
    (1.0, math.nan, 1.0), (math.nan, 0.0, 1.0), (math.nan, -0.0, 1.0), (math.nan, 1.0, math.nan), (2.0, math.nan, math.nan),
    (0.0, 3.0, 0.0), (-0.0, 3.0, -0.0), (-0.0, 2.0, 0.0), (0.0, -3.0, math.inf), (-0.0, -3.0, -math.inf), (-0.0, -2.0, math.inf),
    (0.0, -math.inf, math.inf), (-1.0, math.inf, 1.0), (-1.0, -math.inf, 1.0), (0.5, math.inf, 0.0), (0.5, -math.inf, math.inf),
    (2.0, math.inf, math.inf), (2.0, -math.inf, 0.0), (math.inf, -1.0, 0.0), (math.inf, 2.0, math.inf), (-math.inf, 3.0, -math.inf),
    (-math.inf, 2.0, math.inf), (-math.inf, -3.0, -0.0), (-math.inf, -2.0, 0.0), (-2.0, 0.5, math.nan), (-2.0, 3.0, -8.0),
    (-2.0, -3.0, -0.125), (2.0, 10.0, 1024.0), (10.0, 308.0, 1e308), (10.0, 309.0, math.inf), (10.0, -323.0, 1e-323),
    (10.0, -400.0, 0.0), (2.0, -1074.0, 5e-324), (2.0, 1023.0, 2.0 ** 1023), (2.0, 1024.0, math.inf),
    (-8.0, 0.3333333333333333, math.nan), (10.0, -1e308, 0.0), (10.0, 1e308, math.inf), (0.5, 1e308, 0.0), (1e300, -1e307, 0.0), (0.001, 1.7e308, 0.0),
    (5e-324, 1.7976931348623157e308, 0.0), (-1e300, -1e307, 0.0), (4.0, 0.5, 2.0), (1.0000000000000002, 4503599627370496.0, 2.718281828459045),
    (9007199254740991.0, 1.0, 9007199254740991.0), (-1.0, 9007199254740993.0, 1.0),
]
SPECIAL = {(k, key(x)): v for k, x, v in SPECIAL}
SPECIAL3 = {(key(x), key(y)): v for x, y, v in POWSP}
SPECIAL2 = {(key(x), key(y)): v for x, y, v in SPECIAL2}


def same(a, b):
    if math.isnan(b): return math.isnan(a)
    return a == b and math.copysign(1, a) == math.copysign(1, b)


worst, bad, nspecial = {}, 0, 0
for line in sys.stdin:
    i, xh, yh, rh = line.split()
    k = int(i)
    if k == 99:
        n = f64(rh)
        if n != 0:
            bad = 1
            print('{"math64":"sincos","mismatches":%d,"ok":false}' % n)
        else: print('{"math64":"sincos_equals_sin_cos","points":16384,"ok":true}')
        continue
    name = NAMES[k]
    x, y, got = f64(xh), f64(yh), f64(rh)
    sk = (key(x), key(y)) if k in (11, 18) else (k, key(x))
    table = SPECIAL2 if k == 11 else SPECIAL3 if k == 18 else SPECIAL
    if sk in table:
        exp_ = table[sk]
        nspecial += 1
        if not same(got, exp_):
            bad = 1
            print('{"math64":"special","fn":"%s","x":%r,"y":%r,"got":%r,"want":%r,"ok":false}' % (name, x, y, got, exp_))
        continue
    if math.isnan(x) or math.isinf(x) or math.isnan(y) or math.isinf(y): continue
    if k == 11 and x == 0 and y == 0: continue
    if k in (18, 19, 20, 21, 26, 27) and not -760 < y * math.log(abs(x)) < 709.78: continue
    want = ref(name, x, y)
    if want is None: continue
    if abs(want) > Decimal('1.7976931348623157e308'): want = Decimal('Infinity')
    u = ulps(got, want)
    if name not in worst or u > worst[name][0]: worst[name] = (u, x, y, got, float(want))
for name in NAMES:
    u, x, y, got, want = worst[name]
    ok = u <= BOUND[name]
    bad |= not ok
    print('{"math64":"%s","max_ulp":%.3f,"bound":%s,"x":%r,"y":%r,"got":%r,"want":%r,"ok":%s}' % (name, u, BOUND[name], x, y, got, want, 'true' if ok else 'false'))
ok = nspecial == len(SPECIAL) + len(SPECIAL2) + len(SPECIAL3)
bad |= not ok
print('{"math64":"specials","checked":%d,"expected":%d,"ok":%s}' % (nspecial, len(SPECIAL) + len(SPECIAL2) + len(SPECIAL3), 'true' if ok else 'false'))
sys.exit(1 if bad else 0)
