#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""遍历 donor EROFS 镜像，收集全部 .so/.z.so 文件名，与已抽闭包目录做差集。

离线工具链：dump.erofs 在持久卷 erofs-new；只读遍历，不解包整镜像。
TYPE: 1=regular, 2=dir, 7=symlink。
用法：
  python3 donor-image-diff.py
"""
import subprocess
import os
from pathlib import Path

B = Path("/home/user/harmony-munch")
IMGDIR = B / "donor-hmos/vyg/base-extract/images"
MERGED = B / "donor-hmos/audit-vyg/merged"
ER = str(B / "toolchain/erofs-new/usr/bin/dump.erofs")
LIB = str(B / "toolchain/erofs-new/lib")

IMAGES = ["system.img", "sys_prod.img", "chip_prod.img", "vendor.img", "anco_hmos.img"]

KEY_HINTS = ("surface", "napi", "render", "graphics", "graphic", "fence", "sync",
             "ark", "native_window", "native_buffer", "drawing", "vsync", "drm",
             "egl", "gles", "vulkan", "input", "touch", "xcomponent", "ace",
             "buffer", "dmabuf", "ion", "gralloc", "hwcomposer", "rs_base",
             "rs_client", "2d_graphics", "skia", "image_native")


def make_env():
    env = os.environ.copy()
    env["LD_LIBRARY_PATH"] = f"{LIB}:{env.get('LD_LIBRARY_PATH', '')}"
    return env


def list_dir(img: str, path: str, env: dict):
    out = subprocess.run([ER, "--path", path, "--ls", img],
                         capture_output=True, text=True, env=env)
    dirs, files = [], []
    for line in out.stdout.splitlines():
        t = line.split(maxsplit=2)
        if len(t) != 3:
            continue
        _nid, typ, name = t[0], t[1], t[2]
        if name in (".", ".."):
            continue
        if typ == "2":
            dirs.append(name)
        elif typ in ("1", "7"):
            files.append(name)
    return dirs, files


def collect(img: str, env: dict):
    found = {}
    seen = set()
    queue = ["/"]
    while queue:
        d = queue.pop(0)
        if d in seen:
            continue
        seen.add(d)
        dirs, files = list_dir(img, d, env)
        for f in files:
            if f.endswith(".so"):
                found.setdefault(f, d)
        for dn in dirs:
            nd = "/" + dn if d == "/" else d.rstrip("/") + "/" + dn
            if nd not in seen:
                queue.append(nd)
    return found


def main():
    env = make_env()
    merged_names = {p.name for p in MERGED.glob("*.so")}
    print(f"# merged 已抽库: {len(merged_names)}")

    union = {}
    for img in IMAGES:
        ip = IMGDIR / img
        if not ip.exists():
            print(f"# 跳过缺失镜像: {img}")
            continue
        found = collect(str(ip), env)
        print(f"# {img}: {len(found)} 个 .so")
        for name, d in found.items():
            union.setdefault(name, d)

    print(f"# 镜像并集 .so: {len(union)}")
    missing = sorted(n for n in union if n not in merged_names)
    print(f"# 差集（镜像有、merged 未抽）: {len(missing)}")

    key, other = [], []
    for n in missing:
        (key if any(h in n.lower() for h in KEY_HINTS) else other).append(n)

    print("\n=== 重点相关（视口/图形/napi/渲染/窗口/输入） ===")
    for n in key:
        print(f"  {n}   [{union[n]}]")
    print(f"\n=== 其他未抽 {len(other)} 个（前 60） ===")
    for n in other[:60]:
        print(f"  {n}")
    if len(other) > 60:
        print(f"  ... 余 {len(other) - 60} 个略")


if __name__ == "__main__":
    main()
