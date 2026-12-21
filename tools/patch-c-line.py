#!/usr/bin/env python3
"""patch-c-line.py —— 在 mainline 6.6 源码里打 C 线（munch 厂商 DT）补丁

设计原则（被 CI 上一版静默失败教育过）：
  * 不假定上游文本一字不差：用 regex 定位 + 打印命中上下文
  * 幂等：已经打过的直接报 already，退出 0
  * 任一目标找不到就打印 DIAG（含附近 40 行）并退出 2
  * 绝不在“部分成功”时返回 0
"""
import os
import re
import sys

DIAG_LINES = 40
problems = []


def read(p):
    with open(p, "r", encoding="utf-8", errors="replace") as f:
        return f.read()


def write(p, s):
    with open(p, "w", encoding="utf-8") as f:
        f.write(s)


def diag(path, text, needle):
    lines = text.split("\n")
    for i, ln in enumerate(lines):
        if needle in ln:
            a = max(0, i - 8)
            b = min(len(lines), i + 8)
            print("DIAG %s 附近（第 %d 行起）:" % (path, a + 1))
            for j in range(a, b):
                print("  %4d| %s" % (j + 1, lines[j]))
            return
    print("DIAG %s 里根本没有 %r（前 %d 行如下）:" % (path, needle, DIAG_LINES))
    for j, ln in enumerate(lines[:DIAG_LINES]):
        print("  %4d| %s" % (j + 1, ln))


def patch_a(ksrc):
    """dwc3-qcom 认 qcom,dwc-usb3-msm（厂商 wrapper 节点）"""
    p = os.path.join(ksrc, "drivers/usb/dwc3/dwc3-qcom.c")
    s = read(p)
    if "qcom,dwc-usb3-msm" in s:
        print("A already: dwc3-qcom 已有 qcom,dwc-usb3-msm")
        return
    m = re.search(r'^(\s*)\{\s*\.compatible\s*=\s*"qcom,dwc3"\s*\},[^\n]*$', s, re.M)
    if not m:
        diag(p, s, 'qcom,dwc3')
        problems.append("A: 找不到 dwc3_qcom_of_match 里的 qcom,dwc3 条目")
        return
    ind = m.group(1)
    add = '%s{ .compatible = "qcom,dwc-usb3-msm" }, /* munch 厂商 wrapper */' % ind
    s = s[:m.end()] + "\n" + add + s[m.end():]
    write(p, s)
    print("A OK: 插入 qcom,dwc-usb3-msm")


def patch_b(ksrc):
    """dwc3 core：厂商 usb-phy 指向 generic phy 会永久 -EPROBE_DEFER，当没 phy 处理"""
    p = os.path.join(ksrc, "drivers/usb/dwc3/core.c")
    s = read(p)
    if "|| ret == -EPROBE_DEFER)" in s and "dwc->usb2_phy = NULL" in s:
        print("B already: dwc3 core 已容错 EPROBE_DEFER")
        return
    pat = re.compile(r'if\s*\(\s*ret\s*==\s*-ENXIO\s*\|\|\s*ret\s*==\s*-ENODEV\s*\)')
    out = []
    last = 0
    n = 0
    for m in pat.finditer(s):
        tail = s[m.end():m.end() + 200]
        if not re.match(r'\s*\n?\s*dwc->usb[23]_phy\s*=\s*NULL', tail):
            continue
        out.append(s[last:m.start(0)])
        out.append('if (ret == -ENXIO || ret == -ENODEV || ret == -EPROBE_DEFER)')
        last = m.end()
        n += 1
    out.append(s[last:])
    if n < 2:
        diag(p, s, 'dwc->usb2_phy')
        problems.append("B: 期望 2 处 usb2/usb3 phy 容错，实际 %d 处" % n)
        return
    write(p, "".join(out))
    print("B OK: %d 处 phy 容错已放宽到 EPROBE_DEFER" % n)


def patch_c(ksrc):
    """qmp-ufs PHY 认 qcom,ufs-phy-qmp-v4（用 sm8250 配置）"""
    p = os.path.join(ksrc, "drivers/phy/qualcomm/phy-qcom-qmp-ufs.c")
    s = read(p)
    if "qcom,ufs-phy-qmp-v4" in s:
        print("C already: ufs phy 已有 qcom,ufs-phy-qmp-v4")
        return
    m = re.search(r'^(\s*)\.compatible\s*=\s*"qcom,sm8250-qmp-ufs-phy"\s*,\s*\n\s*\.data\s*=\s*&sm8250_ufsphy_cfg\s*,', s, re.M)
    if not m:
        diag(p, s, 'qcom,sm8250-qmp-ufs-phy')
        problems.append("C: 找不到 sm8250-qmp-ufs-phy 条目")
        return
    ind = m.group(1)
    add = ('\n%s}, {\n%s\t.compatible = "qcom,ufs-phy-qmp-v4",\n%s\t.data = &sm8250_ufsphy_cfg,'
           % (ind, ind, ind))
    s = s[:m.end()] + add + s[m.end():]
    write(p, s)
    print("C OK: 已加 qcom,ufs-phy-qmp-v4 → sm8250 配置")


def main():
    if len(sys.argv) < 2:
        print("用法: patch-c-line.py <ksrc>")
        return 2
    ksrc = sys.argv[1]
    if not os.path.isdir(ksrc):
        print("没有这个目录:", ksrc)
        return 2
    print("== C 线补丁（munch 厂商 DT → mainline 6.6）==")
    for fn in (patch_a, patch_b, patch_c):
        try:
            fn(ksrc)
        except Exception as e:
            problems.append("%s 抛异常: %r" % (fn.__name__, e))
    if problems:
        print("\n== 失败 %d 项 ==" % len(problems))
        for pb in problems:
            print(" -", pb)
        return 2
    print("\n== 三组补丁全部到位 ==")
    return 0


if __name__ == "__main__":
    sys.exit(main())
