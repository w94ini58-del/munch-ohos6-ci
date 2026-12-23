#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""离线补抽 donor 缺口 SONAME（closure-scan 的未抽库）。

从 5 个 EROFS 镜像的 lib64 目录定位缺口库，按 nid --cat 抽出到 audit-vyg/extra-lib64/，
供 donor_closure_scan 逐层收敛。递归 BFS 覆盖 chipset-sdk / chipset-sdk-sp / platformsdk
等子目录；symlink 优先取同名 regular ELF 目标。

用法：
  python3 donor-extract-missing.py [missing.txt] [out_dir]

环境：LD_LIBRARY_PATH 需含 erofs-new/lib（setup-env.sh 已登记）。
"""
import re
import subprocess
import sys
from pathlib import Path

B = Path("/home/user/harmony-munch")
IMG = B / "donor-hmos/vyg/base-extract/images"
ER = B / "toolchain/erofs-new/usr/bin/dump.erofs"
AUDIT = B / "donor-hmos/audit-vyg"

# (镜像文件, 定位方式)；定位方式 (path=...) 或 (nid=...)
IMAGES = [
    ("system.img",   ("path", "/system/lib64")),
    ("vendor.img",   ("nid", "66")),
    ("chip_prod.img", ("nid", "128")),
    ("sys_prod.img", ("nid", "110")),
    ("anco_hmos.img", ("path", "/system/lib64")),
    ("anco_hmos.img", ("path", "/vendor/lib64")),
]

LS_RE = re.compile(r"^\s*(\d+)\s+([127])\s+(\S+)\s*$")


def ls_dir(img: Path, loc) -> dict:
    """返回 {filename: (nid, type)}（type 1=regular 7=symlink 2=dir）。"""
    args = [str(ER), "--ls"]
    if loc[0] == "path":
        args += ["--path=" + loc[1]]
    else:
        args += ["--nid=" + loc[1]]
    args += [str(img)]
    out = subprocess.run(args, capture_output=True, text=True).stdout
    idx = {}
    for ln in out.splitlines():
        m = LS_RE.match(ln)
        if not m:
            continue
        nid, typ, name = m.group(1), m.group(2), m.group(3)
        if name in (".", ".."):
            continue
        idx[name] = (nid, typ)
    return idx


def walk_index(img: Path, loc, index: dict, max_depth: int = 5):
    """BFS 遍历镜像目录树，文件名 -> [(img, nid, typ)]（递归覆盖子目录/apex）。"""
    queue = [(loc, 0)]
    visited = set()
    while queue:
        cur, lvl = queue.pop(0)
        if lvl > max_depth:
            continue
        try:
            children = ls_dir(img, cur)
        except Exception as e:
            print(f"[warn] ls 失败 {img.name} {cur}: {e}")
            continue
        for name, (nid, typ) in children.items():
            if typ == "2":  # 子目录
                if cur[0] == "path":
                    nxt = ("path", cur[1].rstrip("/") + "/" + name)
                else:
                    nxt = ("nid", nid)
                if nxt not in visited:
                    visited.add(nxt)
                    queue.append((nxt, lvl + 1))
            else:
                index.setdefault(name, []).append((img, nid, typ))


def cat_file(img: Path, nid: str, dst: Path):
    with open(dst, "wb") as f:
        subprocess.run([str(ER), "--cat", "--nid=" + nid, str(img)],
                       stdout=f, check=True)


def main():
    missing_file = Path(sys.argv[1]) if len(sys.argv) > 1 else \
        B / "donor-hmos/audit-vyg/missing.txt"
    out_dir = Path(sys.argv[2]) if len(sys.argv) > 2 else \
        AUDIT / "extra-lib64"
    out_dir.mkdir(parents=True, exist_ok=True)

    missing = [x.strip() for x in missing_file.read_text().splitlines()
               if x.strip()]
    print(f"[missing] {len(missing)} 个 SONAME")

    # 建全镜像递归索引：filename -> [(img, nid, typ)]（BFS 覆盖子目录/apex）
    index = {}
    for img_name, loc in IMAGES:
        img = IMG / img_name
        if not img.exists():
            print(f"[skip] 镜像缺失 {img_name}")
            continue
        walk_index(img, loc, index)

    hit, miss = [], []
    for soname in missing:
        if soname in index:
            # 优先选 regular 文件（type 1）；symlink（type 7）跟到目标 regular
            candidates = index[soname]
            regular = [c for c in candidates if c[2] == "1"]
            img, nid, _ = (regular[0] if regular else candidates[0])
            dst = out_dir / soname
            if not dst.exists():
                cat_file(img, nid, dst)
            hit.append(soname)
            print(f"[hit] {soname}  <- {img.name} nid {nid}")
        else:
            miss.append(soname)
            print(f"[miss] {soname}")

    print(f"\n[summary] hit={len(hit)} miss={len(miss)}")
    (out_dir / "EXTRACT-MISS.txt").write_text(
        "### 未在镜像 lib64 目录命中（可能在子目录/apex/未导出）\n" +
        "\n".join(miss) + "\n")
    print(f"[out] {out_dir}")


if __name__ == "__main__":
    main()
