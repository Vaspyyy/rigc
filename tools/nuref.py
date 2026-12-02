M = 1 << 64
slot = [((i * 2654435761 % M) >> 13) & 3 for i in range(256)]
s2 = [((i * 7) >> 2) & 1 for i in range(256)]
cnt = [((i * 5) & 3) + 1 for i in range(256)]
blk = [2, 0, 3, 1]


def tex(s, t):
    return s * 1000 + t


out = [0] * 4096
for i in range(256):
    t = i & 63
    out[i * 4:i * 4 + 2] = [tex(slot[i], t)] * 2
    out[1024 + i * 4] = sum(tex(blk[(i + k) & 3], (i + k) & 63) for k in range(cnt[i]))
    out[2048 + i * 4:2048 + i * 4 + 3] = [tex(2, t), tex(3, t), tex(2, 1 + 4 * 2 + 16 * 3)]
    out[3072 + i * 4] = tex(0, t) + tex(1, t)
img = [[0] * 64, [0] * 64]
for i in range(64):
    img[s2[i]][i] = i + 1


def wsum(a):
    return sum((j + 1) * v for j, v in enumerate(a))


print("out_sum=%d\nimg0_sum=%d\nimg1_sum=%d" % (wsum(out), wsum(img[0]), wsum(img[1])))
