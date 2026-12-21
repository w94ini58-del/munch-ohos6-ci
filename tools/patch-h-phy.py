#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""munch C 线 H 组（C9 起）+ 顺手带 J2、K。

H：`dwc3_core_get_phy()` 里 usb2-phy / usb3-phy 的 generic phy 只放行 -ENOSYS/-ENODEV，
   拿到 -EPROBE_DEFER 就 return → core probe -517 → 永远 defer（C7 的 code=3 就是这个）。
   厂商 DT 指向 mainline qcom-snps-femto-v2-phy，那个 provider 自己起不来，
   所以 defer 永远等不到 -> 把 defer 也当成“没有 phy”（phy-core 对 NULL phy 全部先判空，安全）。

J2：本脚本最后会顺手调用同目录的 tools/patch-j-softreset.py（soft reset 100ms 预算 +
   超时不致命、extcon 可选）。C9 的 code=8 说明 core 绑上后自己报 "failed to"。

K：再调用同目录 tools/patch-k-extcon.py，把 extcon 取用失败的“其它 errno”也降级。

用法：python3 patch-h-phy.py <kernel_src_dir>
幂等：已含标记即跳过；锚点不匹配打 DIAG 退 2。
"""
import os
import subprocess
import sys

F = "drivers/usb/dwc3/core.c"
MARK = "munch-H"

OLD2 = """\t\tif (ret == -ENOSYS || ret == -ENODEV)
			dwc->usb2_generic_phy = NULL;
"""
NEW2 = """		/* munch-H: 厂商 DT 指向的 femto PHY provider 起不来，defer 永远等不到，
		 * 直接把 -EPROBE_DEFER 也当“没有 phy”（NULL phy 在 phy-core 里全部判空）。 */
		if (ret == -ENOSYS || ret == -ENODEV || ret == -EPROBE_DEFER)
			dwc->usb2_generic_phy = NULL;
"""

OLD3 = """\t\tif (ret == -ENOSYS || ret == -ENODEV)
			dwc->usb3_generic_phy = NULL;
"""
NEW3 = """		/* munch-H: 同上，usb3 也放行 defer。 */
		if (ret == -ENOSYS || ret == -ENODEV || ret == -EPROBE_DEFER)
			dwc->usb3_generic_phy = NULL;
"""


def apply_h(root):
    p = os.path.join(root, F)
    if not os.path.exists(p):
        print("DIAG-FAIL: %s 不存在" % F)
        return 2
    s = open(p, encoding="utf-8", errors="surrogateescape").read()
    if "munch-H: " in s and NEW2.strip() in s and NEW3.strip() in s:
        print("[H] 已打过，跳过")
        return 0
    n = 0
    if OLD2 in s:
        s = s.replace(OLD2, NEW2, 1)
        n += 1
    elif NEW2 in s:
        n += 1
    else:
        print("DIAG-FAIL: usb2 generic phy 锚点不匹配")
        return 2
    if OLD3 in s:
        s = s.replace(OLD3, NEW3, 1)
        n += 1
    elif NEW3 in s:
        n += 1
    else:
        print("DIAG-FAIL: usb3 generic phy 锚点不匹配")
        return 2
    open(p, "w", encoding="utf-8", errors="surrogateescape").write(s)
    print("[H] OK：usb2/usb3 generic phy 的 -EPROBE_DEFER 已按“无 phy”处理")
    return 0


def apply_j(root):
    here = os.path.dirname(os.path.abspath(__file__))
    j = os.path.join(here, "patch-j-softreset.py")
    if not os.path.exists(j):
        print("[J2] 未找到 patch-j-softreset.py，跳过")
        return 0
    r = subprocess.run([sys.executable, j, root], capture_output=True, text=True)
    out = (r.stdout or "").strip()
    if out:
        print(out)
    if r.returncode != 0:
        print("DIAG-FAIL: J2 失败 rc=%d %s" % (r.returncode, (r.stderr or "").strip()[:300]))
        return 2
    return 0


def apply_k(root):
    here = os.path.dirname(os.path.abspath(__file__))
    k = os.path.join(here, "patch-k-extcon.py")
    if not os.path.exists(k):
        print("[K] 未找到 patch-k-extcon.py，跳过")
        return 0
    r = subprocess.run([sys.executable, k, root], capture_output=True, text=True)
    out = (r.stdout or "").strip()
    if out:
        print(out)
    if r.returncode != 0:
        print("DIAG-FAIL: K 失败 rc=%d %s" % (r.returncode, (r.stderr or "").strip()[:300]))
        return 2
    return 0


def main():
    if len(sys.argv) != 2:
        print("usage: patch-h-phy.py <kernel_src_dir>")
        sys.exit(64)
    root = sys.argv[1]
    if apply_h(root) != 0:
        sys.exit(2)
    if apply_j(root) != 0:
        sys.exit(2)
    if apply_k(root) != 0:
        sys.exit(2)


if __name__ == "__main__":
    main()
