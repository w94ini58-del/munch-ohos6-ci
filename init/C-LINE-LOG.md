# C 线推进日志（简洁）

| 轮次 | 内核/init | 上了什么 | 结果 |
|---|---|---|---|
| C1 | 6.6 + probe-v5 | 贝本 cmdline | 无 COM，600s 自回安卓 |
| C2 | +D/E | femto PHY 降级 | 无 COM |
| C5 | +F | dr_mode 枚举修正 | 无 COM |
| C6 | +G | wrapper 容忍缺 reset/clk/ICC | 无 COM |
| C7 | probe-v6 | 时间编码（结构 0-7） | **code=3**：wrapper 绑了，core 没绑（delta=335s） |
| C8 | probe-v7 | kmsg 关键词编码 | （被 C9 取代） |
| C9 | probe-v7 + H | core 容忍 generic phy 的 -EPROBE_DEFER | **code=8**：defer 消失，暴露出 dwc3 自己报 "failed to"（delta≈339s） |
| C10 | probe-v8 | 30 档短语/errno 细分码 | 构建完成但未上机（手机进 bootloader 后 USB 掉线，ProblemCode 43，等恢复） |
| C11 | probe-v8 + H + **J2** | soft reset 放宽到 100ms 且超时不致命 + extcon 可选 | 本轮构建 |

时间编码解码：adb 回位延时 = fastboot boot 后 delta；
delta ≈ 10 + (60 + code*30) + 30（init 启动偏移 + 安卓开机）；v8 码表改为 delta ≈ 10 + (60 + code*20) + 30。

## 关键结论

- wrapper（a600000.ssusb）已经能 probe 成功 —— G 组有效。
- 死在子设备 a600000.dwc3 不绑定：`dwc3_core_get_phy()` 里 generic phy 只放行
  -ENOSYS/-ENODEV，遇到 -EPROBE_DEFER 就返回 → core probe -517 → 循环 defer。
- 厂商 DT 的 usb2-phy/usb3-phy 指向 mainline qcom-snps-femto-v2-phy，该 provider 自己
  probe 不成功（时钟/供电来源对不上），所以 defer 永远等不到。
- H 组就是把这个 defer 归为“没有 phy”（phy-core 对 NULL phy 全部先判空，安全）。

## J2 组（C11 起）

C9 的 code=8 说明 core 已经绑上驱动、但 probe 内部报 "failed to"。mainline 6.6 core.c
里 probe 阶段会打 "failed to" 且致命的只有三处：extcon、initialize core、event buffers。
J2 把前两处变软：

1. `dwc3_core_soft_reset()` 轮询 1000×udelay(1)=1ms → 2000×udelay(50)=100ms；
   `dwc3_core_init()` 里 soft reset 超时从 goto err_exit_phy 改成 warn + 继续。
2. `dwc3_get_extcon()` 的 -EPROBE_DEFER/-ENODEV/-ENOENT 视为"没有 extcon"，置 NULL 继续。

G 组把 `resets` 置 NULL 之后，reset_control_assert/deassert(NULL) 都返回 0，
等于 fastboot 交过来的控制器从来没被 reset 过 —— 这正是 soft reset 容易超时的原因。

## 工程注记

- `tools/patch-h-phy.py` 已改为自包含：自己实现 H 的两处锚点，并在末尾调 `patch-j-softreset.py`。
  因此 CI 的 S2a4（只跑 patch-g-wrap.py，其 apply_h() 调 h-phy）就会自然带上 J2，
  不需要改 workflow 或 g-wrap。
- cache key 不含 `patch-h-phy.py`/`patch-j-softreset.py`，所以每次改这俩要顺便改 `init/**` 强制 cache miss。
