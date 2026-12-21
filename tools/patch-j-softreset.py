#!/usr/bin/env python3
"""J 组（J2）：让 dwc3 core 的两个“厂商 DT 有、mainline 不认”点不再致命。

背景：C9（v7）上机拿到 code=8，即 dwc3 core 自己打了 "failed to ..."。
mainline 6.6 的 drivers/usb/dwc3/core.c 里，probe 阶段能打 "failed to" 且致命的就三条：
  - "failed to get extcon"      ← dwc3_get_extcon()，厂商 DT 的 extcon 句柄 mainline 解析不到
  - "failed to initialize core" ← dwc3_core_init()，内部最可能就是 soft reset 超时
  - "failed to allocate event buffers"（内存类，忽略）

修法（两处，都只在本行精确匹配时改，幂等）：
 1) dwc3_core_soft_reset()：轮询 udelay(1)→udelay(50)，次数 1000→2000（预算 ~100ms），
    并把 dwc3_core_init() 里 “soft reset 失败 → goto err_exit_phy” 改成 warn + 继续，
    让 probe 走到 gadget init（C 线只要 ttyGS0）。
 2) extcon：-EPROBE_DEFER/-ENODEV/-ENOENT 一律视为“没有 extcon”，置 NULL 继续；
    其它错误仍照原样返回，避免掩盖真问题。

用法：python3 patch-j-softreset.py <kernel_src_dir>
"""
import sys
import pathlib

MARK = "munch-J2"
MARK_OLD = "munch-J"

OLD_RETRIES = "\tint\t\tretries = 1000;\n"
NEW_RETRIES = "\tint\t\tretries = 2000; /* munch-J2: 1ms*1000 -> 50us*2000 = 100ms */\n"

OLD_LOOP_1 = """\t\tif (DWC3_VER_IS_WITHIN(DWC31, 190A, ANY) || DWC3_IP_IS(DWC32))
\t\t\tmsleep(20);
\t\telse
\t\t\tudelay(1);
"""
NEW_LOOP_1 = """\t\tif (DWC3_VER_IS_WITHIN(DWC31, 190A, ANY) || DWC3_IP_IS(DWC32))
\t\t\tmsleep(20);
\t\telse
\t\t\tudelay(50); /* munch-J2: 对 sm8250 太短，放宽到 50us */
"""
OLD_LOOP_2 = """\t\tif (DWC3_VER_IS_WITHIN(DWC31, 190A, ANY) || DWC3_IP_IS(DWC32))
\t\t\tmsleep(20);
\t\telse
\t\t\tudelay(50); /* munch-J: 1ms 太短，放宽到 ~50ms */
"""
NEW_LOOP_2 = """\t\tif (DWC3_VER_IS_WITHIN(DWC31, 190A, ANY) || DWC3_IP_IS(DWC32))
\t\t\tmsleep(20);
\t\telse
\t\t\tudelay(50); /* munch-J2: 对 sm8250 太短，放宽到 50us */
"""

OLD_INIT = """\tret = dwc3_core_soft_reset(dwc);
\tif (ret)
\t\tgoto err_exit_phy;
"""
NEW_INIT = """\tret = dwc3_core_soft_reset(dwc);
\tif (ret) /* munch-J2: 超时不致命，继续走 gadget init */
\t\tdev_warn(dwc->dev, "munch-J2: soft reset 超时(%d)，继续\\n", ret);
"""

OLD_EXTCON = """\tdwc->edev = dwc3_get_extcon(dwc);
\tif (IS_ERR(dwc->edev)) {
\t\tret = dev_err_probe(dwc->dev, PTR_ERR(dwc->edev), "failed to get extcon\\n");
\t\tgoto err_free_event_buffers;
\t}
"""
NEW_EXTCON = """\tdwc->edev = dwc3_get_extcon(dwc);
\tif (IS_ERR(dwc->edev)) {
\t\tlong err = PTR_ERR(dwc->edev);

\t\tif (err == -EPROBE_DEFER || err == -ENODEV || err == -ENOENT) {
\t\t\t/* munch-J2: 厂商 DT 的 extcon 句柄 mainline 解析不到，
\t\t\t * 不强求；dr_mode 由 DT 决定，C 线只要 peripheral。 */
\t\t\tdev_warn(dwc->dev, "munch-J2: 无 extcon(%ld)，按无 extcon 继续\\n", err);
\t\t\tdwc->edev = NULL;
\t\t} else {
\t\t\tret = dev_err_probe(dwc->dev, err, "failed to get extcon\\n");
\t\t\tgoto err_free_event_buffers;
\t\t}
\t}
"""


def patch(path):
    p = pathlib.Path(path)
    if not p.exists():
        print(f"[j] 缺文件 {p}")
        return 2
    s = p.read_text(encoding="utf-8", errors="surrogateescape")
    if MARK in s:
        print(f"[j] 已打过 {p.name} (munch-J2)")
        return 0
    n = 0
    for i in range(2):  # 兼容 t9 那种已含旧 J 的树
        if OLD_RETRIES in s:
            s = s.replace(OLD_RETRIES, NEW_RETRIES, 1)
            n += 1
            break
    if OLD_LOOP_1 in s:
        s = s.replace(OLD_LOOP_1, NEW_LOOP_1, 1)
        n += 1
    elif OLD_LOOP_2 in s:
        s = s.replace(OLD_LOOP_2, NEW_LOOP_2, 1)
        n += 1
    if OLD_INIT in s:
        s = s.replace(OLD_INIT, NEW_INIT, 1)
        n += 1
    if OLD_EXTCON in s:
        s = s.replace(OLD_EXTCON, NEW_EXTCON, 1)
        n += 1
    if n == 0:
        print(f"[j] 无匹配 {p}")
        return 1
    p.write_text(s, encoding="utf-8", errors="surrogateescape")
    print(f"[j] {p.name} 改动 {n} 处")
    return 0


if __name__ == "__main__":
    root = sys.argv[1] if len(sys.argv) > 1 else "."
    sys.exit(patch(pathlib.Path(root) / "drivers/usb/dwc3/core.c"))
