#!/usr/bin/env python3
"""munch C 线 F 组补丁（C4）：把 dwc3 强制拉到 peripheral + 关掉 suspend-phy。

三个实测结论驱动：
 1) usb_dr_modes[] 里只有 host/peripheral/otg 三个字符串，厂商 DT 用的 dr_mode="drd"
    在 mainline 6.6 里匹配失败 → USB_DR_MODE_UNKNOWN → dwc3 自己置成 USB_DR_MODE_OTG。
 2) dwc3_get_dr_mode() 的 default（硬件 DRD）分支里，只要编了 CONFIG_USB_DWC3_HOST 就把
    mode 判成 HOST。我们开了 USB_DWC3_DUAL_ROLE（HOST+GADGET 都开），于是 dr_mode 被无声
    改成 HOST → dwc3_gadget_init 不执行 → 没有 UDC → 没有 ttyGS0 → 无串口。
    修法：dr_mode==OTG(即 drd) 且 DT 没有 extcon / usb-role-switch 时直接判 peripheral；
         并在 default 分支尊重显式 peripheral。
 3) 厂商 DT 没有写任何 snps quirk，U2 suspend-phy 在没有正确 PHY 供电时会把这路 USB 弄死。
    修法：本内核只服务 munch，直接置位 dis_u2_susphy / dis_u3_susphy / usb2_lpm_disable。

用法：python3 patch-f-role.py <kernel_src_dir>
幂等：含标记即 already 退 0；锚点不匹配打 DIAG 退 2。
"""
import os
import sys

F = "drivers/usb/dwc3/core.c"
MARK = "munch-c-line-role"


def main():
    if len(sys.argv) != 2:
        print("usage: patch-f-role.py <kernel_src_dir>")
        sys.exit(64)
    p = os.path.join(sys.argv[1], F)
    if not os.path.exists(p):
        print("DIAG-FAIL: %s 不存在" % F)
        sys.exit(2)
    s = open(p, encoding="utf-8").read()
    if MARK in s:
        print("already: %s 已含 %s" % (F, MARK))
        return

    done = []

    old = ("\tmode = dwc->dr_mode;\n"
           "\thw_mode = DWC3_GHWPARAMS0_MODE(dwc->hwparams.hwparams0);\n")
    new = ("\tmode = dwc->dr_mode;\n"
           "\t/* " + MARK + ": 厂商 DT dr_mode=drd 且没有 extcon/usb-role-switch，\n"
           "\t * 此时 DUAL_ROLE 会把角色判成 HOST（见下方 default 分支），gadget 不初始化\n"
           "\t * → 没有 UDC → 没有 ttyGS0。这里直接按 peripheral 处理。\n"
           "\t * 注意：6.6 的 usb_dr_modes[] 没有 \"drd\"，它已被归一成 USB_DR_MODE_OTG。 */\n"
           "\tif (mode == USB_DR_MODE_OTG && !dwc->edev &&\n"
           "\t    (!IS_ENABLED(CONFIG_USB_ROLE_SWITCH) ||\n"
           "\t     !device_property_read_bool(dwc->dev, \"usb-role-switch\"))) {\n"
           "\t\tdev_info(dev, \"munch: otg/drd 无 role-switch，强制 peripheral\\n\");\n"
           "\t\tdwc->dr_mode = mode = USB_DR_MODE_PERIPHERAL;\n"
           "\t}\n"
           "\thw_mode = DWC3_GHWPARAMS0_MODE(dwc->hwparams.hwparams0);\n")
    if old not in s:
        print("DIAG-FAIL: dr_mode 锚点不匹配")
        sys.exit(2)
    s = s.replace(old, new, 1)
    done.append("otg/drd->peripheral")

    old = ("\tdefault:\n"
           "\t\tif (IS_ENABLED(CONFIG_USB_DWC3_HOST))\n"
           "\t\t\tmode = USB_DR_MODE_HOST;\n"
           "\t\telse if (IS_ENABLED(CONFIG_USB_DWC3_GADGET))\n"
           "\t\t\tmode = USB_DR_MODE_PERIPHERAL;\n")
    new = ("\tdefault:\n"
           "\t\t/* " + MARK + ": 显式 peripheral 优先于 DUAL_ROLE 的 HOST 默认 */\n"
           "\t\tif (dwc->dr_mode == USB_DR_MODE_PERIPHERAL)\n"
           "\t\t\tmode = USB_DR_MODE_PERIPHERAL;\n"
           "\t\telse if (IS_ENABLED(CONFIG_USB_DWC3_HOST))\n"
           "\t\t\tmode = USB_DR_MODE_HOST;\n"
           "\t\telse if (IS_ENABLED(CONFIG_USB_DWC3_GADGET))\n"
           "\t\t\tmode = USB_DR_MODE_PERIPHERAL;\n")
    if old not in s:
        print("DIAG-FAIL: dr_mode default 分支锚点不匹配")
        sys.exit(2)
    s = s.replace(old, new, 1)
    done.append("default-branch")

    old = ("\tdwc->dis_u3_susphy_quirk = device_property_read_bool(dev,\n"
           "\t\t\t\t\"snps,dis_u3_susphy_quirk\");\n"
           "\tdwc->dis_u2_susphy_quirk = device_property_read_bool(dev,\n"
           "\t\t\t\t\"snps,dis_u2_susphy_quirk\");\n")
    new = old + ("\t/* " + MARK + ": 厂商 DT 没写 quirk，U2 suspend-phy 会把串口弄死 */\n"
                 "\tdwc->dis_u3_susphy_quirk = true;\n"
                 "\tdwc->dis_u2_susphy_quirk = true;\n"
                 "\tdwc->usb2_lpm_disable = true;\n")
    if old not in s:
        print("DIAG-FAIL: susphy quirk 锚点不匹配")
        sys.exit(2)
    s = s.replace(old, new, 1)
    done.append("quirks")

    open(p, "w", encoding="utf-8").write(s)
    print("F OK: %s -> %s" % (F, " | ".join(done)))


if __name__ == "__main__":
    main()
