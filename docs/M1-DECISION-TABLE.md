# M1 上机判读表（probe 串口输出 → 下一步做什么）

设备：Redmi K40S / munch（SM8250/kona），串口 **COM4 @115200**，内核 cmdline 带
`earlycon=qcom_geni,0x00a90000,115200 console=ttyGS0,115200n8 loglevel=8`。

## 一、 Boot 动作本身的结果

| 现象 | 含义 | 下一步 |
|---|---|---|
| `fastboot boot` 直接回 `FAILED (remote: 'unknown command')` | bootloader 不认 fastboot boot | 路线的先决条件崩了，改用 vendor_boot 或回到路线 A |
| 命令成功、设备 3 秒内重新枚举到 fastboot | 镜像没被接受（校验/头部错），落地即回落 | 查 header v3 字段，先跑 `tools/parse-boot.py` |
| 命令成功、屏幕黑、串口有内核日志 | **正常**，内核在跑 | 看下面第二节 |
| 命令成功、屏幕黑、串口零输出 | 内核没跑到 earlycon 之前就挂了，或 DT 完全不对 | 换 defconfig 最小配置重试，最多 2 次 |
| 连 fastboot / adb / 串口全没 | 三无状态 | **人工长按电源 10 秒**，autopilot 会停在安全闸不再推 |

## 二、 串口日志到哪一行 → 卡在哪一层

按出现顺序检查，**第一个卡住的位置就是病根**：

1. `Booting Linux on physical CPU` → 内核已解压并抢到串口。卡在这一行之前 = 压缩/加载地址/Image 格式问题。
2. `Machine model: ...` 或 `OF: fdt:` 行 → 设备树被解析了。看看 model 写的是不是 munch/Umi。
3. `GICv3` / `arch_timer` / `psci` 行 → 时钟与中断控。卡在这里 = DT 里 timer/psci 节点不匹配。
4. `qcom_geni_serial` 或 `console [ttyGS0] enabled` → 控制台接管，后面就能看到完整 log。
5. `Freeing unused kernel image` + `probe] uname:` → **内核 + initramfs 全通**，这一版就是可用基线。
6. `probe] cmdline:` → 启动参数传递正确。
7. `probe] /sys/class/drm/card0-DSI-1 存在` → DRM/DSI 起来了（但“存在”不等于“出图”）。
8. `probe] fb 已绘绿屏` → framebuffer 可用，屏幕应该绿了。

## 三、 屏幕现象对应结论（即使串口通）

| 屏幕 | 串口 | 结论 |
|---|---|---|
| 黑屏、无背光 | 到第 4 层 | 面板/供电（VCI/AVDD/DVDD）没起，DSI 没初始化 |
| 黑屏、有背光 | 到第 4-5 层 | DSC 或 panel on 序列不对（参考 `PANEL-FACTS.md`） |
| 绿屏 | 到第 8 层 | **M1 达成**，下一阶段接 composer/桌面 |
| 花屏/斜纹 | 到第 8 层 | stride/格式错，不是启动问题 |
| 开机动画/厂商 logo 死循环 | 串口无本内核日志 | 根本没 boot 进去，仍跑的是 Android |

## 四、 每轮必须记的三件事

1. `boot-munch.img` 的 sha256（autopilot 已写入 `routeb/logs/<tag>-summary.json`）
2. 串口日志全量（`routeb/logs/<tag>-serial.log`）
3. 停下来时最后三行 + 是否有 backlight（人眼只能现场看，不在现场就记“未知”）

## 五、 已知的两个坑

- **DSC 不能关**：munch 的 12 个面板变体全是 `_dsc_cmd`，关 DSC 面板不出图（见 `kernel/DTB-FINDINGS.md`）。
- **boot.img v3 不带 dtb**：bootloader 会用 `dtbo_a` 里原厂的 munch 设备树，所以主线的 dts 还不是第一优先级；先验证“内核能不能跑 + 串口能不能出”。
