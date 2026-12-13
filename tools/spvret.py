import sys
bad = []
nf = 0
cur = None
rets = 0
for line in sys.stdin:
    t = line.split()
    if not t:
        continue
    op = t[2] if len(t) > 2 and t[1] == "=" else t[0]
    if op == "OpFunction":
        cur, rets = t[0], 0
        nf += 1
    elif op in ("OpReturn", "OpReturnValue"):
        rets += 1
    elif op == "OpFunctionEnd":
        if rets != 1:
            bad.append("%s:%d" % (cur, rets))
print("functions=%d multi_return=%d%s" % (nf, len(bad), (" " + " ".join(bad[:5])) if bad else ""))
