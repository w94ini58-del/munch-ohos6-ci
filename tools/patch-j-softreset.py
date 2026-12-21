#!/usr/bin/env python3
"""J 组：让 dwc3 core 的 soft reset 超时不再致命。

背景：munch 上 mainline dwc3 跑到 `failed to initialize core`（v7 code=8 已确认
是 "failed to" 这一支），最可能在 `dwc3_core_soft_reset()`：
 - 它的轮询只有 retries=1000 × udelay(1) ≈ 1ms，对 sm8250 太短；
 - 而且 fastboot 刚用过 USB 控制器，core 不一定在干净状态。
做法：
 1) 轮询放宽到 udelay(50) × 1000 ≈ 50ms；
 2) dwc3_core_init() 里 soft reset 超时改成 warn + 继续（不再 goto err_exit_phy），
    让 probe 走到 gadget init —— 反正 C 线只要 ttyGS0。
只在原文精确匹配时改，幂等。
"""
import sys, pathlib

MARK = "munch-J"

OLD_LOOP = """\t\tif (DWC3_VER_IS_WITHIN(DWC31, 190A, ANY) || DWC3_IP_IS(DWC32))
\t\t\tmsleep(20);
\t\telse
\t\t\tudelay(1);
"""
NEW_LOOP = """\t\tif (DWC3_VER_IS_WITHIN(DWC31, 190A, ANY) || DWC3_IP_IS(DWC32))
\t\t\tmsleep(20);
\t\telse
\t\t\tudelay(50); /* munch-J: 1ms 太短，放宽到 ~50ms */
"""

OLD_INIT = """\tret = dwc3_core_soft_reset(dwc);
\tif (ret)
\t\tgoto err_exit_phy;
"""
NEW_INIT = """\tret = dwc3_core_soft_reset(dwc);
\tif (ret) /* munch-J: 超时不致命，继续走 gadget init */
\t\tdev_warn(dwc->dev, "munch-J: soft reset 超时(%d)，继续\\n", ret);
"""


def patch(path):
    p = pathlib.Path(path)
    if not p.exists():
        print(f"[j] 缺文件 {p}")
        return 2
    s = p.read_text(encoding="utf-8", errors="surrogateescape")
    if MARK in s:
        print(f"[j] 已打过 {p.name}")
        return 0
    n = 0
    if OLD_LOOP in s:
        s = s.replace(OLD_LOOP, NEW_LOOP, 1); n += 1
    if OLD_INIT in s:
        s = s.replace(OLD_INIT, NEW_INIT, 1); n += 1
    if n == 0:
        print(f"[j] 无匹配 {p}")
        return 1
    p.write_text(s, encoding="utf-8", errors="surrogateescape")
    print(f"[j] {p.name} 改动 {n} 处")
    return 0


if __name__ == "__main__":
    root = sys.argv[1] if len(sys.argv) > 1 else "."
    sys.exit(patch(pathlib.Path(root) / "drivers/usb/dwc3/core.c"))
