#!/usr/bin/env python3
# scan-app-magic.py — 流式扫华为 update.bin，定位标准 APP 子块魔数与 EROFS superblock
import sys, struct, os

PATH = sys.argv[1] if len(sys.argv) > 1 else "update.bin"
SIZE = os.path.getsize(PATH)
MAG_APP = b"\x55\xAA\x5A\xA5"   # McSpoon UPDATE.APP 子块头
MAG_EROFS = b"\xe2\xe1\xf5\xe0" # EROFS superblock magic (LE)

CHUNK = 16 * 1024 * 1024
overlap = 8
app_hits = []
erofs_hits = []
off = 0
prev = b""
with open(PATH, "rb") as f:
    while True:
        buf = f.read(CHUNK)
        if not buf:
            break
        data = prev + buf
        base = off - len(prev)
        # 扫 APP 魔数（不要求对齐，先全量定位）
        i = 0
        while True:
            i = data.find(MAG_APP, i)
            if i < 0: break
            app_hits.append(base + i)
            i += 1
        # 扫 EROFS 魔数（1024 对齐才记录，避免哈希误命中）
        i = 0
        while True:
            i = data.find(MAG_EROFS, i)
            if i < 0: break
            if (base + i) % 1024 == 0:
                erofs_hits.append(base + i)
            i += 1
        prev = buf[-overlap:] if len(buf) >= overlap else buf
        off += len(buf)
        if off % (512 * 1024 * 1024) == 0:
            print(f"  scanned {off/1e9:.2f}G / {SIZE/1e9:.2f}G", flush=True)

print(f"\n=== APP magic 0x55AA5AA5: {len(app_hits)} 处 ===")
for h in app_hits[:40]:
    print(f"  0x{h:016x} ({h})")
print(f"\n=== EROFS superblock (1024 对齐): {len(erofs_hits)} 处 ===")
for h in erofs_hits[:40]:
    print(f"  0x{h:016x} ({h})")
