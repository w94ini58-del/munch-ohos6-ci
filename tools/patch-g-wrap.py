#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""munch C 线 G 组补丁（C6）：让 dwc3-qcom wrapper 在“厂商 DT 与 mainline 假设不一致”时活下来。

C5 实机：无 COM（300s），说明 A~F 之后 wrapper 仍然没把 dwc3 core 交给内核。
逐行读 dwc3_qcom_probe() 发现三处硬失败，都是厂商 DT 有、mainline 不认：

 1) resets：devm_reset_control_array_get_optional_exclusive() 走厂商 gcc 的 reset 索引
    （<0x15 0x22>），mainline gcc-sm8250 的 reset 编号不同 → 可能 -EINVAL；原代码 IS_ERR 直接 return。
    修：取不到就 warn + 置 NULL（reset_control_assert(NULL) 安全返回 0）。
 2) clocks：dwc3_qcom_clk_init() 用 of_clk_get(np, i) 按索引拿 6 个时钟
    （core_clk/iface_clk/bus_aggr_clk/utmi_clk/sleep_clk/xo）。厂商 DT 的 <0x15 0xb6> 等索引
    是按厂商 GCC 编号写的，mainline gcc-sm8250 导出的编号完全不同 → 必然拿不到。
    修：拿不到就 warn + 跳过（ABL 已经把这路 USB 时钟配好，能拿几个算几个）。
 3) interconnects：dwc3_qcom_interconnect_init() 强制 of_icc_get(dev,"usb-ddr"/"apps-usb")，
    厂商 DT 里没有任何 interconnects（用的是老 qcom,msm-bus） → -ENODEV
    → 原代码 goto depopulate，把刚 of_platform 注册好的 dwc3 core 又拆掉。
    修：-ENODEV/-ENOENT 视为“没有 ICC”，跳过带宽投票。

C9 追加：本脚本开头会顺手调用 tools/patch-h-phy.py（H 组：core 容忍 generic phy 的
-EPROBE_DEFER）。C7 时间编码已证 wrapper 绑上了、但 a600000.dwc3 没绑驱动。

用法：python3 patch-g-wrap.py <kernel_src_dir>
幂等：含标记即 already 退 0；锚点不匹配打 DIAG 退 2。
"""
import os
import subprocess
import sys

F = "drivers/usb/dwc3/dwc3-qcom.c"
MARK = "munch-c-line-wrap"


def apply_h(root):
    """H 组：core.c 的 generic phy 放行 -EPROBE_DEFER（defer 就当没 phy）。"""
    here = os.path.dirname(os.path.abspath(__file__))
    h = os.path.join(here, "patch-h-phy.py")
    if not os.path.exists(h):
        print("DIAG-WARN: 未找到 %s，H 组跳过" % h)
        return 0
    r = subprocess.run([sys.executable, h, root], capture_output=True, text=True)
    print((r.stdout or "").strip())
    if r.returncode != 0:
        print("DIAG-FAIL: H 组失败 rc=%d %s" % (r.returncode, (r.stderr or "").strip()[:300]))
        return 2
    return 0


def main():
    if len(sys.argv) != 2:
        print("usage: patch-g-wrap.py <kernel_src_dir>")
        sys.exit(64)

    if apply_h(sys.argv[1]) != 0:
        sys.exit(2)

    p = os.path.join(sys.argv[1], F)
    if not os.path.exists(p):
        print("DIAG-FAIL: %s 不存在" % F)
        sys.exit(2)
    s = open(p, encoding="utf-8").read()
    if MARK in s:
        print("already: %s 已含 %s" % (F, MARK))
        return

    done = []

    # ---- 1) reset 拿不到就跳过 ----
    old = ("\tqcom->resets = devm_reset_control_array_get_optional_exclusive(dev);\n"
           "\tif (IS_ERR(qcom->resets)) {\n"
           "\t\treturn dev_err_probe(&pdev->dev, PTR_ERR(qcom->resets),\n"
           "\t\t\t\t     \"failed to get resets\\n\");\n"
           "\t}\n")
    new = ("\tqcom->resets = devm_reset_control_array_get_optional_exclusive(dev);\n"
           "\tif (IS_ERR(qcom->resets)) {\n"
           "\t\t/* " + MARK + ": 厂商 reset 索引属厂商 GCC，mainline 解析不到；\n"
           "\t\t * reset 只是“清一次控制器”，拿不到就跳过，不能让 probe 直接死。 */\n"
           "\t\tdev_warn(&pdev->dev, \"munch: 取 reset 失败(%ld)，跳过\\n\",\n"
           "\t\t\t PTR_ERR(qcom->resets));\n"
           "\t\tqcom->resets = NULL;\n"
           "\t}\n")
    if old not in s:
        print("DIAG-FAIL: resets 锚点不匹配")
        sys.exit(2)
    s = s.replace(old, new, 1)
    done.append("resets-optional")

    # ---- 2) 时钟拿不到就跳过 ----
    old = ("\t\tclk = of_clk_get(np, i);\n"
           "\t\tif (IS_ERR(clk)) {\n"
           "\t\t\twhile (--i >= 0)\n"
           "\t\t\t\tclk_put(qcom->clks[i]);\n"
           "\t\t\treturn PTR_ERR(clk);\n"
           "\t\t}\n"
           "\n"
           "\t\tret = clk_prepare_enable(clk);\n"
           "\t\tif (ret < 0) {\n"
           "\t\t\twhile (--i >= 0) {\n"
           "\t\t\t\tclk_disable_unprepare(qcom->clks[i]);\n"
           "\t\t\t\tclk_put(qcom->clks[i]);\n"
           "\t\t\t}\n"
           "\t\t\tclk_put(clk);\n"
           "\n"
           "\t\t\treturn ret;\n"
           "\t\t}\n")
    new = ("\t\tclk = of_clk_get(np, i);\n"
           "\t\tif (IS_ERR(clk)) {\n"
           "\t\t\t/* " + MARK + ": 厂商 DT 的 clocks 索引按厂商 GCC 编号，mainline gcc-sm8250\n"
           "\t\t\t * 编号不同 → 必然拿不到。ABL 已配好这路 USB 时钟，跳过即可。 */\n"
           "\t\t\tdev_warn(dev, \"munch: clk[%d] 缺失(%ld)，跳过\\n\", i, PTR_ERR(clk));\n"
           "\t\t\tqcom->clks[i] = NULL;\n"
           "\t\t\tcontinue;\n"
           "\t\t}\n"
           "\n"
           "\t\tret = clk_prepare_enable(clk);\n"
           "\t\tif (ret < 0) {\n"
           "\t\t\tdev_warn(dev, \"munch: clk[%d] 使能失败(%d)，跳过\\n\", i, ret);\n"
           "\t\t\tclk_put(clk);\n"
           "\t\t\tqcom->clks[i] = NULL;\n"
           "\t\t\tcontinue;\n"
           "\t\t}\n")
    if old not in s:
        print("DIAG-FAIL: clk 锚点不匹配")
        sys.exit(2)
    s = s.replace(old, new, 1)
    done.append("clk-optional")

    # ---- 3) ICC 缺失视为没有 ----
    old = ("\tqcom->icc_path_ddr = of_icc_get(dev, \"usb-ddr\");\n"
           "\tif (IS_ERR(qcom->icc_path_ddr)) {\n"
           "\t\treturn dev_err_probe(dev, PTR_ERR(qcom->icc_path_ddr),\n"
           "\t\t\t\t     \"failed to get usb-ddr path\\n\");\n"
           "\t}\n")
    new = ("\tqcom->icc_path_ddr = of_icc_get(dev, \"usb-ddr\");\n"
           "\tif (IS_ERR(qcom->icc_path_ddr)) {\n"
           "\t\t/* " + MARK + ": 厂商 DT 没有 interconnects（走老 qcom,msm-bus），\n"
           "\t\t * 原代码会 goto depopulate 把刚注册的 dwc3 core 拆掉。 */\n"
           "\t\tif (PTR_ERR(qcom->icc_path_ddr) == -ENODEV ||\n"
           "\t\t    PTR_ERR(qcom->icc_path_ddr) == -ENOENT) {\n"
           "\t\t\tdev_warn(dev, \"munch: 无 usb-ddr 路径，跳过带宽投票\\n\");\n"
           "\t\t\tqcom->icc_path_ddr = NULL;\n"
           "\t\t\tqcom->icc_path_apps = NULL;\n"
           "\t\t\treturn 0;\n"
           "\t\t}\n"
           "\t\treturn dev_err_probe(dev, PTR_ERR(qcom->icc_path_ddr),\n"
           "\t\t\t\t     \"failed to get usb-ddr path\\n\");\n"
           "\t}\n")
    if old not in s:
        print("DIAG-FAIL: icc ddr 锚点不匹配")
        sys.exit(2)
    s = s.replace(old, new, 1)

    old = ("\tqcom->icc_path_apps = of_icc_get(dev, \"apps-usb\");\n"
           "\tif (IS_ERR(qcom->icc_path_apps)) {\n"
           "\t\tret = dev_err_probe(dev, PTR_ERR(qcom->icc_path_apps),\n"
           "\t\t\t\t    \"failed to get apps-usb path\\n\");\n"
           "\t\tgoto put_path_ddr;\n"
           "\t}\n")
    new = ("\tqcom->icc_path_apps = of_icc_get(dev, \"apps-usb\");\n"
           "\tif (IS_ERR(qcom->icc_path_apps)) {\n"
           "\t\tif (PTR_ERR(qcom->icc_path_apps) == -ENODEV ||\n"
           "\t\t    PTR_ERR(qcom->icc_path_apps) == -ENOENT) {\n"
           "\t\t\tdev_warn(dev, \"munch: 无 apps-usb 路径，跳过带宽投票\\n\");\n"
           "\t\t\tqcom->icc_path_apps = NULL;\n"
           "\t\t\treturn 0;\n"
           "\t\t}\n"
           "\t\tret = dev_err_probe(dev, PTR_ERR(qcom->icc_path_apps),\n"
           "\t\t\t\t    \"failed to get apps-usb path\\n\");\n"
           "\t\tgoto put_path_ddr;\n"
           "\t}\n")
    if old not in s:
        print("DIAG-FAIL: icc apps 锚点不匹配")
        sys.exit(2)
    s = s.replace(old, new, 1)
    done.append("icc-optional")

    open(p, "w", encoding="utf-8").write(s)
    print("G OK: %s -> %s" % (F, " | ".join(done)))


if __name__ == "__main__":
    main()
