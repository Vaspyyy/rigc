import struct, sys
p, mode = sys.argv[1], sys.argv[2]
b = bytearray(open(p, "rb").read())
def fnv(d):
    h = 1469598103934665603
    for x in d:
        h = ((h ^ x) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h
if mode == "flip":
    b[32 + 40] ^= 0x55
elif mode == "vendor":
    v = struct.unpack_from("<I", b, 32 + 8)[0]
    struct.pack_into("<I", b, 32 + 8, v ^ 1)
    struct.pack_into("<Q", b, 24, fnv(b[32:]))
elif mode == "key":
    k = struct.unpack_from("<Q", b, 8)[0]
    struct.pack_into("<Q", b, 8, k ^ 1)
elif mode == "truncate":
    b = b[:20]
elif mode == "garbage":
    b = bytearray(b"not a cache file\n" * 64)
open(p, "wb").write(b)
