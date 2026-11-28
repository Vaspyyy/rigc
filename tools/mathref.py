import math
import struct
import sys

NAMES = ['sin', 'cos', 'tan', 'asin', 'acos', 'atan', 'atan2', 'exp', 'exp2', 'log', 'log2', 'pow', 'fract', 'clamp', 'mix', 'smoothstep',
         'sin_big', 'tan_wide', 'log_near1', 'exp_small', 'cos_pi', 'log2_near1', 'pow_near1', 'exp2_small']
BOUND = {'sin': 1.5, 'cos': 1.5, 'tan': 2.5, 'asin': 2, 'acos': 1.5, 'atan': 1.5, 'atan2': 1.5, 'exp': 1, 'exp2': 1, 'log': 1, 'log2': 1.5, 'pow': 1.5,
         'fract': 0, 'clamp': 0, 'mix': 1, 'smoothstep': 3, 'sin_big': 1.5, 'tan_wide': 2.5, 'log_near1': 1, 'exp_small': 1, 'cos_pi': 1.5,
         'log2_near1': 1.5, 'pow_near1': 1.5, 'exp2_small': 1}


def f32(b): return struct.unpack('<f', struct.pack('<I', b))[0]
def r32(x): return struct.unpack('<f', struct.pack('<f', x))[0]


def ref(name, x, y):
    base = name.split('_')[0]
    if base == 'sin': return math.sin(x)
    if base == 'cos': return math.cos(x)
    if base == 'tan': return math.tan(x)
    if base == 'asin': return math.asin(x)
    if base == 'acos': return math.acos(x)
    if base == 'atan2': return math.atan2(y, x)
    if base == 'atan': return math.atan(x)
    if base == 'exp2': return 2.0 ** x
    if base == 'exp': return math.exp(x)
    if base == 'log2': return math.log2(x)
    if base == 'log': return math.log(x)
    if base == 'pow': return x ** y
    if base == 'fract': return x - math.floor(x)
    if base == 'clamp': return min(max(x, -1.0), 2.0)
    if base == 'mix': t = r32(0.3); return x * (1 - t) + y * t
    if base == 'smoothstep':
        t = min(max((x + 1.0) / 4.0, 0.0), 1.0)
        return t * t * (3 - 2 * t)


def ulps(got, want):
    if math.isnan(want) or math.isinf(want): return 0.0 if got == want or (math.isnan(got) and math.isnan(want)) else float('inf')
    if math.isnan(got) or math.isinf(got): return float('inf')
    a = abs(want)
    e = math.frexp(a)[1] - 24 if a >= 2.0 ** -126 else -149
    return abs(got - want) / 2.0 ** e


def base_of(n): return n.split('_')[0]


worst = {}
for line in sys.stdin:
    i, xb, yb, rb = line.split()
    name = NAMES[int(i)]
    x, y, got = f32(int(xb, 16)), f32(int(yb, 16)), f32(int(rb, 16))
    try: want = ref(name, x, y)
    except (OverflowError, ValueError): continue
    if abs(want) > 3.4e38: continue
    u = ulps(got, want) if base_of(name) != 'mix' else abs(got - want) / 2.0 ** (math.frexp(max(abs(x), abs(y)))[1] - 24)
    if name not in worst or u > worst[name][0]: worst[name] = (u, x, y, got, want)
bad = 0
for name in NAMES:
    u, x, y, got, want = worst[name]
    ok = u <= BOUND[name]
    bad |= not ok
    print('{"math":"%s","max_ulp":%.3f,"bound":%s,"x":%r,"y":%r,"got":%r,"want":%r,"ok":%s}' % (name, u, BOUND[name], x, y, got, want, 'true' if ok else 'false'))
sys.exit(1 if bad else 0)
