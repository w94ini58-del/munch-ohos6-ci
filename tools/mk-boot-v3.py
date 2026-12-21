#!/usr/bin/env python3
"""打 Android boot image header v3（无 AVB）——供 fastboot boot 使用。

用法: mk-boot-v3.py --kernel Image --ramdisk rd.cpio.gz --cmdline "..." -o boot.img

依据 docs/ROUTE-B-PLAN.md 的铁律：只用 fastboot boot，所以不做 AVB 结尾；
bootloader 已解锁（verifiedbootstate=orange），裸 boot.img 可直接被 fastboot boot 接受。
"""
import argparse
import struct
import sys

HEADER_SIZE = 1580
PAGE = 4096


def pad(data: bytes, page: int = PAGE) -> bytes:
    r = len(data) % page
    return data if r == 0 else data + b"\x00" * (page - r)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--kernel", required=True)
    ap.add_argument("--ramdisk", required=True)
    ap.add_argument("--cmdline", default="")
    ap.add_argument("--os-version", type=lambda s: int(s, 0), default=0x1E000000)
    ap.add_argument("-o", "--output", required=True)
    a = ap.parse_args()

    kernel = open(a.kernel, "rb").read()
    ramdisk = open(a.ramdisk, "rb").read()
    if len(kernel) < 1024:
        print(f"kernel 太小: {len(kernel)}", file=sys.stderr)
        return 1
    cmdline = a.cmdline.encode()
    if len(cmdline) > 1536:
        print("cmdline 超过 1536 字节", file=sys.stderr)
        return 1

    hdr = b"ANDROID!"
    hdr += struct.pack("<I", len(kernel))
    hdr += struct.pack("<I", len(ramdisk))
    hdr += struct.pack("<I", a.os_version)
    hdr += struct.pack("<I", HEADER_SIZE)
    hdr += b"\x00" * 16              # reserved[4]
    hdr += struct.pack("<I", 3)      # header_version = 3
    hdr += cmdline.ljust(1536, b"\x00")
    assert len(hdr) == HEADER_SIZE, len(hdr)

    out = pad(hdr) + pad(kernel) + pad(ramdisk)
    with open(a.output, "wb") as f:
        f.write(out)
    print(f"boot.img = {len(out)} 字节  kernel={len(kernel)}  ramdisk={len(ramdisk)}  hdr=1580/v3")
    return 0


if __name__ == "__main__":
    sys.exit(main())
