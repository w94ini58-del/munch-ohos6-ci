#!/usr/bin/env python3
"""路线3 boot.img 打包器：把内嵌 OH erofs 的 gzip initramfs 打进 192MiB boot 镜像。

与 mk-probe-img.py 的区别：
  - ramdisk 目录可指定（含 200MB ohos.erofs，gzip 后约 145MB）
  - 输出镜像允许扩到 munch 实际 boot 分区大小 192MiB（0xC000000），
    fastboot getvar max-download-size 已确认 768MiB。
  - 不保留旧 128MiB 的尾部 AVB 零填充块（新 ramdisk 已超过旧 vbmeta 偏移）；
    unlocked + fastboot boot 不校验 AVB。可选 --footer 把原 AVBf 64B 放末尾试兼容。
"""
import argparse, bz2, gzip, os, struct, sys

PAGE = 4096

# 可移植路径解析：优先环境变量，否则相对本脚本所在目录；
# 内核/原厂 boot 基线/footer 属机型相关输入，仓库不内置，用环境变量或命令行指定。
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.environ.get("ROUTE3_ROOT", HERE)


def _env(env, rel):
    v = os.environ.get(env)
    return v if v else os.path.join(ROOT, rel)


def newc_entry(name, data, mode, ino, is_dir=False):
    namez = name.encode() + b"\0"
    if is_dir:
        vals = [mode, 0, 0, 2, 0, 0, 0, 0, 0, 0, len(namez), 0]
    else:
        vals = [mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(namez), 0]
    hdr = b"070701" + b"%08X" % ino + b"".join(b"%08X" % v for v in vals)
    out = hdr + namez
    out += b"\0" * ((4 - len(out) % 4) % 4)
    if not is_dir:
        out += data
        out += b"\0" * ((4 - (len(data) % 4)) % 4)
    return out


def build_ramdisk(rd_dir, init_src, out_gz, level=9):
    entries = []
    ino = 1
    entries.append(newc_entry(".", b"", 0o40755, ino, True)); ino += 1
    for root, dirs, files in os.walk(rd_dir):
        dirs.sort(); files.sort()
        rel_root = os.path.relpath(root, rd_dir)
        for d in dirs:
            rel = os.path.normpath(os.path.join(rel_root, d)) if rel_root != "." else d
            entries.append(newc_entry(rel, b"", 0o40755, ino, True)); ino += 1
        for f in files:
            rel = os.path.normpath(os.path.join(rel_root, f)) if rel_root != "." else f
            full = os.path.join(root, f)
            if rel == "init" and init_src:
                full = init_src
            if os.path.islink(full) and rel != "init":
                entries.append(newc_entry(rel, os.readlink(full).encode(), 0o120777, ino)); ino += 1
                continue
            data = open(full, "rb").read()
            mode = 0o100755 if (os.access(full, os.X_OK) or rel == "init") else 0o100644
            entries.append(newc_entry(rel, data, mode, ino)); ino += 1
    entries.append(newc_entry("TRAILER!!!", b"", 0, 0))
    cpio = b"".join(entries)
    # r136: 实测 kernel.bin 只开了 GZIP/BZIP2/LZMA/LZ4；xz 会让 initramfs 解包失败回 Android
    # bzip2 -9 比 gzip -9 小约 1.9MB，足以容纳 Turnip/libdrm/expat/zlib/vktest（内核 CONFIG_RD_BZIP2=y）
    # r216: 内核 CONFIG_RD_LZMA=y / CONFIG_RD_XZ=n → 用 LZMA-alone(FORMAT_ALONE, LZMA1 preset6 dict16M)
    # 实测 ohos.erofs: bz2 139.4MB → lzma-alone 113.6MB，腾出 ~26MB 给 qca6390 固件
    import lzma
    c = lzma.compress(cpio, format=lzma.FORMAT_ALONE, filters=[{"id": lzma.FILTER_LZMA1, "preset": 6, "dict_size": 1 << 24}])
    open(out_gz, "wb").write(c)
    return len(cpio), os.path.getsize(out_gz)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--kernel", default=_env("ROUTE3_KERNEL", "../hybris/kernel.bin"),
                    help="移植内核 kernel.bin（env ROUTE3_KERNEL）")
    ap.add_argument("--src", default=_env("ROUTE3_BOOT_SRC", "../dl/boot-v56.img"),
                    help="原厂 boot 基线镜像（env ROUTE3_BOOT_SRC）")
    ap.add_argument("--init", default=_env("ROUTE3_INIT", "route3-init"),
                    help="编译好的 PID1 init 二进制（env ROUTE3_INIT）")
    ap.add_argument("--rd", default=_env("ROUTE3_RD", "rd"),
                    help="OH 根盘 ramdisk 目录（env ROUTE3_RD）")
    ap.add_argument("--total", type=int, default=201326592)
    ap.add_argument("--cmdline", default=None)
    ap.add_argument("--footer", action="store_true")
    ap.add_argument("--footer-src", default=_env("ROUTE3_FOOTER", "../dl/boot-probe-drm8.img"),
                    help="footer 探针镜像（env ROUTE3_FOOTER）")
    ap.add_argument("--gz", default=_env("ROUTE3_GZ", "rd-route3.cpio.gz"))
    a = ap.parse_args()

    ks = open(a.kernel, "rb").read()
    if "--reuse-gz" in sys.argv and os.path.exists(a.gz) and os.path.getsize(a.gz) > 100000000:
        gz = os.path.getsize(a.gz); print("复用已有 gz %d" % gz)
    else:
        raw, gz = build_ramdisk(a.rd, a.init, a.gz)
        print("ramdisk: cpio %d -> gz %d" % (raw, gz))
    ramdisk = open(a.gz, "rb").read()
    total = a.total
    hdr = bytearray(open(a.src, "rb").read(4096))
    assert bytes(hdr[:8]) == b"ANDROID!"
    struct.pack_into("<I", hdr, 8, len(ks))
    struct.pack_into("<I", hdr, 12, len(ramdisk))
    if a.cmdline is not None:
        rawc = a.cmdline.encode()
        assert len(rawc) < 1536
        hdr[44:44 + 1536] = rawc + b"\0" * (1536 - len(rawc))
    koff = PAGE
    roff = koff + (len(ks) + PAGE - 1) // PAGE * PAGE
    end = roff + len(ramdisk)
    reserve = 64 if a.footer else 0
    print("kernel=%d ramdisk=%d roff=0x%x end=%d total=%d spare=%d" % (len(ks), len(ramdisk), roff, end, total, total - end - reserve))
    if end + reserve > total:
        sys.exit("超出 192MiB 分区")
    out = bytearray(total)
    out[:PAGE] = bytes(hdr)
    out[koff:koff + len(ks)] = ks
    out[roff:roff + len(ramdisk)] = ramdisk
    if a.footer:
        foot = open(a.footer_src, "rb").read()[-64:]
        assert foot[:4] == b"AVBf"
        out[total - 64:total] = foot
    open(a.out, "wb").write(out)
    import hashlib
    print("输出 %s %.1f MiB sha256=%s" % (a.out, len(out) / 1048576.0, hashlib.sha256(out).hexdigest()[:32]))


if __name__ == "__main__":
    main()