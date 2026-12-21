# C 线推进日志（简洁）

| 轮次 | 内核/init | 上了什么 | 结果 |
|---|---|---|---|
| C1 | 6.6 + probe-v5 | 贝本 cmdline | 无 COM，600s 自回安卓 |
| C2 | +D/E | femto PHY 降级 | 无 COM |
| C5 | +F | dr_mode 枚举修正 | 无 COM |
| C6 | +G | wrapper 容忍缺 reset/clk/ICC | 无 COM |
| C7 | probe-v6 | 时间编码（结构 0-7） | **code=3**：wrapper 绑了，core 没绑（delta=335s） |
| C8 | probe-v7 | kmsg 关键词编码 | （被 C9 取代） |
| C9 | probe-v7 + H | core 容忍 generic phy 的 -EPROBE_DEFER | 待测 |

时间编码解码：adb 回位延时 = fastboot boot 后 delta；
delta ≈ 10 + (60 + code*30) + 30（init 启动偏移 + 安卓开机）。

## 关键结论

- wrapper（a600000.ssusb）已经能 probe 成功 —— G 组有效。
- 死在子设备 a600000.dwc3 不绑定：`dwc3_core_get_phy()` 里 generic phy 只放行
  -ENOSYS/-ENODEV，��到 -EPROBE_DEFER 就返回 → core probe -517 → 循环 defer。
- 厂商 DT 的 usb2-phy/usb3-phy 指向 mainline qcom-snps-femto-v2-phy，该 provider 自己
  probe 不成功（时钟/供电来源对不上），所以 defer 永远等不到。
- H 组就是把这个 defer 归为“没有 phy”（phy-core 对 NULL phy 全部先判空，安全）。
