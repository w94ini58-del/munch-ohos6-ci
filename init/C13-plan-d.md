# C13 Plan D：换主线 DT（2026-12-22）

八轮（C1–C12）全在厂商 DT 框架里修 mainline dwc3，结构上注定失败：

1. 厂商 `rpmh-regulator` 是“一个容器挂所有 PMIC”，mainline 要求每 PMIC 一个 `qcom,pmXXXX-rpmh-regulators` 节点 → PHY 供电永远解析不到；
2. femto PHY 供电名（`vdd/vdda33/vdda18`）与 mainline（`vdda-pll/vdda18/vdda33`）不一致 → 必然 defer；
3. wrapper `reg=0xa600000/0x100000` 包住 dwc3 子节点，两边各自 ioremap → EBUSY。

Plan D 不再对抗厂商 DT：用主线自带的 `sm8250-mtp` 派生一颗 DT（`zz-munch-usb.dts`，只把 usb_1/usb_2 的 `dr_mode` 改成 peripheral），
通过 boot header v2 的 dtb 段传给内核。主线 DT 里 `usb@a600000` 是 `qcom,sm8250-dwc3`，mainline 原生匹配，C/D/E/F/G/H/J2/K 那串补丁全部不再需要。

打包：`tools/mk-boot-v2.py`（header v2，1660 字节头 + kernel + ramdisk + dtb）。
判定不变：init 探针仍在，UDC 起来会打 code 7 并把日志从 ttyGS0 吐出来。
