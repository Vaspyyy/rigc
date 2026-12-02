import re
import sys

dis = sys.stdin.read().splitlines()
names, dec, out, cur, k, caps = {}, set(), [], None, 0, []
for ln in dis:
    m = re.match(r'\s*OpEntryPoint GLCompute (%\w+) "(\w+)"', ln)
    if m: names[m.group(1)] = m.group(2)
    m = re.match(r'\s*OpDecorate (%\w+) NonUniform$', ln)
    if m: dec.add(m.group(1))
    m = re.match(r'\s*OpCapability (\w*NonUniform\w*)', ln)
    if m: caps.append(m.group(1))
for ln in dis:
    m = re.match(r'\s*(%\w+) = OpFunction ', ln)
    if m:
        if m.group(1) in names: cur = [names[m.group(1)], 0]
        else: cur = ["fn%d" % k, 0]; k += 1
        continue
    if re.match(r'\s*OpFunctionEnd', ln):
        out.append("%s:%d" % tuple(cur)); cur = None; continue
    m = re.match(r'\s*(%\w+) = Op(AccessChain|Load) ', ln)
    if m and cur is not None and m.group(1) in dec: cur[1] += 1
print(" ".join(out + ["caps=" + ",".join(caps)]))
