#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""K 组：把 dwc3 core 的 extcon 取用失败彻底降级为“无 extcon”。

背景：J2 只饶过 -EPROBE_DEFER / -ENODEV / -ENOENT 三种 errno，其余 errno
（例如厂商 DT 里 extcon 句柄被 ABL 改坏后解析出的 -EINVAL / -EIO）仍会走
`dev_err_probe(..., "failed to get extcon")` 并 goto 掉整个 probe。

C 线是纯 peripheral（dr_mode 由 DT/role 补丁固定），extcon 只承担 OTG 角色
切换，缺了不影响 gadget；所以任何 errno 都应当忽略而不是让 probe 死。

用法：patch-k-extcon.py <kernel_src_dir>
"""
import os
import sys

MARK = "munch-K"

OLD = '''\t\t} else {\n\t\t\tret = dev_err_probe(dwc->dev, err, "failed to get extcon\\n");\n\t\t\tgoto err_free_event_buffers;\n\t\t}\n'''

NEW = '''\t\t} else {\n\t\t\t/* munch-K: extcon 只是 OTG 角色切换通道，C 线固定\n\t\t\t * peripheral；任何 errno 都不该让 dwc3 probe 死。 */\n\t\t\tdev_warn(dwc->dev, "munch-K: extcon 取失败(%ld)，忽略\\n", err);\n\t\t\tdwc->edev = NULL;\n\t\t}\n'''


def main():
    if len(sys.argv) != 2:
        print("usage: patch-k-extcon.py <kernel_src_dir>")
        return 64
    root = sys.argv[1]
    p = os.path.join(root, "drivers/usb/dwc3/core.c")
    if not os.path.exists(p):
        print("DIAG-FAIL: %s 不存在" % p)
        return 2
    s = open(p, encoding="utf-8", errors="surrogateescape").read()
    if MARK in s:
        print("[K] 已打过，跳过")
        return 0
    if OLD not in s:
        print("DIAG-FAIL: K 锚点未命中（extcon else 分支）")
        return 3
    s = s.replace(OLD, NEW, 1)
    open(p, "w", encoding="utf-8", errors="surrogateescape").write(s)
    print("[K] OK：extcon 任意 errno 均降级为无 extcon")
    return 0


if __name__ == "__main__":
    sys.exit(main())
