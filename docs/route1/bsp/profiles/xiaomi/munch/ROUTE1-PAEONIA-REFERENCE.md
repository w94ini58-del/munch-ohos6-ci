# PaeoniaOS 可借鉴对照清单（munch / K40S 路线 1）

> 复核日期 2026-12-23。本地参照副本：
> - `paeonia-core/`（上游 core 仓源码，Apache-2.0）
> - `ref-paeonia/{core,bsp,builder}`（BSP 配方、builder schema、common 外设桥）
>
> 路线 1 定位：保留可运行的 Android 宿主，OH 运行时作 sidecar/容器启动，缓冲交宿主
> compositor 合成，GPU 由宿主管。本清单按"可直接借鉴 / 思路可借但需重写 / 不可套"
> 三档归类，并标注与 munch 当前缺口的对应关系。

## 0. 上游边界（先划清）

- core 仓**不含任何预编译 OH 运行时二进制**：`find *.z.so / *.so` 为空；合规说明明确
  "不托管闭源固件或商业预编译镜像"。
- 真机实测只覆盖 **Xiaomi 15S Pro / dijun / XRING O1**；芯片专属 BSP、`.prop`、TEE DRM
  后端拆到独立设备仓 `PaeoniaOS-Devices/xiaomi-xring-o1-bsp`，不在公开 core 内。
- 公开部分给的是**框架、协议、源码骨架、测试与工具链**；我们最大阻塞——aarch64
  `/system/lib64` 实现版 `.z.so` donor——上游开源部分同样不提供，仍须另找 aarch64
  整机/板卡镜像（6.1 RK3588 / RK3576 方向）。

## 1. 可直接借鉴（源码/协议/工具，本地已有副本）

| 模块 | 上游路径 | 对应 munch 产物 | 借鉴点 |
| :--- | :--- | :--- | :--- |
| 视口宿主桥 | `android-container/runtime/src/host/dijun_anco_viewport_bridge.c`（704 行） | `tools/munch_viewport_bridge.c` | socket 生命周期、帧槽位状态机、队列/释放计数、vsync 发布；真机 accept/SCM_RIGHTS/fence 收发顺序继续回看 |
| 视口 napi 消费侧 | `android-container/runtime/src/viewport_hap/native/dijun_anco_viewport_napi.c`（1056 行） | `tools/munch_viewport_napi.c` | napi 模块注册、XComponent 回调接线、触摸点回灌、帧消费 worker；BH56 `DJMD` reserve 打包待 donor RenderService 核对后对照补 |
| 触摸注入 | `android-container/runtime/src/host/anco_vp_uinput_core.c`（1595 行） | `tools/vp_touch_uinput.c` | uinput 设备创建、坐标/压力/多点映射、事件时序 |
| Sidecar 加载器 | `sidecar-runtime/dijun_sidecar_init.c`（6057 行） | `tools/munch_sidecar_init.c` | 命名空间创建顺序、cgroup v1/v2 冻结、只读分区守卫、pidfile 原子发布、早期设备等待、共享 init 命名空间红线校验 |
| 挂载守卫 | `sidecar-runtime/dijun_sidecar_mounts.c`（1253 行） | `fs/munch_sidecar_fs.sh` | `ro,norecovery` 只读挂载、bind 挂载白名单、禁挂路径判定 |
| 属性内存池 | `sidecar-runtime/dijun_prop_area.c`（561 行） | `PROP-ABI-VERIFY.md` | 共享属性区布局/构造器；munch 已按本机 bionic 复核 ABI 常量 |
| IPC 协议头 | `sidecar-runtime/include/dijun_sidecar_protocol.h` 等 | `viewport/munch_vp_proto.h` | 类型化 Unix 消息、DMA-BUF 附着、fence flag、消息定长与静态断言 |
| HAP 签名/直装 | `device-parts/control-center/pkg-direct-install/hap-signer/` | G5 HAP 工具链 | CMS/PKCS7、codesign block、sha256_p256、zip_inflate_hap、profile_gen；真机侧载 HAP 可整套离线复用 |
| BSP 配方样板 | `ref-paeonia/bsp/profiles/xiaomi/dijun/` | `profiles/xiaomi/munch/` | `device.yaml`/`board.conf`/HARDWARE.md/prop 三件套/fs 脚本/flasher/RELEASE-MANIFEST 结构对照 |
| Builder schema | `ref-paeonia/builder/schemas/device.schema.json` | `device.yaml` 校验 | 必填字段、枚举、版本槽位/内核/显示段 schema；munch 已过 schema 校验 |
| SELinux delta 模式 | `device-parts/control-center/selinux/*_delta.cil`、`configs/selinux/*` | `selinux/munch_sidecar.cil` | 增量 cil 域/标签声明 + verify 脚本；munch 走专属标签或对 system_data_root_file 放行两条路线 |

## 2. 思路可借，但需按 munch 重写（不可直接复制）

| 模块 | 上游路径 | 为什么不能直套 | munch 落点 |
| :--- | :--- | :--- | :--- |
| GPU 跳板/WSI 桥 | `hybris-bridge/src/{bridge,loader,router}/` | router/loader 主体是 **Mali/玄戒 O1** 路径；munch 是 Adreno 650 / Kona。可借鉴双实现探测、懒加载、dmabuf/sync_file/dma-heap WSI 封装、开源 Mesa（Turnip）回退路由的架构 | 路线 1 GPU 交宿主 EGL/GL 复用；hybris-bridge 作为宿主侧 GL 复用备选，不照搬 Mali 分支 |
| Musl↔Bionic ABI 垫片 | `hybris-bridge/src/bridge/dijun_bionic_libc_bridge.c`、`dijun_mali_bionic_shim.cpp` | 垫片按 O1 库与 Mali 接口写；OH 侧为 musl 系，符号/类型需按 OH NDK 头重做 | 侧载 OH 运行时后按其 libc 闭包再定垫片 |
| Sidecar 隔离命名空间 | `dijun_sidecar_init.c` | 上游隔的是 **Android Bionic 库**命名空间；munch 是在 Android 宿主上起 OH（musl 系）运行时，加载器/库路径/ABI 不同 | 借命名空间/守卫/挂载顺序，库加载段按 OH 重做 |
| 早期引导 / USB 守卫 | `early-bringup/stage1-init`、`usb-udc-guard` | 默认 UDC 名、misc 日志偏移为 O1 专属 | 6.6 备胎线 USB gadget（dwc3-qcom）未打通时，回看其 UDC 探测/回退思路 |
| 外设桥（音频/相机/传感器/触控/ NFC/BT/RIL/Type-C） | `ref-paeonia/bsp/common/*` | 均按对应芯片/料号；munch 料号（传感器 0x885a 等待终核）不同 | 后续外设阶段按 munch 节点/料号逐个对照接线 |

## 3. 明确不可套 / 上游不提供

- **aarch64 OH 运行时 donor 库**：开源 core 无二进制，须从 aarch64 整机/板卡镜像抽
  `/system/lib64`、`/system/lib64/ndk`、`/system/lib64/chipset-*`，`readelf -d` 核 NEEDED、
  `file` 确认 aarch64。
- **O1 专属硬件路径**：Mali G925、`smart_chg` 充电节点、玄戒 UFS by-name、TEE DRM 后端、
  O1 fstab/ld.config 示例，均与 Kona/Adreno 650 无关。
- **未在 O1 以外实测的模块**：bootanimation、hap-signer、hybris 跳板、sidecar 骨架、
  视口框架，移植到 munch 后须离线闸门 + 真机自测复验，不能假设开箱即通。

## 4. 与当前缺口的优先级对照

- **G4 真机对接（accept / SCM_RIGHTS / fence wait / PRIME 导入 / pageflip / uinput）**：
  优先回看 `dijun_anco_viewport_bridge.c` + `anco_vp_uinput_core.c` 的真机收发与事件顺序；
  离线自测目前只覆盖 socketpair 回环/状态机/协议校验。
- **G5 HAP 落地**：`hap-signer/` 整套签名/解包工具可直接作为离线工具复用；消费侧
  napi 继续对照 1056 行上游补 worker 与 BH reserve 布局。
- **Sidecar 引导/挂载**：对照 `dijun_sidecar_init.c` + `mounts.c` 补 munch init 的命名空间、
  只读守卫、属性池与 pidfile 流程；库加载段按 OH 重做。
- **Donor 阻塞**：上游开源帮不上；走 6.1 RK3588/RK3576 aarch64 板卡镜像线索，NDK 版本
  与 donor 运行时版本对齐。
