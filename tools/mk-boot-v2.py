#!/usr/bin/env python3
"""打 Android boot image header v2（含 dtb 段，无 AVB）——C13 Plan D 用。

背景：C1–C12 全部沿用厂商 DT（ABL 提供的 munch device tree），mainline 的
dwc3-qcom / rpmh-regulator / femto phy 对它的假设完全不同，修一条露一条。
Plan D 改成：内核照旧 6.6.166，但 DT 换成主线自带的 sm8250-mtp 派生物
（rpmh-regulator 每 PMIC 一节点、usb_1 是 qcom,sm8250-dwc3、dr_mode=peripheral）。
主线 DT 只能通过 boot.img 的 dtb 段传给内核，所以这里打 header v2。

用法:
  mk-boot-v2.py --kernel Image --ramdisk rd.cpio.gz --dtb x.dtb --cmdline "..." -o boot.img
"""
import argparse
import struct
import sys

PAGE = 4096
# qcom mkbootimg 约定地址（base=0）
KERNEL_ADDR = 0x00008000
RAMDISK_ADDR = 0x01000000
SECOND_ADDR = 0x00F00000
TAGS_ADDR = 0x00000100
DTB_ADDR = 0x01F00000


def pad(data: bytes, page: int = PAGE) -> bytes:
    r = len(data) % page
    return data if r == 0 else data + b"\x00" * (page - r)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--kernel", required=True)
    ap.add_argument("--ramdisk", required=True)
    ap.add_argument("--dtb", required=True)
    ap.add_argument("--cmdline", default="")
    ap.add_argument("--name", default="munch-c13")
    ap.add_argument("--os-version", type=lambda s: int(s, 0), default=0x1E000000)
    ap.add_argument("-o", "--output", required=True)
    a = ap.parse_args()

    kernel = open(a.kernel, "rb").read()
    ramdisk = open(a.ramdisk, "rb").read()
    dtb = open(a.dtb, "rb").read()
    if len(kernel) < 1024:
        print(f"kernel 太小: {len(kernel)}", file=sys.stderr)
        return 1
    if dtb[:4] != b"\xd0\x0d\xfe\xed":
        print("dtb 魔数不对（应为 d00dfeed）", file=sys.stderr)
        return 1
    cmdline = a.cmdline.encode()

    hdr = b"ANDROID!"                                   # magic[8]
    hdr += struct.pack("<I", len(kernel))               # kernel_size
    hdr += struct.pack("<I", KERNEL_ADDR)               # kernel_addr
    hdr += struct.pack("<I", len(ramdisk))              # ramdisk_size
    hdr += struct.pack("<I", RAMDISK_ADDR)              # ramdisk_addr
    hdr += struct.pack("<I", 0)                         # second_size
    hdr += struct.pack("<I", SECOND_ADDR)               # second_addr
    hdr += struct.pack("<I", TAGS_ADDR)                 # tags_addr
    hdr += struct.pack("<I", PAGE)                      # page_size
    hdr += struct.pack("<I", 2)                         # header_version = 2
    hdr += struct.pack("<I", a.os_version)              # os_version
    hdr += a.name.encode()[:15].ljust(16, b"\x00")      # name[16]
    hdr += cmdline[:511].ljust(512, b"\x00")            # cmdline[512]
    hdr += b"\x00" * 32                                 # id[8]
    hdr += b"\x00" * 1024                               # extra_cmdline[1024]
    hdr += struct.pack("<I", 0)                         # recovery_dtbo_size
    hdr += struct.pack("<Q", 0)                         # recovery_dtbo_offset
    hdr += struct.pack("<I", 1660)                      # header_size
    hdr += struct.pack("<I", len(dtb))                  # dtb_size
    hdr += struct.pack("<Q", DTB_ADDR)                  # dtb_addr
    assert len(hdr) == 1660, len(hdr)

    out = pad(hdr) + pad(kernel) + pad(ramdisk) + pad(dtb)
    with open(a.output, "wb") as f:
        f.write(out)
    print(f"boot.img(v2+dtb) = {len(out)} 字节  kernel={len(kernel)}  "
          f"ramdisk={len(ramdisk)}  dtb={len(dtb)}  hdr=1660/v2")
    return 0


if __name__ == "__main__":
    sys.exit(main())
