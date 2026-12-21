# M2 写路径分析：不写分区，天花板在哪里

写于 2026-12-21，基于实测（非推测）：设备 `verifiedbootstate=orange`、已解锁、无 root、`dd` 被 SELinux 拒。

## 结论先说

| 目标 | 能不能不写分区做到 | 原因 |
|---|---|---|
| M1 内核起来 + 串口日志 + init 跑完 | ✅ 能 | `fastboot boot` 把 Image 装进内存跑，bootloader 从 `dtbo` 给设备树 |
| M1 点亮屏幕（DSC video 面板） | ❌ 不能 | 设备树只能来自 `dtbo_a`；上游内核解析不了厂商绑定 |
| M2 桌面/composer | ❌ 不能 | 需要 OH 用户态真的挂成 / |
| M3 super 空闲区 loop 挂 OH | ❌ 不能 | `losetup` / 写 super 都需要 root |

**一句话：M1 之外每一条都卡在“要么一次写分区，要么拿到 root”。**

## 三条可选写路径（风险从低到高）

### 路径 1：只写 `dtbo`（最小写操作）

- 写什么：`dtbo_a`，32MB 分区（`0x2000000`），写入的是我们自己编的 munch overlay 合成的 dtbo
- 为什么能点屏：内核一旦拿到正确的 qcom 绑定 dtb，`msm`/`dsi` 驱动才有机会 probe
- 风险：dtbo 写坏 → 下次启动设备树错 → 黑屏；但 **`fastboot boot` + 原厂 boot 仍可用**，且 dtbo 可单独恢复
- 必做前置：
  ```bash
  adb reboot bootloader
  fastboot getvar current-slot          # 确认还是 a
  fastboot fetch dtbo_a dtbo_a.bak      # 先备份到 PC（fastboot fetch 需支持；不支持则用 fastboot dump）
  fastboot flash dtbo dtbo-munch.img    # ← 唯一一次写
  fastboot reboot
  ```
- 回滚：`fastboot flash dtbo dtbo_a.bak`

### 路径 2：写 `boot_a`（不推荐）

- 一旦写坏，就失去“还能回 Android”这个安全网（fastboot boot 不依赖 boot 分区，但心理与实际备份价值差）
- 且我们目标是“永不 flash”，与硬约束直接冲突

### 路径 3：DSU（Android 专用，OH 用不了）

- DSU 能把 GSI 装进 super 空闲区（实测空闲 2.60GiB），不需要 root，且能干净卸载
- 但 DSU 装的是 **Android GSI**，OH 的 init/samgr 不认 Android 的 vintf/apex 体系，装进去也起不来
- 价值：只能用来验证“super 空闲区 loop 挂载这条路本身能不能跑通”（M3 的机制预演）

## 如果用户永远不同意写

那就把路线 B 的目标锁定在 **M1 + 可持久观测**：

1. `boot-munch.img` 能稳定跑起来（内核 + initramfs + 串口）
2. initramfs 里塞进完整探针（DT model / DRM 节点 / 时钟 / regulator 状态）—— 这就是一份“不拆机也能拿到的硬件体检报告”
3. 把这些数据回输给 dtb 工作（哪天条件允许写 dtbo，一次到位）

这不是“失败退而求其次”，因为：没有这份体检数据，就算给你写权限也不知道该写什么。

## 做 M2 前必须先拿到的三样东西

1. `lpdump` 全文存档（super 布局 + 空闲区精确位置）
2. `dtbo_a` 原厂镜像备份（放在 PC 上，不是手机上）
3. 一次空跑演练：用 `fastboot flash dtbo <原厂备份>` 验证备份本身可用（写回原样，风险几乎为零）
