import re
import sys

dis = sys.stdin.read().splitlines()
names, dec, caps = {}, set(), []
for ln in dis:
    m = re.match(r'\s*OpEntryPoint GLCompute (%\w+) "(\w+)"', ln)
    if m: names[m.group(1)] = m.group(2)
    m = re.match(r'\s*OpDecorate (%\w+) NonUniform$', ln)
    if m: dec.add(m.group(1))
    m = re.match(r'\s*OpCapability (ShaderNonUniform|\w+ArrayNonUniformIndexing)$', ln)
    if m: caps.append(m.group(1))
out, cur, k, used, half = [], None, 0, set(), 0
loads, chains = {}, set()
for ln in dis:
    m = re.match(r'\s*(%\w+) = OpFunction ', ln)
    if m:
        if m.group(1) in names: cur = [names[m.group(1)], 0]
        else: cur = ["fn%d" % k, 0]; k += 1
        continue
    if re.match(r'\s*OpFunctionEnd', ln):
        out.append("%s:%d" % tuple(cur)); cur = None; continue
    m = re.match(r'\s*(%\w+) = OpLoad %\w+ (%\w+)', ln)
    if m: loads[m.group(1)] = m.group(2)
    m = re.match(r'\s*(%\w+) = OpAccessChain ', ln)
    if m: chains.add(m.group(1))
    m = re.match(r'\s*%\w+ = Op(?:ImageSampleExplicitLod|ImageRead) %\w+ (%\w+)', ln) or re.match(r'\s*OpImageWrite (%\w+)', ln)
    if m and cur is not None:
        im = m.group(1); pe = loads.get(im)
        if pe not in chains: print("bad: image operand %s not loaded from an access chain" % im); sys.exit(1)
        d = (im in dec) + (pe in dec)
        if d == 2: cur[1] += 1; used.update((im, pe))
        elif d == 1: half += 1
print(" ".join(out + ["caps=" + ",".join(caps)] + (["stray=%d" % len(dec - used)] if dec - used else []) + (["half=%d" % half] if half else [])))
