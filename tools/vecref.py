import math
import struct, os
import sys
import operator as o


def vecfp():
    def f(u): return struct.unpack('<f', struct.pack('<I', u))[0]
    def u(x): return struct.unpack('<I', struct.pack('<f', x))[0]
    def isnan(b): return (b & 0x7f800000) == 0x7f800000 and (b & 0x7fffff)
    A=[0x3fc00000,0xc0000000,0x7fc00000,0,0x80000000,0x40500000,0x7f800000,0xbfc00000]
    B=[0x40000000,0xc0400000,0x3f800000,0x7fc00001,0,0x40500000,0xff800000,0xbf800000]
    C=[0x40800000,0x40000000,0x3e800000,0,0x80000000,0x7f800000,0xbf800000,0x501502f9]
    F=[0xbfc00000,0x3fc00000,0xbf000000,0x40000000,0xc0000000,0x4e6e6b28,0x7fc00000,0x3f400000]
    G=[0x3ff33333,0xbff33333,0x4f32d05e,0xcf32d05e,0x7fc00000,0x4effffff,0xcf000000,0x3f000000]
    H=[0,1,0xffffffff,16777217,0x7fffffff,0x80000000,123,0xfffffff9]
    def mn(a,b): return [y if isnan(x) or isnan(y) else (x if f(x) < f(y) else y) for x,y in zip(a,b)]
    def mx(a,b): return [y if isnan(x) or isnan(y) else (x if f(x) > f(y) else y) for x,y in zip(a,b)]
    def cmp(a,b,op): return [0 if isnan(x) or isnan(y) else (0xffffffff if op(f(x),f(y)) else 0) for x,y in zip(a,b)]
    def sqrt(x):
        if isnan(x): return x|0x400000
        v=f(x)
        if v < 0: return 0xffc00000
        if x == 0x80000000: return x
        return u(math.sqrt(v))
    def floor(x):
        if isnan(x): return x|0x400000
        v=f(x)
        if math.isinf(v): return x
        r=math.floor(v)
        if r == 0 and (x>>31): return 0x80000000
        return u(float(r))
    def cvtt(x):
        if isnan(x): return 0x80000000
        v=math.trunc(f(x))
        if v < -2**31 or v > 2**31-1: return 0x80000000
        return v & 0xffffffff
    def s32(x): return x-2**32 if x>>31 else x
    def cvt(x): return u(float(s32(x)))  # struct pack rounds to nearest even
    def sel(m,a,b): return [x if (mm>>31) else y for mm,x,y in zip(m,a,b)]
    clt=cmp(A,B,o.lt); cge=cmp(A,B,o.ge)
    fl=[floor(x) for x in F]; gi=[cvtt(x) for x in G]
    out=[mn(A,B),mx(A,B),mn(B,A),[x&y for x,y in zip(A,B)],[x|y for x,y in zip(A,B)],[x^y for x,y in zip(A,B)],[(~x&0xffffffff)&y for x,y in zip(A,B)],
     cmp(A,B,o.eq),clt,cmp(A,B,o.le),cmp(A,B,o.gt),cge,[sqrt(x) for x in C],fl,gi,[cvt(x) for x in H],
     [((x+1)&0xffffffff)&y for x,y in zip(A,B)], sel(clt,A,B), sel(H,gi,A), sel(H,H,[1]*8), mn(A,B), cmp(fl,C,o.le), [(~y&0xffffffff)&x for x,y in zip(A,B)], sel(cge,B,C)]
    for l in out: print(' '.join('%08x'%v for v in l))


def vecshift():
    V=[1,0xffffffff,0x80000000,0x12345678,7,0xfffffff8,0x40000000,0x7fffffff]
    C=[0,1,31,32,33,4,0xffffffff,16]
    W=[2,0xfffffffe,0x7fffffff,0x12345678,0xffffff00,0xfffffff7,0xc0000000,0x80000000]
    M=0xffffffff
    def s32(x): return x-2**32 if x>>31 else x
    def shl(x,c): return 0 if c>31 else (x<<c)&M
    def shr(x,c): return 0 if c>31 else x>>c
    def sar(x,c): return (s32(x)>>min(c,31))&M
    def lit(fn,c): c = min(c & (2**64-1), 255); return [fn(x,c) for x in V]
    def var(fn): return [fn(x,c) for x,c in zip(V,C)]
    def b(l): return bytes(sum(([(x>>(8*i))&255 for i in range(4)] for x in l),[]))
    def w(bs): return [int.from_bytes(bs[i:i+4],'little') for i in range(0,32,4)]
    out=[lit(shl,0),lit(shl,31),lit(shl,32),lit(shl,33),lit(shr,0),lit(shr,31),lit(shr,32),lit(shr,33),lit(sar,0),lit(sar,31),lit(sar,32),lit(sar,33),lit(sar,4),lit(shl,300),lit(sar,-1),
     var(shl),var(shr),var(sar),[x if s32(x)<s32(y) else y for x,y in zip(V,W)],[x if s32(x)>s32(y) else y for x,y in zip(V,W)],[(~x&M)&y for x,y in zip(V,W)],
     w(bytes(min(p,q) for p,q in zip(b(V),b(W)))), w(bytes(max(p,q) for p,q in zip(b(V),b(W)))), w(bytes((~p&255)&q for p,q in zip(b(V),b(W)))),
     [shl(x,c) for x,c in zip(W,C)], [x if s32(x)<s32(y) else y for x,y in zip(W,V)], w(bytes(max(p,q) for p,q in zip(b(W),b(V))))]
    for l in out: print(' '.join('%08x'%v for v in l))


def scalarfp():
    DN=0xfff8000000000000  # x86 default NaN (0/0)
    def d(x): return struct.unpack('<Q', struct.pack('<d', x))[0]
    def fb(x): return struct.unpack('<I', struct.pack('<f', x))[0]
    nan=DN; one=d(1.0); nan32=0xffc00000
    def isn(b): return math.isnan(struct.unpack('<d', struct.pack('<Q', b))[0])
    def isn32(b): return (b & 0x7f800000) == 0x7f800000 and (b & 0x7fffff)
    def val(b): return struct.unpack('<d', struct.pack('<Q', b))[0]
    def v32(b): return struct.unpack('<f', struct.pack('<I', b))[0]
    def mn(a,b): return b if isn(a) or isn(b) else (a if val(a)<val(b) else b)
    def mx(a,b): return b if isn(a) or isn(b) else (a if val(a)>val(b) else b)
    def mn32(a,b): return b if isn32(a) or isn32(b) else (a if v32(a)<v32(b) else b)
    def mx32(a,b): return b if isn32(a) or isn32(b) else (a if v32(a)>v32(b) else b)
    def fl(x):
        r=math.floor(x); return d(-0.0) if r==0 and math.copysign(1,x)<0 else d(float(r))
    def fl32(x):
        r=math.floor(x); return fb(-0.0) if r==0 and math.copysign(1,x)<0 else fb(float(r))
    L=[('d',mn(d(1.5),d(2.5))),('d',mx(d(1.5),d(2.5))),('d',mn(nan,one)),('d',mn(one,nan)),('d',mx(nan,one)),('d',mn(d(-0.0),d(0.0))),('d',mn(d(0.0),d(-0.0))),('d',mx(d(-0.0),d(0.0))),
     ('f',mn32(fb(-1.5),fb(3.0))),('f',mx32(fb(-1.5),fb(3.0))),('f',mn32(nan32,fb(2.0))),('f',mx32(fb(2.0),nan32)),
     ('d',d(math.sqrt(2.0))),('d',DN),('d',d(-0.0)),('d',d(2.5)),('d',fl(-1.5)),('d',fl(2.5)),('d',fl(-0.25)),('d',d(1e300)),('d',fl(-3.0)),
     ('f',fb(math.sqrt(2.0))),('f',0xffc00000),('f',fl32(-1.5)),('f',fl32(7.75)),
     ('d',d(2.25)),('d',d(4.0)),('d',fl(-2.5)),('f',fl32(-0.5)),('f',fb(3.0)),('d',d(-4.0+2.5))]
    for k,v in L: print('%016x'%v if k=='d' else '%08x'%v)


def fpops():
    import fractions
    M64 = 2**64 - 1
    def f32(b): return struct.unpack('<f', struct.pack('<I', b))[0]
    def b32(x): return struct.unpack('<I', struct.pack('<f', x))[0]
    def f64(b): return struct.unpack('<d', struct.pack('<Q', b))[0]
    def b64(x): return struct.unpack('<Q', struct.pack('<d', x))[0]
    out = []
    P = [(0x3fc00000,0x40200000),(0x40200000,0x3fc00000),(0x40000000,0x40000000),(0x7fc00000,0x3f800000),(0x3f800000,0x7fc00000),(0x80000000,0)]
    for a, b in P:
        x, y = f32(a), f32(b); un = math.isnan(x) or math.isnan(y)
        r = [not un and x == y, un or x != y, not un and x < y, not un and x <= y, not un and x > y, not un and x >= y]
        m = sum(int(v) << k for k, v in enumerate(r))
        out += ['%02x' % m] * 2
    out += ['3fc00000', 'c0800000', '40200000', 'c0800000', '3ff8000000000000', '4010000000000000', '4010000000000000', 'c010000000000000']
    def rnd(v, mode, sign):
        if math.isinf(v): return v
        r = {'c': math.ceil, 't': math.trunc, 'r': lambda z: round(z)}[mode](v)
        return math.copysign(float(r), -1.0 if sign else 1.0) if r == 0 else float(r)
    def ops(b, bits):
        neg = b >> (bits - 1); exp = (b >> (bits - (9 if bits == 32 else 12))) & (0xff if bits == 32 else 0x7ff)
        mant = b & ((1 << (23 if bits == 32 else 52)) - 1); quiet = 1 << (22 if bits == 32 else 51)
        isn = exp == (0xff if bits == 32 else 0x7ff) and mant
        res = [b & ((1 << (bits - 1)) - 1)]
        v = f32(b) if bits == 32 else f64(b)
        for mode in 'ctr':
            if isn: res.append(b | quiet)
            else:
                r = rnd(v, mode, neg)
                res.append(b32(r) if bits == 32 else b64(r))
        return res
    V64 = [0xc004000000000000,0xbff8000000000000,0xbfe0000000000000,0x3fe0000000000000,0x3ff8000000000000,0x4004000000000000,0x8000000000000000,0xfff8000000000000,0x7e37e43c8800759c,0xc00d99999999999a]
    V32 = [0xc0200000,0xbfc00000,0xbf000000,0x3f000000,0x3fc00000,0x40200000,0x80000000,0xffc00000,0x4b800001,0xc06ccccd]
    for b in V64: out += ['%016x' % r for r in ops(b, 64)]
    for b in V32: out += ['%08x' % r for r in ops(b, 32)]
    VV = [0xc0200000,0xbfc00000,0xbf000000,0x3f000000,0x3fc00000,0x40200000,0x80000000,0xffc00000]
    WW = [0xc0200000,0,0xbf000000,0x7fc00000,0x3fc00000,0x40000000,0,0x7fc00000]
    lanes = [ops(b, 32) for b in VV]
    for k in range(4): out.append(' '.join('%08x' % l[k] for l in lanes))
    ne = []
    for a, b in zip(VV, WW):
        x, y = f32(a), f32(b)
        ne.append(0xffffffff if math.isnan(x) or math.isnan(y) or x != y else 0)
    out.append(' '.join('%08x' % v for v in ne))
    def i2f(i):
        m = abs(i)
        if m >= 1 << 24:
            sh = m.bit_length() - 24; q = m >> sh; r = m & ((1 << sh) - 1); h = 1 << (sh - 1)
            if r > h or (r == h and q & 1): q += 1
            m = q << sh
        return b32(math.copysign(float(m), -1.0 if i < 0 else 1.0)) if m else 0
    for i in [0, -1, 16777217, 0x1000001000000001, -9223372036854775807, 123456789]: out.append('%08x' % i2f(i))
    for b in [0x3ff33333, 0xbff33333, 0x60ad78ec, 0x7fc00000, 0xdf000000, 0x4f000000]:
        v = f32(b)
        if math.isnan(v) or not -2**63 <= math.trunc(v) < 2**63: out.append('8000000000000000')
        else: out.append('%016x' % (math.trunc(v) & M64))
    out += ['3f800000', '%016x' % b32(1.5), '%016x' % b64(-2.0), '40490fdb']
    print('\n'.join(out))


def i32():
    import struct
    M = 0xffffffff
    def lit(t):
        v = int(t.split(':')[0], 0)
        return v & M
    def s(x): return x - 2**32 if x >> 31 else x
    def op(o, a, b):
        if o == 'add': return (a + b) & M
        if o == 'sub': return (a - b) & M
        if o == 'mul': return (a * b) & M
        if o == 'and': return a & b
        if o == 'or': return a | b
        if o == 'xor': return a ^ b
        if o == 'shl': return (a << (b & 31)) & M
        if o == 'shr': return a >> (b & 31)
        if o == 'sar': return (s(a) >> (b & 31)) & M
        q = abs(s(a)) // abs(s(b))
        if (s(a) < 0) != (s(b) < 0): q = -q
        if o == 'div': return q & M
        return (s(a) - q * s(b)) & M
    V = ['0:i32','1:i32','-1:i32','0x7fffffff:i32','-2147483648:i32','0xffffffff:i32','123456789:i32','-98765:i32','31:i32','7:i32']
    ops = ['add','sub','mul','and','or','xor','shl','shr','sar','div','rem']
    out = []
    p32 = lambda v: out.append('%08x' % (v & M))
    p64 = lambda v: out.append('%016x' % (v & (2**64 - 1)))
    for o in ops:
        for a in V:
            for b in V:
                if o in ('div','rem') and (b.startswith('0:') or (a.startswith('-2147483648') and b in ('-1:i32','0xffffffff:i32'))): continue
                if o in ('shl','shr','sar') and b not in ('0:i32','1:i32','31:i32','7:i32'): continue
                p32(op(o, lit(a), lit(b)))
        for a in V:
            p32(op(o, lit(a), 5))
            if o in ('div','rem') and a.startswith('0:'): continue
            if o in ('shl','shr','sar') and a not in ('0:i32','1:i32','31:i32','7:i32'): continue
            p32(op(o, (-7) & M, lit(a)))
    import operator as O
    for a in V:
        for b in V:
            x, y = s(lit(a)), s(lit(b))
            r = [x == y, x != y, x < y, x <= y, x > y, x >= y]
            out.append('%02x' % sum(int(v) << k for k, v in enumerate(r)))
            out.append('%x' % int(x < y))
    def f32b(x): return struct.unpack('<I', struct.pack('<f', x))[0]
    def f64b(x): return struct.unpack('<Q', struct.pack('<d', x))[0]
    for a in V:
        x = s(lit(a))
        out.append('%x' % int(x == 0)); out.append('%x' % int(x >= 1000))
        p64(x); p64(lit(a)); p32(f32b(float(x))); p64(f64b(float(x))); p64(lit(a))
    for v in [0, -1, 0x123456789abcdef0, 0xffffffff, 0x80000000, 2147483647]:
        t = v & M; p32(t); p64(s((t + 1) & M))
    for fb in [0x3fc00000,0xbfc00000,0x4f000000,0xcf000000,0xcf000001,0x7fc00000,0x4effffff,0x60000000]:
        f = struct.unpack('<f', struct.pack('<I', fb))[0]
        if f != f or not -2**31 <= math.trunc(f) < 2**31: r = 0x80000000
        else: r = math.trunc(f) & M
        p32(r); p32(r)
    p32(5); p32(-6)
    acc = ((((3 + 4) * -5 - 6) ^ 0x7f) >> 2) & M
    for k in range(10): acc = (acc * 1103515245 + 12345) & M
    p32(acc)
    for x in [0x01020304, (-2) & M]:
        p64(0x89abcdef << 32 | x); p32(0x89abcdef); p64(0xffffffff)
    print('\n'.join(out))


def f32x4():
    from fractions import Fraction as Fr
    def f(u): return struct.unpack('<f', struct.pack('<I', u))[0]
    def u(x): return struct.unpack('<I', struct.pack('<f', x))[0]
    def isn(b): return (b & 0x7f800000) == 0x7f800000 and (b & 0x7fffff)
    def rnd(q):
        if q == 0: return 0
        neg = q < 0; q = abs(q)
        e = q.numerator.bit_length() - q.denominator.bit_length()
        while Fr(2) ** e > q: e -= 1
        while Fr(2) ** (e + 1) <= q: e += 1
        e = max(e, -126)
        m = q / Fr(2) ** (e - 23)
        n = m.numerator // m.denominator; r = m - n
        if r > Fr(1, 2) or (r == Fr(1, 2) and n & 1): n += 1
        v = float(n) * 2.0 ** (e - 23)
        return u(-v if neg else v)
    def fma(a, b, c):
        if any(isn(x) for x in (a, b, c)) or any(math.isinf(f(x)) for x in (a, b, c)):
            return u(f(a) * f(b) + f(c))
        return rnd(Fr(f(a)) * Fr(f(b)) + Fr(f(c)))
    def ar(fn, a, b): return [fn(x, y) for x, y in zip(a, b)]
    def fop(x, y, op):
        if op == '/' and f(y) == 0:
            if isn(x) or f(x) == 0: return 0xffc00000 if not isn(x) else x | 0x400000
            return u(math.copysign(math.inf, f(x)) * math.copysign(1, f(y)))
        if isn(x): return x | 0x400000
        if isn(y): return y | 0x400000
        X, Y = Fr(f(x)), Fr(f(y))
        r = rnd({'+': X + Y, '-': X - Y, '*': X * Y, '/': X / Y if Y else 0}[op])
        if r == 0: r = u({'+': f(x) + f(y), '-': f(x) - f(y), '*': f(x) * f(y), '/': f(x) / f(y) if f(y) else 0.0}[op]) & 0x80000000
        return r
    def mn(x, y): return y if isn(x) or isn(y) else (x if f(x) < f(y) else y)
    def mx(x, y): return y if isn(x) or isn(y) else (x if f(x) > f(y) else y)
    def cmp(x, y, o): un = isn(x) or isn(y); return 0xffffffff if ((un or f(x) != f(y)) if o == 'ne' else (not un and {'eq': f(x) == f(y), 'lt': f(x) < f(y), 'le': f(x) <= f(y), 'gt': f(x) > f(y), 'ge': f(x) >= f(y)}[o])) else 0
    out = []
    pv = lambda l: out.append(' '.join('%08x' % v for v in l))
    A = [0x3fc00000,0xc0000000,0x7fc00000,0x80000000]; B = [0x40000000,0xc0400000,0x3f800000,0x00000000]
    C = [0x40800000,0x3e800000,0xbf800000,0x501502f9]; F = [0xbfc00000,0x40200000,0xbf000000,0x4e6e6b28]
    P = [0x3f8ccccd,0x40066666,0xc0533333,0x3dcccccd]; Q = [0x3fb33333,0xbf19999a,0x40a33333,0x41200000]
    for a, b in [(A, B), (P, Q)]:
        for o in ['+', '-', '*', '/']: pv(ar(lambda x, y: fop(x, y, o), a, b))
        pv(ar(mn, a, b)); pv(ar(mx, a, b)); pv(ar(lambda x, y: x & y, a, b)); pv(ar(lambda x, y: x | y, a, b)); pv(ar(lambda x, y: x ^ y, a, b)); pv(ar(lambda x, y: (~x & 0xffffffff) & y, a, b))
        for o in ['eq', 'ne', 'lt', 'le', 'gt', 'ge']: pv(ar(lambda x, y: cmp(x, y, o), a, b))
        pv(ar(mn, b, a))
    def un(x, mode):
        if mode == 'abs': return x & 0x7fffffff
        if isn(x): return x | 0x400000
        v = f(x)
        if mode == 'sqrt': return 0xffc00000 if v < 0 else (x if v == 0 else rnd_sqrt(x))
        if math.isinf(v): return x
        r = {'floor': math.floor, 'ceil': math.ceil, 'trunc': math.trunc, 'round': round}[mode](v)
        return u(math.copysign(0.0, v)) if r == 0 else u(float(r))
    def rnd_sqrt(x):
        v = Fr(f(x))
        r = u(math.sqrt(f(x)))
        best = min((r - 1, r, r + 1), key=lambda c: abs(Fr(f(c)) ** 2 - v))
        return best
    for v in (C, F):
        for mode in ['sqrt', 'floor', 'ceil', 'trunc', 'round', 'abs']: pv([un(x, mode) for x in v])
    fs = 0x40490fdb
    for k in range(4): out.append('%08x' % P[k])
    for k in range(3): pv([fs if i == k else P[i] for i in range(4)])
    pv(P[:3] + [u(9.5)])
    pv([fs] * 4); pv([u(-0.25)] * 4)
    def dot(a, b, n):
        acc = fop(a[0], b[0], '*')
        for k in range(1, n): acc = fma(a[k], b[k], acc)
        return acc
    for a, b in [(P, Q), (Q, C)]: out.append('%08x' % dot(a, b, 3)); out.append('%08x' % dot(a, b, 4))
    pv([fma(P[k], Q[k], F[k]) for k in range(4)])
    lt = ar(lambda x, y: cmp(x, y, 'lt'), P, Q)
    pv([P[k] if lt[k] else Q[k] for k in range(4)])
    s1 = ar(lambda x, y: fop(x, y, '+'), P, Q); s2 = ar(lambda x, y: fop(x, y, '*'), s1, A); s3 = ar(lambda x, y: fop(x, y, '-'), s2, B)
    s4 = ar(mx, s3, C); s5 = ar(mn, s4, F); pv([fma(s5[k], P[k], Q[k]) for k in range(4)])
    pv(ar(lambda x, y: fop(x, y, '+'), Q, Q)); out.append('11223344')
    print('\n'.join(out))

def vec4ops():
    from fractions import Fraction as Fr
    def f(b): return struct.unpack('<f', struct.pack('<I', b))[0]
    def u(x):
        if math.isnan(x): return 0x7fc00000
        try: return struct.unpack('<I', struct.pack('<f', x))[0]
        except OverflowError: return 0x7f800000 if x > 0 else 0xff800000
    def rnd(q):
        if q == 0: return 0
        neg = q < 0; q = abs(q)
        e = q.numerator.bit_length() - q.denominator.bit_length()
        while Fr(2) ** e > q: e -= 1
        while Fr(2) ** (e + 1) <= q: e += 1
        e = max(e, -126)
        m = q / Fr(2) ** (e - 23)
        n = m.numerator // m.denominator; r = m - n
        if r > Fr(1, 2) or (r == Fr(1, 2) and n & 1): n += 1
        return u(-float(n) * 2.0 ** (e - 23) if neg else float(n) * 2.0 ** (e - 23))
    def fin(*l): return all(not math.isnan(f(x)) and not math.isinf(f(x)) for x in l)
    def mul(x, y): return u(f(x) * f(y))
    def sub(x, y): return u(f(x) - f(y))
    def div(x, y): return u(f(x) / f(y)) if f(y) != 0 else u(math.nan)
    def fma(a, b, c): return rnd(Fr(f(a)) * Fr(f(b)) + Fr(f(c))) if fin(a, b, c) else u(f(a) * f(b) + f(c))
    def sqrt(x): return u(math.nan) if math.isnan(f(x)) or f(x) < 0 else u(math.sqrt(f(x)))
    def len3(v): return sqrt(fma(v[2], v[2], fma(v[1], v[1], mul(v[0], v[0]))))
    def cross(a, b):
        p = [1, 2, 0]
        c = [sub(mul(b[p[i]], a[i]), mul(a[p[i]], b[i])) for i in range(3)]
        return [c[1], c[2], c[0], 0]
    def norm(v):
        l = len3(v)
        return [div(v[k], l) for k in range(3)] + [0] if not math.isnan(f(l)) and f(l) > 0 else [0] * 4
    out = []
    pv = lambda l: out.append(' '.join('%08x' % x for x in l))
    P = [0x3f8ccccd, 0x40066666, 0xc0533333, 0x3dcccccd]; Q = [0x3fb33333, 0xbf19999a, 0x40a33333, 0x41200000]
    Z = [0, 0x80000000, 0, 0x40a00000]; T = [0x40400000, 0x40800000, 0, 0x7fc00000]; N = [0x7fc00000, 0x3f800000, 0, 0]
    pv([Q[1], P[2], u(1.25), u(7.5)])
    L = lambda pat, a, b: [(b if c.isupper() else a)['xyzw'.index(c.lower())] for c in pat]
    for pat in ['yzxw', 'wzyx', 'zzzz', 'xyzw', 'xyXY', 'ZWyx', 'xYzW', 'WZYX', 'wwXz', 'zyxw']: pv(L(pat, P, Q))
    for a, b in [(P, Q), (T, Z), (N, P)]:
        pv(cross(a, b)); pv(cross(a, a)); out.append('%08x' % len3(a)); pv(norm(a)); pv(norm(b))
    pv(norm([0x7f000000, 0x7f000000, 0, 0]))
    W = Q[:3] + [T[3]]
    pv(W[1:] + [0]); pv(W)
    print('\n'.join(out))

def u32ops():
    out = []
    def pairs(vals, nd):
        M = 2 ** (4 * nd) - 1
        for a in vals:
            for b in vals:
                m = (a < b) | (a <= b) << 1 | (a > b) << 2 | (a >= b) << 3
                out.append('%x' % m if b == 0 else '%x %0*x %0*x' % (m, nd, a // b, nd, a % b))
    T = [0, 1, 7, 0x7fffffff, 0x80000000, 0xfffffff9, 0xffffffff, 0x12345678]
    U = [0, 1, 7, 2**63 - 1, 2**63, 2**64 - 7, 2**64 - 1, 0x123456789abcdef0]
    pairs(T, 8); pairs(U, 16)
    out.append('%08x' % max(0x80000000, 5)); out.append('%016x' % min(2**64 - 1, 5))
    acc, cnt = 0, 0
    for v in T:
        acc2 = (acc + v) & 0xffffffff
        x = v ^ acc2
        cnt += v < 0x80000000
        acc = (x - v) & 0xffffffff
    out.append('%016x' % (acc | cnt << 32))
    print('\n'.join(out))

def i32x4():
    M = 0xffffffff
    def s(x): return x - 2**32 if x >> 31 else x
    def f(b): return struct.unpack('<f', struct.pack('<I', b))[0]
    def fb(x): return struct.unpack('<I', struct.pack('<f', x))[0]
    out = []
    pv = lambda l: out.append(' '.join('%08x' % (v & M) for v in l))
    def shl(x, c): return 0 if c > 31 else (x << c) & M
    def shr(x, c): return 0 if c > 31 else x >> c
    def sar(x, c): return (s(x) >> min(c, 31)) & M
    def bins(A, B):
        z = list(zip(A, B))
        pv([a + b for a, b in z]); pv([a - b for a, b in z]); pv([s(a) * s(b) for a, b in z])
        pv([a & b for a, b in z]); pv([a | b for a, b in z]); pv([a ^ b for a, b in z]); pv([~a & b for a, b in z])
        pv([M if a == b else 0 for a, b in z]); gt = [M if s(a) > s(b) else 0 for a, b in z]; pv(gt)
        pv([a if s(a) < s(b) else b for a, b in z]); pv([a if s(a) > s(b) else b for a, b in z])
        pv([shl(a, 5) for a in A]); pv([shr(a, 31) for a in A]); pv([sar(a, 40) for a in A]); pv([0] * 4)
        pv([shl(a, b) for a, b in z]); pv([shr(a, b) for a, b in z]); pv([sar(a, b) for a, b in z])
        pv([a if g else b for (a, b), g in zip(z, gt)])
    u = lambda l: [x & M for x in l]
    A = u([7, -3, 0x7fffffff, 0x80000000]); B = u([7, 5, -1, 33]); C = u([0x12345678, -100, 1, 31]); D = u([-2, 2, 40, -1])
    bins(A, B); bins(C, D)
    out.append('%08x' % (((C[0] + C[3]) ^ C[2]) & M))
    pv([C[0], 99, C[2], C[3]]); pv(C[:3] + [77]); pv([99] * 4); pv([(-5) & M] * 4)
    pv(C[::-1]); pv([C[0], 99, C[2], 99])
    def cvtt(x):
        if math.isnan(x) or not (-2**31 <= math.trunc(x) < 2**31): return 0x80000000
        return math.trunc(x) & M
    pv([cvtt(x) for x in (2.75, -2.75, math.nan, f(fb(3e9)))])
    pv([fb(float(s(a))) for a in A])
    def add(b):
        x = f(b)
        if math.isnan(x): return b | 0x400000
        return fb(x + x)
    pv([add(a) for a in A])
    def h(ix, iy):
        h0 = ((ix * 0x27D4EB2D) ^ (iy * 0x165667B1)) & M
        h1 = h0 ^ (h0 >> 15); h2 = (h1 * 0x1B873593) & M; h3 = h2 ^ (h2 >> 13)
        return fb((h3 & 0xFFFFFF) * 2.0 ** -24)
    pv([h(x & M, y & M) for x, y in [(3, -7), (4, -7), (3, -6), (4, -6)]])
    W = [C[3], C[0], C[1], C[2]]
    pv([(w + c) & M for w, c in zip(W, C)])
    print('\n'.join(out))


def tex():
    M = 2**64 - 1
    def fnv(h, v): return ((h ^ v) * 1099511628211) & M
    def fb(x): return struct.unpack('<I', struct.pack('<f', x))[0]
    out = []
    acc = 14695981039346656037
    for h in range(65536):
        f = struct.unpack('<e', h.to_bytes(2, 'little'))[0]
        acc = fnv(acc, 0x7fc00000 if f != f else fb(f))
    out.append('%x 0' % acc)
    acc = 14695981039346656037
    for i in range(65552):
        b = (i * 65521) & 0xffffffff
        if (b >> 23) & 255 == 255: b = 0
        f = struct.unpack('<f', b.to_bytes(4, 'little'))[0]
        try: h = int.from_bytes(struct.pack('<e', f), 'little')
        except OverflowError: h = 0x7c00 | (0x8000 if b >> 31 else 0)
        acc = fnv(acc, h)
    out.append('%x' % acc)
    out.append('0')
    def tex_obj(w, h, d, comps, vals, linear, border, mips=None):
        return dict(w=w, h=h, d=d, comps=comps, levels=[vals] + (mips or []), linear=linear, border=border)
    def fetch(t, lvl, x, y, z):
        w, h, d = max(1, t['w'] >> lvl), max(1, t['h'] >> lvl), max(1, t['d'] >> lvl)
        if not (0 <= x < w and 0 <= y < h and 0 <= z < d):
            if t['border']: return [0.0] * 4
            x, y, z = min(max(x, 0), w - 1), min(max(y, 0), h - 1), min(max(z, 0), d - 1)
        c = t['comps']; base = ((z * h + y) * w + x) * c
        v = t['levels'][lvl][base:base + c]
        return v + [0.0] * (3 - c if c < 3 else 0) + ([1.0] if c < 4 else [])
    def lerp(a, b, t): return [x + t * (y - x) for x, y in zip(a, b)]
    def level(t, lvl, u, v, wc, d3):
        dims = [max(1, t['w'] >> lvl), max(1, t['h'] >> lvl), max(1, t['d'] >> lvl)]
        cs = [u, v, wc if d3 else 0.0]
        if not t['linear']:
            i = [math.floor(c * n) for c, n in zip(cs, dims)]
            if not d3: i[2] = 0
            return fetch(t, lvl, *i)
        xs = [c * n - 0.5 for c, n in zip(cs, dims)]
        i0 = [math.floor(x) for x in xs]; a = [x - f for x, f in zip(xs, i0)]
        if not d3: i0[2] = 0; a[2] = 0.0
        def f(dx, dy, dz): return fetch(t, lvl, i0[0] + dx, i0[1] + dy, i0[2] + dz)
        j0 = lerp(lerp(f(0, 0, 0), f(1, 0, 0), a[0]), lerp(f(0, 1, 0), f(1, 1, 0), a[0]), a[1])
        if not d3: return j0
        j1 = lerp(lerp(f(0, 0, 1), f(1, 0, 1), a[0]), lerp(f(0, 1, 1), f(1, 1, 1), a[0]), a[1])
        return lerp(j0, j1, a[2])
    def sample(t, c, lod, d3):
        top = len(t['levels']) - 1
        l = min(max(lod, 0.0), float(top)); lf = math.floor(l); tt = l - lf
        r = level(t, int(lf), *c, d3)
        return lerp(r, level(t, int(lf) + 1, *c, d3), tt) if tt > 0 else r
    def pv(v): out.append(' '.join('%x' % fb(x) for x in v))
    t0 = tex_obj(4, 4, 2, 1, [((3 * k) & 15) * 0.25 for k in range(32)], True, False)
    pv(sample(t0, (0.375, 0.5, 0.25), 0.0, True)); pv(sample(t0, (-0.25, 1.5, 0.875), 0.0, True)); pv(sample(t0, (0.5, 0.3125, 0.5), 3.0, True))
    t1 = tex_obj(2, 2, 2, 4, [q * 0.5 - 3.0 for q in range(32)], False, True)
    pv(sample(t1, (0.75, 0.25, 0.75), 0.0, True)); pv(sample(t1, (1.25, 0.25, 0.75), 0.0, True)); pv(fetch(t1, 0, 1, 0, 1))
    v2 = [((5 * r) & 7) * 0.125 for r in range(40)]
    t2 = tex_obj(4, 4, 1, 2, v2[:32], True, False, [v2[32:40]])
    for lod in (0.0, 0.5, 7.0, -1.0): pv(sample(t2, (0.375, 0.625, 0.0), lod, False))
    def u8(v): return int(round(min(max(v, 0.0), 1.0) * 255))
    px = [u8(x) for x in (0.5, 1.5, -0.25, struct.unpack('<f', struct.pack('<f', 0.0039215689))[0])]
    out.append('%x' % int.from_bytes(bytes([0, 0, 0, 0] + px), 'little'))
    def un(b): return struct.unpack('<f', struct.pack('<f', b / 255))[0] if b not in (0, 255) else b / 255
    pv([un(b) for b in px])
    hs = []
    for f in (65520.0, 1.0009765625, 0.000030517578125, -1.00146484375):
        try: hs.append(int.from_bytes(struct.pack('<e', f), 'little'))
        except OverflowError: hs.append(0x7c00)
    out.append('%x' % sum(h << (16 * k) for k, h in enumerate(hs)))
    print('\n'.join(out))

def half_model():
    import re
    from fractions import Fraction
    def rne(q):
        n = q.numerator // q.denominator
        r = q - n
        return n + 1 if r > Fraction(1, 2) or (r == Fraction(1, 2) and n & 1) else n
    def f2h(b):
        sg = 0x8000 if b >> 31 else 0
        e, m = (b >> 23) & 255, b & 0x7fffff
        if e == 255: return sg | 0x7c00 | ((0x200 | (m >> 13)) if m else 0)
        v = Fraction(m if e == 0 else m | 0x800000) * Fraction(2) ** ((1 if e == 0 else e) - 150)
        if v < Fraction(2) ** -14: return sg | rne(v / Fraction(2) ** -24)
        k = -14
        while v >= Fraction(2) ** (k + 1): k += 1
        n = rne(v / Fraction(2) ** (k - 10))
        if n == 2048: k, n = k + 1, 1024
        return sg | (0x7c00 if k + 15 >= 31 else ((k + 15) << 10) | (n - 1024))
    def h2f(h):
        sg = (h & 0x8000) << 16
        e, m = (h >> 10) & 31, h & 1023
        if e == 31: return sg | 0x7f800000 | ((m << 13) | (0x400000 if m else 0))
        v = Fraction(m) * Fraction(2) ** -24 if e == 0 else Fraction(m | 1024) * Fraction(2) ** (e - 25)
        return sg | struct.unpack('<I', struct.pack('<f', float(v)))[0]
    return f2h, h2f


def hin(name):
    import re
    src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tests', 'rig', name)).read()
    return [int(x, 16) for x in re.findall(r'0x([0-9a-f]+):i32', re.search(r'data hin: i32 \[(.*?)\]', src).group(1))]


def half():
    f2h, h2f = half_model()
    vals = hin('half.rig')
    out, hs = [], [f2h(b) for b in vals]
    for h in hs: out.append('%04x %08x' % (h, h2f(h)))
    for j in range(len(hs) // 4): out.append(' '.join('%08x' % h2f(hs[4 * j + k]) for k in range(4)))
    for c in ('65520.0', '65519.0', '1.00048828125', '1.00146484375', '2.98023223876953125e-8', '-2.98023223876953125e-8', '8.94069671630859375e-8', '-inf', 'nan', '1e-45', '0.333333343267'):
        out.append('%04x' % f2h(struct.unpack('<I', struct.pack('<f', float(c)))[0]))
    out.append('%04x %08x' % (hs[2], h2f(hs[2])))
    out.append('%08x' % h2f(hs[2]))
    print('\n'.join(out))


def half8():
    f2h, h2f = half_model()
    vals = hin('half8.rig')
    out = []
    for j in range(len(vals) // 8):
        hs = [f2h(b) for b in vals[8 * j:8 * j + 8]]
        out.append(' '.join('%04x' % h for h in hs))
        out.append(' '.join('%08x' % h2f(h) for h in hs))
    print('\n'.join(out))


def wave3():
    def f32(x): return struct.unpack('<f', struct.pack('<f', x))[0]
    def bits(x): return struct.unpack('<I', struct.pack('<f', x))[0]
    def add(a, b): return f32(a + b)
    def h4(v): return add(add(v[0], v[1]), add(v[2], v[3]))
    def h8(v): return h4([add(v[i], v[i + 4]) for i in range(4)])
    out = []
    for v in F8:
        v = [f32(x) for x in v]
        out.append('%08x %08x' % (bits(h8(v)), bits(h4(v[:4]))))
    for v in I8:
        out.append('%08x %08x' % (sum(v) & 0xffffffff, sum(v[:4]) & 0xffffffff))
    for w in U4:
        out.append(' '.join('%x' % ((w >> (4 * k)) & 15) for k in range(8)))
    print('\n'.join(out))


F8 = [[16777216.0, 1.0, 1.0, 1.0, -16777216.0, 1.0, 0.5, 0.25], [1.5, 16777216.0, -3.0, 0.75, 2.0, -16777216.0, 1.0, 3.0],
      [65536.0, 0.001953125, -65536.0, 0.001953125, 3.0, -0.5, 7.25, 1024.0], [33554432.0, 3.0, 5.0, -33554432.0, 1.0, 1.0, 1.0, 1.0]]
I8 = [[0x7fffffff, 1, 0x7fffffff, 1, -1, -2, 3, 4], [-0x80000000, -1, 5, 6, 7, 8, 9, 10], [1, 2, 3, 4, 5, 6, 7, 8], [0x40000000] * 8]
U4 = [0x76543210, 0xfedcba98, 0x89abcdef, 0x0f0f0f0f, 0xffffffff, 0x00000000, 0x12345678, 0x80000001]


def clampfp():
    cv = [0x7fc00000, 0xff800000, 0xbfc00000, 0x80000000, 0, 0x40200000, 0x7f800000]
    dv = [0x7ff8000000000000, 0xfff0000000000000, 0xbff8000000000000, 0x8000000000000000, 0, 0x4004000000000000, 0x7ff0000000000000]
    def val(b, w): return struct.unpack('<f' if w == 4 else '<d', struct.pack('<I' if w == 4 else '<Q', b))[0]
    def mx(a, b, w): return a if val(a, w) > val(b, w) else b
    def mn(a, b, w): return a if val(a, w) < val(b, w) else b
    out = []
    for n in range(343):
        i, j, k = n // 49, n % 49 // 7, n % 7
        out.append('%08x %016x' % (mn(mx(cv[i], cv[j], 4), cv[k], 4), mn(mx(dv[i], dv[j], 8), dv[k], 8)))
    print('\n'.join(out))


def f64x4():
    from fractions import Fraction as Fr
    def d(x): return struct.unpack('<Q', struct.pack('<d', x))[0]
    def v(b): return struct.unpack('<d', struct.pack('<Q', b))[0]
    def isn(b): return (b >> 52) & 0x7ff == 0x7ff and b & ((1 << 52) - 1)
    DN = 0xfff8000000000000
    q = lambda b: b | (1 << 51)
    INF = 0x7ff0000000000000
    A=[d(1.5),d(-2.0),d(1/3),d(-0.0),d(0.0),d(float('inf')),d(float('-inf')),0x7FF8000000000123,0x7FF0000000000001,0x1,0x000FFFFFFFFFFFFF,d(1e308),d(-1e-300),d(3.0),d(2.0**-1022),d(0.1)]
    B=[d(2.5),d(-0.0),d(3.0),d(0.0),d(-0.0),d(0.0),d(5.0),d(1.0),d(2.0),0x1,d(-1.0),d(10.0),d(1e-300),0xFFF8000000000456,d(0.5),d(0.2)]
    C=[d(1.0),d(7.0),d(-1/3),0x7FF8000000000789,d(-0.0),d(1.0),d(float('inf')),d(2.0),d(3.0),0x8000000000000001,d(1.0),d(-1e308),d(1e-300),d(4.0),d(-2.0**-1022),d(-0.02)]
    def res(r): return DN if math.isnan(r) else d(r)
    def bn(f):
        def g(a, b):
            if isn(a): return q(a)
            if isn(b): return q(b)
            return f(v(a), v(b))
        return g
    def div(x, y):
        if y == 0:
            if x == 0: return DN
            return d(math.copysign(math.inf, x) * math.copysign(1.0, y))
        return res(x / y)
    def mn(a, b): return b if isn(a) or isn(b) else (a if v(a) < v(b) else b)
    def mx(a, b): return b if isn(a) or isn(b) else (a if v(a) > v(b) else b)
    def fma(a, b, c):
        for x in (a, b, c):
            if isn(x): return q(x)
        x, y, z = v(a), v(b), v(c)
        if (math.isinf(x) and y == 0) or (math.isinf(y) and x == 0): return DN
        if math.isinf(x) or math.isinf(y):
            p = math.copysign(math.inf, x) * math.copysign(1.0, y)
            return DN if math.isinf(z) and z != p else d(p)
        if math.isinf(z): return c
        try: return d(math.fma(x, y, z))
        except OverflowError:
            e = Fr(x) * Fr(y) + Fr(z)
            return INF | (1 << 63 if e < 0 else 0)
    ops = [bn(lambda x, y: res(x + y)), bn(lambda x, y: res(x - y)), bn(lambda x, y: res(x * y)), bn(div), mn, mx]
    out = []
    for f in ops:
        for j in range(4): out.append([f(A[4*j+k], B[4*j+k]) for k in range(4)])
    for j in range(4): out.append([fma(A[4*j+k], B[4*j+k], C[4*j+k]) for k in range(4)])
    for j in range(4): out.append([A[4*j+k] & ~(1 << 63) for k in range(4)])
    out.append([A[3], A[2], A[1], A[0]])
    out.append([d(9.5), A[3], A[0], d(-7.25)])
    for l in out: print(' '.join('%016x' % x for x in l))
    CO = [[0.0200833655642112, 0.0675, 0.2065720838261, 0.00094469], [0.0401667311284224, 0.135, 0.4131441676522, 0.00188938],
          [0.0200833655642112, 0.0675, 0.2065720838261, 0.00094469], [-1.5610180758007182, -1.1429805025399, -0.3695273773512, -1.9111970674260],
          [0.6413515380575631, 0.4127993206829, 0.1958157126558, 0.9149758348014]]
    DC = [0.001, -0.0025, 0.0005, 0.0000125]
    M = (1 << 64) - 1
    s, h = 88172645463325252, 0xcbf29ce484222325
    z1 = [0.0] * 4; z2 = [0.0] * 4
    for blk in range(3):
        xs = []
        for i in range(960):
            s ^= (s << 13) & M; s ^= s >> 7; s ^= (s << 17) & M
            xs.append(float(s >> 11) * 2.0 ** -52 - 1.0)
        ys = []
        for i in range(240):
            for k in range(4):
                x = xs[4*i+k]
                b0, b1, b2, a1, a2 = (CO[r][k] for r in range(5))
                y = math.fma(b0, x, z1[k]); t1 = math.fma(b1, x, z2[k])
                z1[k] = t1 - a1 * y; z2[k] = b2 * x - a2 * y
                ys.append(y)
        for y in ys + z1 + z2: h = ((h ^ d(y)) * 1099511628211) & M
    print('%016x' % h)
    for k in range(4): print(' '.join('%016x' % d(math.fma(DC[l], float(k), CO[0][l])) for l in range(4)))
    def tw(p, qq, s): return bn(lambda x, y: res(x + y))(bn(lambda x, y: res(x * y))(p, d(s)), qq)
    f = []
    for k in range(4):
        a, c = A[k], C[k]
        r1 = tw(a, c, 2.0); r2 = tw(r1, d(0.75), -0.5); r3 = tw(a, r2, 3.0)
        sm = bn(lambda x, y: res(x + y))(r3, d(0.75))
        f.append(fma(sm, c, a))
    print(' '.join('%016x' % x for x in f))
    NI, PI, SN, QN = 0xfff0000000000000, 0x7ff0000000000000, 0x7ff0000000000001, 0x7ff8000000000099
    print(' '.join('%016x' % fma(d(1e308), d(10.0), z) for z in (NI, PI, d(1.0), d(-1e308))))
    M = [SN, d(-0.0), d(0.0), QN]
    print(' '.join('%016x' % mn(d(1.0), z) for z in M))
    print(' '.join('%016x' % mx(z, d(1.0)) for z in M))

{'f64x4': f64x4, 'clampfp': clampfp, 'half8': half8, 'wave3': wave3, 'half': half, 'i32x4': i32x4, 'u32ops': u32ops, 'vec4ops': vec4ops, 'tex': tex, 'f32x4': f32x4, 'i32': i32, 'fpops': fpops, 'vecfp': vecfp, 'vecshift': vecshift, 'scalarfp': scalarfp}[sys.argv[1]]()
