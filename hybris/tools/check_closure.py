#!/usr/bin/env python3
"""校验 libdijun_hybris.so 的未定义符号与厂商图形栈的依赖闭包。"""
import subprocess, sys
from pathlib import Path

D = Path("/home/user/harmony-munch/build/hybris/devlibs")
SO = Path("/home/user/harmony-munch/build/hybris/libdijun_hybris.so")

def dynsyms(p):
    out = subprocess.run(["readelf","-Ws",str(p)],capture_output=True,text=True).stdout
    defs, und = set(), set()
    for ln in out.splitlines():
        f = ln.split()
        if len(f) < 8 or not f[0].endswith(":"): continue
        name = f[7].split("@")[0]
        ndx = f[6]
        if name in ("","Name"): continue
        if ndx == "UND": und.add(name)
        else: defs.add(name)
    return defs, und

def needed(p):
    out = subprocess.run(["readelf","-d",str(p)],capture_output=True,text=True).stdout
    r=[]
    for ln in out.splitlines():
        if "(NEEDED)" in ln:
            r.append(ln.split("[")[1].rstrip("]"))
    return r

byname={p.name:p for p in D.glob("*.so")}
d,u = dynsyms(SO)
pool=set()
for p in D.glob("*.so"):
    pool |= dynsyms(p)[0]
missing = sorted(u - pool)
print(f"[1] libdijun_hybris.so: 定义 {len(d)}  未定义 {len(u)}  设备库可满足 {len(u)-len(missing)}  缺失 {len(missing)}")
for m in missing[:15]: print("    缺:", m)

print("\n[2] 依赖闭包（自 libEGL_adreno / libGLESv2_adreno / libgsl 出发）")
seen=set(); queue=["libEGL_adreno.so","libGLESv2_adreno.so","libgsl.so"]
missing_needed=set()
while queue:
    n=queue.pop(0)
    if n in seen: continue
    seen.add(n)
    p=byname.get(n)
    if not p:
        missing_needed.add(n); continue
    for dep in needed(p):
        if dep not in seen: queue.append(dep)
print("   闭包成员:", len(seen))
print("   未随包:", sorted(missing_needed) or "无")
print("   成员:", ", ".join(sorted(seen)))
