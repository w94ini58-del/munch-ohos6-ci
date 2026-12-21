#!/usr/bin/env python3
"""解析 Android boot image header v3，确认自制的 boot-munch.img 结构正确。

用法: parse-boot.py boot-munch.img
期望输出: magic=ANDROID! / header_version=3 / header_size=1580 / kernel 和 ramdisk 长度与文件匹配
"""
import struct
import sys


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    data = open(sys.argv[1], "rb").read()
    if len(data) < 4096:
        print(f"文件太小: {len(data)}")
        return 1
    magic = data[0:8]
    ksize, rsize, osver, hsize = struct.unpack("<4I", data[8:24])
    hv = struct.unpack("<I", data[40:44])[0]
    cmdline = data[44:44 + 1536].split(b"\x00")[0].decode("utf-8", "replace")
    expected = 4096 + ((ksize + 4095) // 4096) * 4096 + ((rsize + 4095) // 4096) * 4096
    print(f"magic            : {magic!r}")
    print(f"header_version   : {hv}")
    print(f"header_size      : {hsize} (期望 1580)")
    print(f"kernel_size      : {ksize}")
    print(f"ramdisk_size     : {rsize}")
    print(f"os_version       : 0x{osver:08x}")
    print(f"cmdline          : {cmdline}")
    print(f"实际文件大小     : {len(data)}")
    print(f"按头部推算应有   : {expected}")
    ok = magic == b"ANDROID!" and hv == 3 and hsize == 1580 and len(data) == expected and 0 < ksize < 64 << 20
    print("结论             :" + (" 结构 OK" if ok else " 结构异常"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
