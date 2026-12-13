import sys
rets, calls, di, order = {}, {}, set(), []
cur = None
for line in sys.stdin:
    t = line.split()
    if not t:
        continue
    op = t[2] if len(t) > 2 and t[1] == "=" else t[0]
    if op == "OpFunction":
        cur = t[0]
        rets[cur], calls[cur] = 0, set()
        order.append(cur)
        if "DontInline" in t[4].split("|"):
            di.add(cur)
    elif op in ("OpReturn", "OpReturnValue"):
        rets[cur] += 1
    elif op == "OpFunctionCall":
        calls[cur].add(t[4])
tree, todo = set(), list(di)
while todo:
    f = todo.pop()
    if f in tree:
        continue
    tree.add(f)
    todo.extend(calls.get(f, ()))
bad = ["%s:%d" % (f, rets[f]) for f in order if f in tree and rets[f] > 1]
print("functions=%d multi_return=%d dontinline=%d tree=%d tree_multi_return=%d%s" % (len(order), sum(rets[f] > 1 for f in order), len(di), len(tree), len(bad), (" " + " ".join(bad[:5])) if bad else ""))
