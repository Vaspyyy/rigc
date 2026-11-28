import random
import struct
import sys

seed, nrec, path = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
bad = sys.argv[4:]
r = random.Random(seed)
vals, rows = [], []
for rec in range(nrec):
    row = []
    for k in range(20):
        c = k % 10
        if c == 4:
            v = r.randrange(0, 2 ** 32)
            row.append('0x%x:i32' % v)
            vals.append(struct.pack('<I', v))
        elif c == 9:
            v = r.randrange(0, 256)
            row.append('%d:u8' % v)
            vals.append(bytes([v]))
            row.append('%d:u8' % (255 - v))
            vals.append(bytes([255 - v]))
            row.append('0:u8, 0:u8')
            vals.append(b'\0\0')
        else:
            f = struct.unpack('<f', struct.pack('<f', r.uniform(-1e4, 1e4) * 10.0 ** r.randint(-30, 30)))[0]
            row.append(repr(f) if r.random() < 0.5 else '%.9g' % f)
            vals.append(struct.pack('<f', f))
    rows.append('  ' + ', '.join(row))
for b in bad:
    i = int(b)
    rows[i] = '  bad' + str(i) + ', ' + rows[i].strip()
src = ['import "std/fmt.rig"', '', 'data RECS: f32 [', ',\n'.join(rows), ']', '''
fn main() -> i64 {
entry:
  %p: ptr = data RECS
  %n: i64 = sizeof RECS
  %w: ptr = call w_new(1:i64, 4096:i64)
  br l(0:i64, 1469598103934665603:i64)
l(%i: i64, %h: i64):
  %q: ptr = ptradd.ptr %p, %i
  %b: i64 = load8.i64 %q
  %x: i64 = xor.i64 %h, %b
  %h2: i64 = mul.i64 %x, 1099511628211:i64
  %i2: i64 = add.i64 %i, 1:i64
  %m: bool = lt.i64 %i2, %n
  br %m, l(%i2, %h2), done(%h2)
done(%hf: i64):
  call w_i64(%w, %n)
  call w_char(%w, 32:i64)
  call w_u64_hex(%w, %hf)
  call w_char(%w, 10:i64)
  %f: i64 = call w_flush(%w)
  ret 0:i64
}''']
open(path, 'w').write('\n'.join(src) + '\n')
h = 1469598103934665603
blob = b''.join(vals)
for x in blob: h = ((h ^ x) * 1099511628211) & (2 ** 64 - 1)
print('%d %x' % (len(blob), h))
