import struct, sys
src, dst, target = sys.argv[1], sys.argv[2], int(sys.argv[3])
b = open(src, "rb").read()
assert len(b) % 4 == 0 and b[:4] == bytes.fromhex("03022307")
w = list(struct.unpack("<%dI" % (len(b) // 4), b))
head = {17, 10, 11, 14, 15, 16, 331, 7, 4}
i = 5
while i < len(w) and (w[i] & 0xFFFF) in head:
    i += w[i] >> 16
pad = (target - len(b)) // 4
assert target % 4 == 0 and pad >= 2, (target, len(b))
ins = []
while pad:
    n = min(pad, 65535)
    if pad - n == 1:
        n -= 1
    s = b"x" * ((n - 1) * 4 - 1) + b"\0"
    ins += [(n << 16) | 4] + list(struct.unpack("<%dI" % (n - 1), s))
    pad -= n
out = w[:i] + ins + w[i:]
open(dst, "wb").write(struct.pack("<%dI" % len(out), *out))
assert len(out) * 4 == target
