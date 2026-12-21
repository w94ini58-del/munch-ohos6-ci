#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""H 组补丁：让 dwc3 core 容忍 generic PHY 的 -EPROBE_DEFER

症状（C7 实机，时间编码 code=3，ADB 回位 delta=335s）：wrapper a600000.ssusb 已绑定
（G 组生效），但子设备 a600000.dwc3 始终没 driver —— core probe 没成功。

根因：drivers/usb/dwc3/core.c  dwc3_core_get_phy()
  dwc->usb2_generic_phy = devm_phy_get(dev, "usb2-phy");
  if (IS_ERR(...)) { if (ret == -ENOSYS || ret == -ENODEV) -> NULL; else return ret; }
厂商 DT 的 usb2-phy/usb3-phy 指向 mainline qcom-snps-femto-v2-phy，该 provider 因时钟/供电
来源对不上而 probe 不成功 → devm_phy_get 返回 -EPROBE_DEFER → core probe 直接 -517 退出，
循环 defer。（老的 usb_phy 通道之前已放行 defer，唯独 generic phy 漏了。）

安全性：phy_init/phy_exit/phy_set_mode 在 phy-core 里均先判空，NULL PHY 走无 PHY 路径不会崩；
fastboot 已把 USB2 PHY 按 HS 配好，gadget 有机会直接枚举。

跑法：python3 patch-h-phy.py <内核树根>   幂等：已打过则跳过。
"""
import os
import sys

MARK = "munch-H: 容忍 generic phy defer"

OLD = """	if (IS_ERR(dwc->usb2_generic_phy)) {
		ret = PTR_ERR(dwc->usb2_generic_phy);
		if (ret == -ENOSYS || ret == -ENODEV)
			dwc->usb2_generic_phy = NULL;
		else
			return dev_err_probe(dev, ret, "no usb2 phy configured\\n");
	}"""

NEW = """	if (IS_ERR(dwc->usb2_generic_phy)) {
		ret = PTR_ERR(dwc->usb2_generic_phy);
		/* %s */
		if (ret == -ENOSYS || ret == -ENODEV || ret == -EPROBE_DEFER)
			dwc->usb2_generic_phy = NULL;
		else
			return dev_err_probe(dev, ret, "no usb2 phy configured\\n");
	}""" % MARK

OLD3 = """	if (IS_ERR(dwc->usb3_generic_phy)) {
		ret = PTR_ERR(dwc->usb3_generic_phy);
		if (ret == -ENOSYS || ret == -ENODEV)
			dwc->usb3_generic_phy = NULL;
		else
			return dev_err_probe(dev, ret, "no usb3 phy configured\\n");
	}"""

NEW3 = """	if (IS_ERR(dwc->usb3_generic_phy)) {
		ret = PTR_ERR(dwc->usb3_generic_phy);
		/* %s */
		if (ret == -ENOSYS || ret == -ENODEV || ret == -EPROBE_DEFER)
			dwc->usb3_generic_phy = NULL;
		else
			return dev_err_probe(dev, ret, "no usb3 phy configured\\n");
	}""" % MARK


def main():
    if len(sys.argv) < 2:
        print("usage: patch-h-phy.py <kernel root>")
        return 2
    root = sys.argv[1]
    path = os.path.join(root, "drivers/usb/dwc3/core.c")
    src = open(path, encoding="utf-8").read()

    if MARK in src:
        print("[H] 已打过，跳过")
        return 0

    for old, new, tag in ((OLD, NEW, "usb2"), (OLD3, NEW3, "usb3")):
        n = src.count(old)
        if n != 1:
            print("[H] FAIL 锚点 %s 命中 %d 次（应为 1）" % (tag, n))
            return 1
        src = src.replace(old, new, 1)

    open(path, "w", encoding="utf-8").write(src)
    print("[H] OK：usb2/usb3 generic phy 的 -EPROBE_DEFER 已按“无 phy”处理")
    return 0


if __name__ == "__main__":
    sys.exit(main())
