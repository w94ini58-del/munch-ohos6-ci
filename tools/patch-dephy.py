#!/usr/bin/env python3
"""munch C 线第二阶段补丁（D+E），目标：让 mainline 6.6 在这份厂商 DT 上真正拉起 USB2 控制器 + gadget。

D 组 drivers/phy/qualcomm/phy-qcom-snps-femto-v2.c
  厂商 DT: hsphy@88e3000 compatible=qcom,usb-hsphy-snps-femto
           clock-names=ref_clk_src / reset-names=phy_reset / 三路 supply 全指向未 probe 的 rpmh 容器
  mainline: 只要 qcom,usb-snps-femto-v2-phy；clk 取非 optional 的 ref；reset 取 NULL 名；
            devm_regulator_bulk_get 三路缺一即 fatal。
  结果就是 PHY 必然 -EPROBE_DEFER，dwc3 拿不到 PHY，控制器复位后 USB 全黑。
  做法：加兼容名 + ref->ref_clk_src 回退 + 复位 optional + 供电全 optional（靠 ABL 已上电）。

E 组 drivers/usb/dwc3/dwc3-qcom.c
  厂商 DT 里 wrapper reg = <0xa600000 0x100000>，把 dwc3 core 的 <0xa600000 0xd93c> 整段包住。
  wrapper 用 devm_ioremap_resource 先 request_mem_region，dwc3 core 再映射同一段 -> -EBUSY
  -> dwc3 完全起不来 -> 没有 UDC -> 没有 ttyGS0。
  做法：wrapper 侧改 devm_ioremap（只映射不 reserve），把 region 让给 dwc3 core。

用法：python3 patch-dephy.py <kernel_src_dir>
幂等：已打过打印 already 并退 0；打不上打印 DIAG 上下文并退 2。
"""
import os
import re
import sys

PHY = "drivers/phy/qualcomm/phy-qcom-snps-femto-v2.c"
MAP = "drivers/usb/dwc3/dwc3-qcom.c"
MARK_D = "munch-c-line-phy"
MARK_E = "munch-c-line-map"


def read(p):
    with open(p, encoding="utf-8") as f:
        return f.read()


def write(p, s):
    with open(p, "w", encoding="utf-8") as f:
        f.write(s)


def diag(s, anchor, n=8):
    if anchor not in s:
        print("DIAG: 锚点不存在 %r" % anchor)
        return
    i = s.index(anchor)
    ln = s.count("\n", 0, i)
    lines = s.splitlines()
    for k in range(max(0, ln - n), min(len(lines), ln + n + 1)):
        print("  %5d | %s" % (k + 1, lines[k]))


def fail(msg, s=None, anchor=None):
    print("DIAG-FAIL:", msg)
    if s is not None and anchor:
        diag(s, anchor)
    sys.exit(2)


def patch_phy(root):
    path = os.path.join(root, PHY)
    if not os.path.exists(path):
        fail("%s 不存在" % PHY)
    s = read(path)
    if MARK_D in s:
        print("D already: %s" % PHY)
        return

    # 1) 兼容名
    m = re.search(r'\{\s*\.compatible\s*=\s*"qcom,usb-snps-femto-v2-phy",?\s*\},', s)
    if not m:
        fail("of_match 里找不到 qcom,usb-snps-femto-v2-phy", s, "snps-femto-v2")
    s = (s[:m.end()] + '\n\t{ .compatible = "qcom,usb-hsphy-snps-femto" }, /* ' + MARK_D + ' */'
         + s[m.end():])

    # 2) ref 时钟回退
    old = ('\thsphy->clks[1].id = "ref";\n'
           '\thsphy->clks[1].clk = devm_clk_get(dev, "ref");\n'
           '\tif (IS_ERR(hsphy->clks[1].clk))\n'
           '\t\treturn dev_err_probe(dev, PTR_ERR(hsphy->clks[1].clk),\n'
           '\t\t\t\t     "failed to get ref clk\\n");')
    new = ('\t/* ' + MARK_D + ': 厂商 DT 用 ref_clk_src，也可能压根没给，全部容忍 */\n'
           '\thsphy->clks[1].id = "ref";\n'
           '\thsphy->clks[1].clk = devm_clk_get_optional(dev, "ref");\n'
           '\tif (!hsphy->clks[1].clk)\n'
           '\t\thsphy->clks[1].clk = devm_clk_get_optional(dev, "ref_clk_src");\n'
           '\tif (IS_ERR(hsphy->clks[1].clk)) {\n'
           '\t\tdev_warn(dev, "no ref clk, 靠 ABL 留下的时钟跑\\n");\n'
           '\t\thsphy->clks[1].clk = NULL;\n'
           '\t}')
    if old not in s:
        fail("时钟段锚点不匹配", s, 'devm_clk_get(dev, "ref")')
    s = s.replace(old, new, 1)

    # 3) 复位 optional
    old = ('\thsphy->phy_reset = devm_reset_control_get_exclusive(&pdev->dev, NULL);\n'
           '\tif (IS_ERR(hsphy->phy_reset)) {\n'
           '\t\tdev_err(dev, "failed to get phy core reset\\n");\n'
           '\t\treturn PTR_ERR(hsphy->phy_reset);\n'
           '\t}')
    new = ('\t/* ' + MARK_D + ': 复位可选（厂商 DT reset-names=phy_reset，mainline 取 NULL 名） */\n'
           '\thsphy->phy_reset = devm_reset_control_get_optional_exclusive(&pdev->dev, NULL);\n'
           '\tif (IS_ERR(hsphy->phy_reset)) {\n'
           '\t\tdev_warn(dev, "no phy reset, 继续\\n");\n'
           '\t\thsphy->phy_reset = NULL;\n'
           '\t}')
    if old not in s:
        fail("复位段锚点不匹配", s, "devm_reset_control_get_exclusive(&pdev->dev, NULL)")
    s = s.replace(old, new, 1)

    # 4) num_vregs 字段
    old = '\tstruct regulator_bulk_data vregs[SNPS_HS_NUM_VREGS];'
    if old not in s:
        fail("结构体 vregs 锚点不匹配", s, "struct regulator_bulk_data vregs")
    s = s.replace(old, old + '\n\tunsigned int num_vregs; /* ' + MARK_D + ' */', 1)

    # 5) 供电降级
    old = ('\tnum = ARRAY_SIZE(hsphy->vregs);\n'
           '\tfor (i = 0; i < num; i++)\n'
           '\t\thsphy->vregs[i].supply = qcom_snps_hsphy_vreg_names[i];\n'
           '\n'
           '\tret = devm_regulator_bulk_get(dev, num, hsphy->vregs);\n'
           '\tif (ret)\n'
           '\t\treturn dev_err_probe(dev, ret,\n'
           '\t\t\t\t     "failed to get regulator supplies\\n");')
    new = ('\tnum = ARRAY_SIZE(hsphy->vregs);\n'
           '\tfor (i = 0; i < num; i++)\n'
           '\t\thsphy->vregs[i].supply = qcom_snps_hsphy_vreg_names[i];\n'
           '\n'
           '\t/* ' + MARK_D + ': 厂商 DT 的 vdd/vdda18/vdda33 全挂在未 probe 的 rpmh 容器上，\n'
           '\t * bulk_get 必然失败；降级为无供电控制，靠 ABL 已上电。 */\n'
           '\tret = devm_regulator_bulk_get(dev, num, hsphy->vregs);\n'
           '\tif (ret) {\n'
           '\t\tdev_warn(dev, "supplies 不可用 (%d)，无供电控制继续\\n", ret);\n'
           '\t\thsphy->num_vregs = 0;\n'
           '\t} else {\n'
           '\t\thsphy->num_vregs = num;\n'
           '\t}')
    if old not in s:
        fail("供电段锚点不匹配", s, "devm_regulator_bulk_get(dev, num, hsphy->vregs)")
    s = s.replace(old, new, 1)

    # 6) bulk enable/disable 用 num_vregs
    ne = s.count("regulator_bulk_enable(ARRAY_SIZE(hsphy->vregs), hsphy->vregs)")
    nd = s.count("regulator_bulk_disable(ARRAY_SIZE(hsphy->vregs), hsphy->vregs)")
    if ne < 1 or nd < 1:
        fail("bulk_enable/disable 调用点没找到 (en=%d dis=%d)" % (ne, nd))
    s = s.replace("regulator_bulk_enable(ARRAY_SIZE(hsphy->vregs), hsphy->vregs)",
                  "regulator_bulk_enable(hsphy->num_vregs, hsphy->vregs)")
    s = s.replace("regulator_bulk_disable(ARRAY_SIZE(hsphy->vregs), hsphy->vregs)",
                  "regulator_bulk_disable(hsphy->num_vregs, hsphy->vregs)")

    # 7) reset assert/deassert 判空
    for fn in ("reset_control_assert", "reset_control_deassert"):
        s = s.replace("\t\t%s(hsphy->phy_reset);" % fn,
                      "\t\tif (hsphy->phy_reset)\n\t\t\t%s(hsphy->phy_reset);" % fn)
        s = s.replace("\t%s(hsphy->phy_reset);" % fn,
                      "\tif (hsphy->phy_reset)\n\t\t%s(hsphy->phy_reset);" % fn)

    write(path, s)
    print("D OK: %s compat|clk|reset|vregs|bulk_ops(%d/%d)" % (PHY, ne, nd))


def patch_map(root):
    path = os.path.join(root, MAP)
    if not os.path.exists(path):
        fail("%s 不存在" % MAP)
    s = read(path)
    if MARK_E in s:
        print("E already: %s" % MAP)
        return
    old = ('\tqcom->qscratch_base = devm_ioremap_resource(dev, parent_res);\n'
           '\tif (IS_ERR(qcom->qscratch_base)) {\n'
           '\t\tret = PTR_ERR(qcom->qscratch_base);\n'
           '\t\tgoto free_urs;\n'
           '\t}')
    new = ('\t/* ' + MARK_E + ': 厂商 DT 把整个 1M 段给了 wrapper，dwc3 core 还要在同一段\n'
           '\t * 上 devm_ioremap_resource，若 wrapper 先 request_mem_region 就必然 EBUSY。\n'
           '\t * 这里只映射不占资源，把 region 让给 dwc3 core。 */\n'
           '\tqcom->qscratch_base = devm_ioremap(dev, parent_res->start,\n'
           '\t\t\t\t\t   resource_size(parent_res));\n'
           '\tif (!qcom->qscratch_base) {\n'
           '\t\tdev_err(dev, "failed to map qscratch\\n");\n'
           '\t\tret = -ENOMEM;\n'
           '\t\tgoto free_urs;\n'
           '\t}')
    if old not in s:
        fail("qscratch 映射段锚点不匹配", s, "qscratch_base")
    s = s.replace(old, new, 1)
    write(path, s)
    print("E OK: %s qscratch -> devm_ioremap" % MAP)


def main():
    if len(sys.argv) != 2:
        print("usage: patch-dephy.py <kernel_src_dir>")
        sys.exit(64)
    root = sys.argv[1]
    patch_phy(root)
    patch_map(root)
    print("== D+E 全部到位 ==")


if __name__ == "__main__":
    main()
