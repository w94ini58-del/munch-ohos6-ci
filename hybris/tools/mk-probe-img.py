#!/usr/bin/env python3
"""把 probe-init 打进 munch boot.img —— 云主机没有 cpio，所以 newc 归档手写。

用法：
    python3 mk-probe-img.py <输出 boot.img> [--kernel /tmp/v12kernel] [--src .../boot-v56.img]
                            [--init ./probe-init] [--rd ./rd-probe] [--cmdline "..."]

要点（踩过的坑）：
  - 内核必须用 boot-v56 里那颗原尺寸内核，否则 pack-boot.py 的 AVB 页脚断言会炸
  - ramdisk 里 /init 必须是 0755
  - newc 头 110 字节，字段全 8 位十六进制字符串
"""
import argparse
import gzip
import os
import struct
import subprocess
import sys

PACK = "/home/user/harmony-munch-stage1/src/tools/pack-boot.py"


def newc_entry(name, data, mode, ino, is_dir=False):
    namez = name.encode() + b"\0"
    # newc 头顺序（Linux init/initramfs.c 认这个，ino 在 mode 之前！）：
    #   magic '070701' | ino | mode uid gid nlink mtime filesize
    #   devmajor devminor rdevmajor rdevminor namesize check
    if is_dir:
        vals = [mode, 0, 0, 2, 0, 0, 0, 0, 0, 0, len(namez), 0]
    else:
        vals = [mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(namez), 0]
    hdr = b"070701" + b"%08X" % ino + b"".join(b"%08X" % v for v in vals)
    out = hdr + namez
    out += b"\0" * ((4 - (len(out) % 4)) % 4)
    if not is_dir:
        out += data
        out += b"\0" * ((4 - (len(data) % 4)) % 4)
    return out


def build_ramdisk(rd_dir, init_src, out_gz):
    entries = []
    ino = 1
    entries.append(newc_entry(".", b"", 0o40755, ino, True)); ino += 1
    for root, dirs, files in os.walk(rd_dir):
        dirs.sort(); files.sort()
        rel_root = os.path.relpath(root, rd_dir)
        for d in dirs:
            p = os.path.join(root, d)
            rel = os.path.normpath(os.path.join(rel_root, d)) if rel_root != "." else d
            entries.append(newc_entry(rel, b"", 0o40755, ino, True)); ino += 1
        for f in files:
            rel = os.path.normpath(os.path.join(rel_root, f)) if rel_root != "." else f
            full = os.path.join(root, f)
            if rel == "init" and init_src:
                full = init_src
            data = open(full, "rb").read()
            mode = 0o100755 if (os.access(full, os.X_OK) or rel == "init") else 0o100644
            entries.append(newc_entry(rel, data, mode, ino)); ino += 1
    # 结束项
    entries.append(newc_entry("TRAILER!!!", b"", 0, 0))
    cpio = b"".join(entries)
    with open(out_gz, "wb") as fh:
        with gzip.GzipFile(fileobj=fh, mode="wb", compresslevel=6, mtime=0) as g:
            g.write(cpio)
    return len(cpio), os.path.getsize(out_gz)


def extract_kernel(src, out):
    d = open(src, "rb").read()
    assert d[:8] == b"ANDROID!", "不是 boot.img"
    ks = struct.unpack_from("<I", d, 8)[0]
    open(out, "wb").write(d[4096:4096 + ks])
    return ks


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--kernel", default="/tmp/v12kernel")
    ap.add_argument("--src", default="/home/user/harmony-munch/build/dl/boot-v56.img")
    ap.add_argument("--init", default="./probe-init")
    ap.add_argument("--rd", default="./rd-probe")
    ap.add_argument("--cmdline", default=None)
    a = ap.parse_args()

    if not os.path.exists(a.kernel) or os.path.getsize(a.kernel) != 51433480:
        n = extract_kernel(a.src, a.kernel)
        print("从 %s 抽内核 %d 字节" % (a.src, n))

    raw, gz = build_ramdisk(a.rd, a.init, "rd-probe.cpio.gz")
    print("ramdisk: cpio %d 字节 -> gz %d 字节" % (raw, gz))

    cmd = [sys.executable, PACK, a.src, a.kernel, a.out,
           "--ramdisk", "rd-probe.cpio.gz"]
    if a.cmdline:
        cmd += ["--cmdline", a.cmdline]
    r = subprocess.run(cmd)
    if r.returncode != 0:
        sys.exit(r.returncode)
    print("成品 %s %.1f MB" % (a.out, os.path.getsize(a.out) / 1048576.0))


if __name__ == "__main__":
    main()
