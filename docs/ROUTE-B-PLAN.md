# 路线 B 计划（OH 6.x on munch）

## 为什么换路线

路线 A 已封存，断点明确：

- 单镜像 128MB vs OH 标准系统四分区模型（system 1.6GB 挂 `/usr` + vendor 512MB）→ 装不下
- 4.19.325 低于 OH 官方基线（5.10 / 6.6），HDF 补丁只为后者出
- samgr 常驻失败：`set context fail!` → exit 255

路线 A 拿到的资产（不浪费）：点屏、触控、串口、最小用户态、loop+erofs、华为 init 当 PID1、
参数权限链、12 个面板变体的 dtsi 数值、dsi_prop 选屏机制。

## 关键判据（已实测）

> super 空闲 **2,787,160,064 B = 2.60 GiB** ≥ 2.5GB 阈值 → 「往 super 空闲区写 + loop 挂载」方案成立。

余量 100MB 级，别把它当宽裕：OH system 镜像要压到 2.5GB 以内（erofs + lz4hc）。

## 里程碑

### M1 · 内核换基（本仓 CI）
- mainline 6.6.y / 6.12.y + `qcom_defconfig` 出 Image + dtbs
- **待解决**：munch 的 dtb 上游没有（`sm8250-xiaomi-munch.dtb`），有两条路：
  1. 从 vendor dtbo 反推 overlay（路线 A 已有 `munch-overlay.dts`，12537 条节点）
  2. 用上游 `sm8250-mtp` 起步，只补 munch 差异（面板/触控/供电）
- 验收：Image + 能进 initramfs 的 dtb，`fastboot boot` 后串口有输出

### M2 · 显示（最大不确定项）
- 上游 msm/dpu 对 sm8250 支持较好，但 LTPO 面板 120Hz + DSC 需要自己的 panel 驱动
- 面板参数已在 `PANEL-FACTS.md` 固化（1080×2400 / 120Hz / cmd mode + DSC / phy-timings 14B / bpp 24）
- 退化路径：先 `simpledrm`/fbdev 出图，保证有屏可用，再上真驱动

### M3 · OH 用户态 loop 挂载
- erofs 打 stage2 → 写到 super 空闲区（**这是唯一要写分区的地方，需单独决策**）
- cmdline `ohos.required_mount.*` 指向 loop 设备
- 风险：写 super 会碰 Android 的 dynamic partitions，必须先 `lpdump` 存档 + 演练回滚

### M4 · 图形
- Mesa freedreno（Adreno 650），比 Mali 闭源 blob 好一个数量级
- 需要 msm DRM 工作正常 → 依赖 M2

### M5 · 通话（可选，成本最高）
- 参考 PaeoniaOS `ril-bridge`：OH 侧 musl 插件（实现 `HRil*Ops` 六张表，由 `riladapter_host` / `libhril_hdf` 加载）
  ↔ 自定义线协议 ↔ bionic 侧桥（dlopen `libbinder_ndk`，绑 `android.hardware.radio.IRadio`）→ munch 自己的 qcril
- 详见 `RIL-BRIDGE-NOTES.md`

## 开放问题

1. munch 的 dtb 从哪来：反推 overlay 还是上游起步？（M1 决策点）
2. OH 6.x 用户态从哪来：donor 提取（华为 Pura 70 那套 33GB 树）还是 OpenHarmony 官方 release？
3. super 空闲区写 loop 镜像的可行性演练：`lpdump` 存档 → 写 → 挂 → 回滚，全程不碰 Android 分区
4. 4.19 与 6.6 的取舍：6.6 上游支持 sm8250 显示，但 munch 的 panel/触控要补；4.19 vendor 树已有全部驱动但低于 OH 基线
