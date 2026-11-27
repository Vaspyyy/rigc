import sys

M = (1 << 64) - 1


def parse(argv):
    o = {"frames": 100, "w": 64, "h": 48, "seed": 1, "glider": False, "dump": False}
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--headless":
            i += 1
        elif a == "--dump":
            o["dump"] = True
            i += 1
        elif a == "--frames":
            o["frames"] = int(argv[i + 1])
            i += 2
        elif a == "--seed":
            o["seed"] = int(argv[i + 1])
            i += 2
        elif a == "--size":
            w, h = argv[i + 1].split("x")
            o["w"], o["h"] = int(w), int(h)
            i += 2
        elif a == "--pattern":
            o["glider"] = argv[i + 1] == "glider"
            i += 2
        else:
            raise SystemExit("bad arg " + a)
    return o


def seed_grid(w, h, seed):
    g = [[0] * (w + 2) for _ in range(h + 2)]
    s = (seed ^ 0x9E3779B97F4A7C15) & M
    if s == 0:
        s = 1
    for y in range(h):
        for x in range(w):
            s ^= (s << 13) & M
            s ^= s >> 7
            s ^= (s << 17) & M
            g[y + 1][x + 1] = 1 if ((s >> 32) & 3) == 0 else 0
    return g


def glider_grid(w, h):
    g = [[0] * (w + 2) for _ in range(h + 2)]
    for x, y in ((2, 1), (3, 2), (1, 3), (2, 3), (3, 3)):
        g[y + 1][x + 1] = 1
    return g


def step(g, w, h):
    n = [[0] * (w + 2) for _ in range(h + 2)]
    for y in range(1, h + 1):
        up, mid, dn, out = g[y - 1], g[y], g[y + 1], n[y]
        for x in range(1, w + 1):
            k = up[x - 1] + up[x] + up[x + 1] + mid[x - 1] + mid[x + 1] + dn[x - 1] + dn[x] + dn[x + 1]
            out[x] = 1 if k == 3 or (mid[x] and k == 2) else 0
    return n


def main():
    o = parse(sys.argv[1:])
    w, h = o["w"], o["h"]
    g = glider_grid(w, h) if o["glider"] else seed_grid(w, h, o["seed"])
    for _ in range(o["frames"]):
        g = step(g, w, h)
    hs = 0xCBF29CE484222325
    alive = 0
    for y in range(1, h + 1):
        for x in range(1, w + 1):
            v = g[y][x]
            alive += v
            hs = ((hs ^ v) * 0x100000001B3) & M
    print("gen=%d alive=%d hash=%x" % (o["frames"], alive, hs))
    if o["dump"]:
        for y in range(1, h + 1):
            print("".join("#" if g[y][x] else "." for x in range(1, w + 1)))


main()
