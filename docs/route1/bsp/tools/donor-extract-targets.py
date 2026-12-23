#!/usr/bin/env python3
# extract-targets.py — 从华为 update.bin 按 manifest 表只抽目标 EROFS 分区镜像
import struct, os, sys, shutil

SRC = "update.bin"
OUT = "images"
TARGETS = {"system", "chip_prod", "sys_prod", "vendor", "anco_hmos"}
CHUNK = 4 * 1024 * 1024

os.makedirs(OUT, exist_ok=True)
f = open(SRC, "rb")
fsz = os.path.getsize(SRC)

f.seek(178); compinfo_all = struct.unpack("H", f.read(2))[0]
f.seek(178 + 2 + compinfo_all + 16); t2 = struct.unpack("H", f.read(2))[0]
if t2 == 0x08:
    hs = struct.unpack("I", f.read(4))[0]
    start = 178 + 2 + compinfo_all + 16 + 2 + 4 + hs
else:
    f.read(16); hs = struct.unpack("I", f.read(4))[0]
    start = 178 + 2 + compinfo_all + 16 + 18 + 4 + hs

off = 178 + 2; cnt = int(compinfo_all / 87); cur = start
for i in range(cnt):
    f.seek(off); info = f.read(87)
    name = info.split(b"\x00")[0].decode("utf-8", "replace").lstrip("/")
    f.seek(off + 47); size = struct.unpack("Q", f.read(8))[0]
    if name in TARGETS:
        dst = os.path.join(OUT, name + ".img")
        print(f"提取 {name}.img  off=0x{cur:x} size={size}", flush=True)
        f.seek(cur)
        with open(dst, "wb") as o:
            rem = size
            while rem > 0:
                n = min(rem, CHUNK)
                o.write(f.read(n))
                rem -= n
        print(f"  -> {dst} ({os.path.getsize(dst)} B)", flush=True)
    cur += size; off += 87
print("done")
