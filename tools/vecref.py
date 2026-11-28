import math
import struct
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


{'vecfp': vecfp, 'vecshift': vecshift, 'scalarfp': scalarfp}[sys.argv[1]]()
