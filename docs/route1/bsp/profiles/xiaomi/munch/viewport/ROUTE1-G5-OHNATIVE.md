# ROUTE1-G5 — OH Native 子集 / HAP 工具链缺口审计与落地边界

> 状态：**离线审计中（阻塞项未解除）**。G4 宿主桥已剥离 OH 依赖（POSIX 定时器兜底），
> 本文件只盘点消费侧（sidecar / HAP 内的 napi 原生模块）还缺什么、从哪里取、风险在哪。
> 参照实现：`paeonia-core/android-container/runtime/src/viewport_hap/native/dijun_anco_viewport_napi.c`
> （dijun/XRING O1，6.18.67 内核，仅一台自测机型）。

## 1. 架构位置（R1 sidecar 模型）

```
┌────────────── Android 宿主（保留运行，持 GPU/EGL/gralloc/合成） ──────────────┐
│  munch_viewport_bridge.c  (G4 骨架, 零 OH 依赖)                              │
│    accept/present/touch/vsync 四线程 · 4 槽状态机 · ION/PRIME/KMS scan-out   │
└───────────────▲───────────────────────────────────────┬────────────────────┘
                │ viewport_consumer.sock  (wire msg 72B + SCM_RIGHTS dmabuf/fence)
                │ viewport_touch.sock      (touch frame 32B)
                │ vsync_phase.shm          (64B 相位)
┌──────────────┴───────────────────────────────────────┴────────────────────┐
│ sidecar / HAP 消费侧（G5 目标）                                              │
│  munch_viewport_napi.c  →  OHNativeWindow / BufferHandle / XComponent      │
└────────────────────────────────────────────────────────────────────────────┘
```

宿主侧不再 `dlopen` 任何 OH native 库；G5 范围被收窄到**消费侧**：把宿主推过来的
DMA-BUF 帧接进 OH 渲染窗口，把 OH 侧触摸事件回灌宿主桥。

## 2. 消费侧组件清单

| # | 组件 | 参照实现位置 | 本机状态 |
|---|------|--------------|----------|
| 5.1 | napi 原生模块（.so，`napi_module_register` 入口） | reference `dijun_anco_viewport_napi.c` | **未落地**；骨架 `tools/munch_viewport_napi.c`（host-test 路径可编译） |
| 5.2 | XComponent 生命周期 + 触摸/鼠标回调 | reference `xc_on_surface_created/changed/destroyed`、`DispatchTouchEvent/MouseEvent` | 阻塞于 OH 头文件与运行时库 |
| 5.3 | OHNativeWindow：RequestBuffer / FlushBuffer / AbortBuffer / GetBufferHandleFromNative | reference 355–405 行 | 阻塞 |
| 5.4 | 56B BufferHandle（`DJMD` modifier）零拷贝挂接 | proto `munch_ohos_buffer_handle_56b_t`（56B 静态断言已钉死） | 结构体契约已在 proto；填充逻辑阻塞 |
| 5.5 | VSync 相位对齐（读 `vsync_phase.shm` → `SET_DESIRED_PRESENT_TIMESTAMP`） | reference 366–370 行 | **SHM 接缝已落地**：宿主桥把 64B 相位区 mmap 到 `MUNCH_VSYNC_SHM_HOST_PATH`（MAP_SHARED，失败回退进程内嵌）；消费侧 `mv_shm_attach` 只读 mmap + magic 校验，connect 后挂载、disconnect detach；host-test 自测含跨 mmap 闭环（period_ns/seq 回读）。剩相位→`SET_DESIRED_PRESENT_TIMESTAMP` 的 OH 窗口调用待运行时到位 |
| 5.6 | HAP 包布局（AppScope / module.json5 / pack.info / ETS entry） | reference `device-parts/control-center/app/hap/` | **未落地**；ETS 层可后置，先打通原生 .so |
| 5.7 | HAP 签名（CMS/PKCS7 + codesign block） | reference `pkg-direct-install/hap-signer/`（C 实现，离线可复用） | 源码在参照仓；未移植 |
| 5.8 | sidecar 运行时 rootfs（OH 服务/库闭包） | 早期 `ohos-min/stage2` 仅 75 个 chipset 库；donor 目录已丢失；`ohos-min/ohos17..22.erofs` 6 个镜像（12.5M 各，magic 0xE0F5E1E2）**已解包审计**：持久卷内备好 erofs-utils 1.5（`toolchain/erofs-root/usr/bin`，glibc 2.35 兼容；1.9.4 需 GLIBC_2.38 不可用）+ lz4/zstd pylibs（`toolchain/pylibs`，PYTHONPATH 引入）；6 镜像全部 `fsck.erofs --extract` 到 `ohos-min/extract17..22`。**结论：6 镜像 lib64 各 87 个 .so，仅 base/IPC/DFX/param/security 子集（libbase/libutils/libipc_*/libhilog/libffrt/libsamgr/libsystemparam 等），零 graphic/viewport/napi/native_window/native_buffer/BufferHandle/vsync 库，全盘无 .h 头文件**；stage2 与 erofs 镜像均不含 §3.2 视口运行时 | **阻塞**：现有 donor 镜像不含视口闭包；需另取完整标准系统 donor（RK3568/Hi3516 根盘，从 `/system/lib64`、`/system/lib64/ndk`、`/system/lib64/chipset-*` 抽库）或直接装 OH NDK（6.0/API-20，勿与运行时版本错配）；拿到后 `readelf -d` 逐项核对 NEEDED |

## 3. 精确依赖矩阵（审计自 reference 头文件引用与调用点）

### 3.1 编译期头文件（OH NDK）

| 头文件 | 用到的 OH API（reference 调用点） |
|--------|----------------------------------|
| `ace/xcomponent/native_interface_xcomponent.h` | `OH_NativeXComponent_RegisterCallback`、`OH_NativeXComponent_RegisterMouseEventCallback`、`OH_NativeXComponent_GetXComponentSize`、`OH_NativeXComponent_GetTouchEvent`、`OH_NativeXComponent_GetMouseEvent`、`OH_NativeXComponent_*` 回调结构体 |
| `napi/native_api.h` | `napi_define_properties`、`napi_get_named_property`、`napi_unwrap`、`napi_module_register`、`napi_env/napi_value/napi_module` 类型 |
| `native_buffer/native_buffer.h` | `BufferHandle`、`NATIVEBUFFER_PIXEL_FMT_RGBA_8888` |
| `native_window/external_window.h` | `OHNativeWindow`、`OHNativeWindowBuffer`、`OH_NativeWindow_NativeObjectReference/Unreference`、`OH_NativeWindow_NativeWindowHandleOpt`（`SET_BUFFER_GEOMETRY`/`SET_FORMAT`/`SET_DESIRED_PRESENT_TIMESTAMP`）、`OH_NativeWindow_NativeWindowRequestBuffer`、`OH_NativeWindow_GetBufferHandleFromNative`、`OH_NativeWindow_NativeWindowFlushBuffer`、`OH_NativeWindow_NativeWindowAbortBuffer` |

### 3.2 运行时库（NDK arm64 桩库已备；实现版仍需 donor 根盘核对 SONAME/NEEDED）

> 下列库在 NDK sysroot `aarch64-linux-ohos/` 实测在位；**这些桩库无外部 NEEDED、SONAME 与文件名一致**，
> 只够编译/链接与符号校验，代码段为占位，真机加载必须换 donor 内实现版。拿到 donor rootfs 后用
> `readelf -d` 对 napi .so 的 NEEDED 逐项核对，未在 donor 出现的项不得臆造。

| 库（NDK SONAME） | 导出符号 | 用途 | NDK 在位 |
|---|---|---|---|
| `libace_napi.z.so` | — | napi 模块注册/属性定义 | ✅ |
| `libace_ndk.z.so` | 1016 | XComponent 回调分发（头 `native_interface_xcomponent.h`） | ✅ |
| `libnative_window.so` | 34 | OHNativeWindow / BufferHandle | ✅ |
| `libnative_buffer.so` | 15 | BufferHandle 像素格式枚举 | ✅ |
| `libnative_fence.so` | 6 | 帧 fence 等待 | ✅ |
| `libnative_window_manager.so` | — | 窗口管理器 | ✅ |
| `libnative_vsync.so` | — | 宿主侧已剥离；消费侧如仍需 `OH_NativeVSync` 才带（reference 用 SHM 相位，不强依赖） | ✅ |
| `libnative_drm.so` | — | native DRM 接口 | ✅ |
| `libnative_drawing.so` | — | 2D 绘制 | ✅ |
| `libohinput.so` | 145 | 输入/按键事件 | ✅（待用） |
| `libpasteboard.so` | — | 剪贴板（reference 有；首期可不接） | ✅（待用） |
| `libffrt.z.so` | 84 | 运行时任务队列 | ✅（待用） |
| `libEGL.so` / `libGLESv2.so`(675) / `libGLESv3.so` / `libvulkan.so` | 53/675/—/— | 图形 ES/Vulkan 接口（sidecar 内 GPU 走宿主桥时首期不直连） | ✅ |

当前 napi 骨架链接的 NEEDED 仅 `libace_napi.z.so`、`libace_ndk.z.so`、`libnative_window.so` + `libc.so`；
buffer/fence/input/clipboard 等在头文件层面引用，未进首期链接闭包。

**donor 实测（VYG-AL00，r45，详见 `../DONOR-CLOSURE-MANIFEST.md` 闭包基线）**：
- 4 入口库（ace_ndk/ace_napi/surface/native_vsync）一级 NEEDED 全部落在已抽 48 库集内（libc/libc++/clang_rt 豁免）。
- 桩库 `libmunch_viewport.z.so` 未定义 39：OH 池满足 36、C/pthread 3，疑似泄漏 **0**。
- ⚠ `libace_napi.z.so` 直接 NEEDED `libark_jsruntime.so`（E 组重运行时）；dlopen 级联会强制拉取。首版两条裁剪路线：薄桩绕开 napi 桥只走 surface/XComponent，或首版带 E 组运行时——待真机运行时验证。
- 二级/三级深链缺口（rs_base/skia/2d/image 下的 HDI/codec/dfx/分布式库）首版不直接加载，打包阶段按未定义符号二次裁剪。

### 3.3 本机契约（已在 proto 钉死，不需外部取）

- 帧：1080×2400，stride 4352，120Hz（`MUNCH_HOST_HW_VSYNC_NS = 8,333,333ns`），
  帧消息 `munch_vp_wire_msg_t`，触摸帧 `munch_vp_touch_frame_t` 32B，VSync SHM 64B。
- 格式：`MUNCH_DRM_FORMAT_ABGR8888 / XBGR8888`；跨格式映射到 OH `NATIVEBUFFER_PIXEL_FMT_*`。

## 4. 外部获取渠道（SDK 已下载落地；donor 运行时根盘仍缺）

### 4.1 OH SDK / NDK（头文件 + sysroot + 交叉工具链）—— 已就位

- **已下载并校验**：官方镜像仓 `https://repo.huaweicloud.com/openharmony/os/6.0-Release/ohos-sdk-windows_linux-public.tar.gz`（2.49GB，sha256 `a315834ac133625efc912bd078f3e2b2550868d04aef1b5aa4f9679c8b3c9d8e`，存持久卷 `build/dl/ohos-sdk-6.0.tar.gz`）。
- 解包 `linux/native-linux-x64-6.0.0.47-Beta1.zip`（829MB）到持久卷 **`/home/user/harmony-munch/ohos-sdk-6.0/native/`**；`oh-uni-package.json`：`version=6.0.0.47`、`releaseType=Beta1`、**`apiVersion=20`**，与本机目标 API-20 匹配。
- sysroot：`native/sysroot/usr/include/`（§3.1 四个头文件齐全：`ace/xcomponent/native_interface_xcomponent.h`、`napi/native_api.h`、`native_buffer/native_buffer.h`、`native_window/external_window.h`，另含 `native_window/buffer_handle.h`、`native_buffer/buffer_common.h`）；arm64 库 `native/sysroot/usr/lib/aarch64-linux-ohos/`（138 个 .so/.z.so）。
- 视口相关 arm64 运行时库已在 NDK 内：`libace_napi.z.so`、`libace_ndk.z.so`（XComponent 回调分发）、`libnative_window.so`、`libnative_window_manager.so`、`libnative_buffer.so`、`libnative_fence.so`、`libnative_vsync.so`、`libnative_drm.so`、`libnative_drawing.so`。
- 交叉工具链：`native/llvm/`（clang 工具链）；构建脚本 `native/build/cmake`。
- 注意：NDK 内库命名为 `.so`（native_window/buffer/fence/vsync）或 `.z.so`（ace 系）；sidecar 运行时带库时以 donor 根盘实际 SONAME 为准，`readelf -d` 核对 NEEDED。
- 备选渠道（备查）：GitHub `openharmony-rs/ohos-sdk` Releases；最新 v7.0 与 API-20 运行时错配，**不直接拉**。
- 落地位置（持久卷，禁 /tmp）：已按上式落地 `ohos-sdk-6.0/`；donor 运行时根盘另放 `ohos-min/`。

### 4.2 Donor 根文件系统（运行时 `.z.so` + OH 服务闭包）

- OpenHarmony 公开二进制发布站：`repo.huaweicloud.com/openharmony/os/6.0-Release/`。
  RK3568（dayu200）标准系统 ROM 为 `dayu200_standard_arm32_rom.tar.gz`（HEAD 实测 200、
  content-length 3,868,242,967 B ≈ 3.87GB，2025-09-06）；**文件名标注 arm32**，其 `/system/lib`
  为 32 位、`lib64` 可能稀疏或缺失，**不能直接作 aarch64 donor**。Hi3516 Linux 方案（hispark_taurus_Linux，
  353.5MB）同样偏 32 位，取用前先核对 `file` 架构。
- 待选 aarch64 标准系统供体：64 位开发板标准 ROM，或 dijun/XRING O1 这类 aarch64 整机系统分区；
  解压后从 `/system/lib64`、`/system/lib64/ndk`、`/system/lib64/chipset-*` 抽 §3.2 清单内库，
  每个库 `readelf -d` 核对 NEEDED 闭包，`file` 确认 `ELF 64-bit LSB aarch64`。
- **公开渠道实测结论（2026-12-23）**：6.0 Release 发布站目录实测仅含 `dayu200_standard_arm32*`、
  `hispark_pegasus`、`hispark_taurus_{Linux,LiteOS}`、源码 `code-v6.0-Release.tar.gz`（54.7GB）与 SDK；
  **无 aarch64 标准系统二进制镜像**。源码全量编译出 aarch64 根盘离线成本极高，首期不取。
- **版本切换复核（6.1 / 7.0，2026-12-23）**：
  - 6.1 Release（API 23，Public SDK 6.1.0.31）：官方站 `6.1-Release/` 标准 ROM 仍只有
    `dayu200_standard_arm32`（4.1G）+ `hispark_taurus_{Linux,LiteOS}` + pegasus，SDK
    `ohos-sdk-windows_linux-public.tar.gz`（2.3G）；**同样无 aarch64 标准系统镜像**。aarch64 板卡侧
    已有 RK3588（稳格 Stage-0，Linux 5.10.210 AArch64）、RK3576（米尔 MYD-LR3576，带桌面/SDK/镜像）
    适配案例，是后续 donor 线索。
  - 7.0 Release（API 26.0.0）：官方站 `7.0-Release/` 标准 ROM 为 `dayu200/dayu600_standard_arm32`
    + `hispark_taurus_{Linux,LiteOS}`，SDK 3.2/3.4G；**仍无 aarch64 标准系统镜像**，新增板卡为展锐 P7885。
  - **结论**：卡点不在版本号，而在"公开渠道拿不到 aarch64 标准系统 donor"——换 6.1/7.0 官方站同样只给
    arm32/3516 参考板。编译侧 NDK 可换，但 **NDK 版本必须与 donor 运行时版本对齐**（不可 6.0 NDK 链
    6.1/7.0 库，反之亦然），抽到哪版 donor 就配哪版 NDK，`readelf -d` 核对 NEEDED。
  - **选型建议**：6.1（API23）为中间档，已有 RK 系 aarch64 案例、API 跨度小，优先；7.0（API26）跨度
    最大、参考仓/桩段改动最多、aarch64 donor 生态更少，暂缓。当前桩段按 6.0/API20 NDK 头对齐，升版需
    逐点核对回调签名/类型变更并重跑闭包审计。
- 参照 dijun 部署方式：OH 运行时 `.z.so` 打包进 sidecar core erofs（`/vendor/etc/sidecar/sidecar_m4_unified.erofs`），
  随设备镜像构建；paeonia-core 仓库只含桥接源码/签名工具，不含这些二进制库。我们的对等物是构建
  `sidecar_munch_*.erofs`，库来源仍需一台 aarch64 OHOS 整机分区或自编译产物。
- 注意：公开 donor 的 libc 为 OHOS 自研（musl 系）；与本机 Android bionic 宿主并存时，
  sidecar 内库必须在自己的挂载命名空间内加载，不得混入宿主 lib 路径。
- NDK sysroot 内的 `libxxx.z.so` 是**接口桩库**（无外部 NEEDED、符号表导出齐全），只够编译/链接；
  真机加载仍需 donor 内的实现版 `.z.so`。
- **公开渠道第二轮复核（2026-12-23）**：
  - GitHub 仓搜索 `openharmony arm64 rootfs/system image aarch64` 0 命中；无公开 aarch64 OHOS
    系统分区/rootfs 仓可直接抽库。
  - `PaeoniaOS-Devices/xiaomi-xring-o1-bsp` 设备仓在 GitHub 未公开（搜索 dijun/xring/O1 bsp
    无对应仓），其芯片专属 BSP/prop/TEE 后端不在公开 core 内。
  - 板卡镜像（米尔 MYD-LR3576 RK3576 OH 6.1、稳格 RK3588 Stage-0）官网均为"联系销售/官网
    索取"，无公开直链；到手后从 `/system/lib64`、`/system/lib64/ndk`、`/system/lib64/chipset-*`
    抽库，`readelf -d` 核 NEEDED、`file` 确认 aarch64。
  - 其他可行 donor 方向：借一台已跑纯血鸿蒙（HarmonyOS NEXT / OHOS 标准系统）的 aarch64 设备，
    抽取其 `/system` 分区；或全量源码自编译 aarch64 根盘（离线成本极高，首期不取）。

### 4.3 可离线复用的参照件（已在持久卷）

- `paeonia-core/device-parts/control-center/app/hap/` — HAP 资源/ET S 入口骨架模板。
- `paeonia-core/device-parts/control-center/pkg-direct-install/hap-signer/` —
  CMS/PKCS7 签名、codesign block 生成 C 代码，HAP 打包阶段可直接移植编译。

## 5. ABI / 兼容风险（上机前必须复核）

1. **架构**：munch = aarch64（SM8250-AC / 骁龙 870）。OH NDK 与 donor 库须为 `arm64-v8a`。
2. **libc 边界**：宿主 bionic、sidecar OHOS libc；原生 .so 只允许链接 OH 侧库，禁止反向依赖
   宿主 bionic 符号（参照 `check_closure.py` 闭包审计思路移植到 OH 侧）。
3. **安全扩展**：reference 头部标注 PAC+BTI 门槛（PAC_PLT=0、autia1716=0、emutls=0）；
   本机内核 4.19 对 PAC/BTI 的支持需在真机探针复核，编译选项先按无 PAC/BTI 收敛。
4. **API level 错配**：NDK 头文件版本与 donor 运行时库版本不一致是头号失败源；
   头文件 API 级别必须 ≤ donor 运行时级别。
5. **GPU/合成归属**：R1 模型下 OH 侧不直接持有 EGL/kgsl；帧经宿主桥合成后扫描输出，
   消费侧只做 NativeWindow 缓冲挂接，不做 GL 渲染（GL 渲染留待后续阶段）。

## 6. 落地顺序（离线可做 → 阻塞解除后）

### 6.1 离线（当前可推进）

- [x] 消费侧协议消费骨架 `tools/munch_viewport_napi.c`：host-test 路径（`MUNCH_HOST_VIEW_TEST`）
      纯 POSIX，与桥核心在 socketpair 上端到端走通 hello/alloc/queue/release/touch 校验
- [x] 骨架纳入 `build-bsp-tools.sh` 闸门编译 + qemu 冒烟（16 项 0 失败）
- [x] 按 reference `app/hap/` 镜像起草 munch HAP 资源目录占位（`profiles/xiaomi/munch/hap/`：
      app.json5 / module.json5 / pack.info / EntryAbility / Index XComponent 页面）
- [x] 审计 hap-signer：4856 行，自包含 POSIX（自带 sha256/p256，无 OpenSSL 依赖）；
      待参数化项：证书目录、developer-id、issuer（dijun 专属串）；移植列入阻塞解除后
- [x] erofs 解包器入持久卷：erofs-utils 1.5（`toolchain/erofs-root`）、lz4/zstd pylibs（`toolchain/pylibs`）；6 个现存 donor 镜像已解包并审计，确认不含视口库（见 5.8）
- [x] OH NDK 6.0.0.47 Beta1 / API-20 下载落地持久卷（§4.1）；aarch64-ohos clang 15 对四个视口头文件编译-only 探针通过（产物 aarch64 ELF relocatable）；注意 NDK 回调字段名 `DispatchTouchEvent`（dijun reference 写作 `OnDispatchTouchEvent`，移植时以 NDK 头为准）；`tools/munch_viewport_napi.c` 的 `__OHOS__` 桩段已用同一 NDK sysroot 编译-only 通过（仅未使用函数/宏符号比较告警，无错误），回调类型名与 NDK 头对齐为 `OH_NativeXComponent_MouseEvent_Callback`
- [x] OH 桩段接通骨架：XComponent surface 创建/变更/销毁回调保存 `OHNativeWindow`；`DispatchTouchEvent` 经 `OH_NativeXComponent_GetTouchEvent` 解析多点 → `munch_vp_touch_frame_t` Q16 坐标/压力回灌 touch_fd；`mv_ohos_present()` 帧泵骨架（RequestBuffer → GetBufferHandleFromNative → fd 附着 → FlushBuffer/AbortBuffer，BH56 DJMD reserve 留 donor RenderService 核对后补）；`napi_module` + `InitModule` 注册 connect/disconnect/status 三个方法并 unwrap XComponent 挂回调。未定义符号全部落位：XComponent 三函数在 `libace_ndk.z.so`，napi 七函数在 `libace_napi.z.so`，窗口五函数在 `libnative_window.so`，pthread 在 OH libc/libpthread
- [x] 消费侧帧回路已接通：`connectViewport` 解析 vp/touch 两条 socket 路径并 `mv_connect_unix` 建连；连接成功后 `pthread_create` 起 detached worker，阻塞读 consumer 帧包（含 SCM_RIGHTS 传 fd）→ 校验 → `mv_ohos_present` 上屏；disconnect 关闭 fds 使 worker 自然退出。OH 段 NDK 编译-only 仅剩一条 CMSG 宏符号比较告警，无未使用函数
- [x] 共享库链接核对：NDK clang `-shared` 以全路径链 `libace_napi.z.so`/`libace_ndk.z.so`/`libnative_window.so` 产出 aarch64 OHOS .so，NEEDED 闭包仅这三个 + `libc.so`；OH 侧未定义符号（napi 八、XComponent 三、窗口五、pthread）均可在上述库/libc 解析。注意 NDK 库无 `.so` 软链（直接 `libxxx.z.so` 命名），链接需传全路径，`-lace_napi` 找不到库。链接命令见 G5 备查命令
- [x] OH 闭包审计脚本 `tools/check_oh_closure.py`：提取 .so 未定义符号，比对 NDK sysroot 全库导出池 + C/pthread 基础符号集合，标记疑似 bionic/宿主泄漏；纳入闸门第 7 步（NDK 在位自动链接 + 审计）。实测 36 未定义：33 OH 库满足、3 pthread/基础、**0 泄漏**
- [x] VSync 相位 SHM 跨进程接缝：宿主桥 `host_shm_init` 把 64B 相位区 mmap 到 `vsync_phase.shm`（MAP_SHARED，建目录/打开/截断/映射失败回退进程内嵌）；消费侧 `mv_shm_attach` 只读 mmap + magic 校验、connect 挂载/disconnect detach；host-test 自测新增跨 mmap 闭环（period_ns/seq 回读），napi 自测 16→22 项 0 失败。OH 闭包未定义 39：36 OH 库满足、3 C/pthread 基础、**0 泄漏**
- [x] 消费侧控制口接入（r63）：`connectViewport` 增第三参数 `control_sock`，连 `viewport.sock` 后 HELLO 报到 → ALLOC_SLOT → 收 `ALLOC_SLOT_RESP` 解析槽号/flags 低 16 位 status/`frame_seq` 回显；disconnect 前回 RELEASE_SLOT。新增 `mv_ctrl_send()`/`mv_ctrl_alloc_slot()`，字段与桥侧 `send_alloc_resp()` 对齐（72B wire 不变）。host-test 自测新增控制口 socketpair 闭环：成功分支 slot0/status0/seq7，失败分支 status=2 返回 -2；napi 自测 22→29 项 0 失败。OH 闭包未定义 39：36 OH 库满足、3 C/pthread 基础、**0 泄漏**
- [ ] 原生 .so 在 OH NDK 下 aarch64 链接干净（真机 sidecar 内加载），无 bionic 宿主符号泄漏（阻塞解除后）

### 6.2 阻塞解除后（SDK 已就位；仍缺完整标准系统 donor 根盘核对 NEEDED 闭包）

- [x] API-20 匹配 SDK 已下载落地持久卷（§4.1）；host-test 兜底路径保留作离线自测，`__OHOS__` 路径走真实 NDK 头
- [ ] 从 donor 抽取 §3.2 运行时库，`readelf -d` 核对 NEEDED 闭包
- [ ] 消费侧 `__OHOS__` 路径接通 OHNativeWindow/XComponent，真机 root 下挂测
- [ ] HAP 打包/签名链路跑通，sidecar 内自加载原生 .so

## 7. 验收闸门（G5 完成定义）

1. 原生 .so 在 OH NDK 下 aarch64 编译干净，无 bionic 宿主符号泄漏；
2. donor 运行时库 NEEDED 闭包逐项可满足，无缺失库；
3. 真机上 napi 模块被 sidecar 加载，XComponent 表面创建，宿主桥帧经 NativeWindow 零拷贝挂接；
4. 触摸事件 OH→宿主桥回灌闭环；VSync 相位与宿主 120Hz 对齐；
5. HAP 可签名、可被 direct-install 链路识别。

## 8. 备查命令（NDK 在持久卷，离线可跑）

```bash
CL=/home/user/harmony-munch/ohos-sdk-6.0/native/llvm/bin/aarch64-unknown-linux-ohos-clang
SYS=/home/user/harmony-munch/ohos-sdk-6.0/native/sysroot
L=$SYS/usr/lib/aarch64-linux-ohos
# 编译-only（消费侧 napi 桩段）
$CL --sysroot $SYS -I<viewport目录> -D__OHOS__ -fPIC \
  -c tools/munch_viewport_napi.c -o /tmp/napi.o -Wall -Wextra
# 链接共享库（NDK 库无 .so 软链，须传全路径）
$CL --sysroot $SYS -shared -fPIC -o /tmp/libmunch_viewport.z.so /tmp/napi.o \
  $L/libace_napi.z.so $L/libace_ndk.z.so $L/libnative_window.so
```

host-test 路径（闸门内）走既有 aarch64 gcc 静态编译，`-DMUNCH_HOST_VIEW_TEST`，不经过 OH NDK。

## 9. 宿主 Surface 获取路径选型（2026-12-23，真机 SDK37 arm64）

### 9.1 约束事实（真机库已拉持久卷 `donor-hmos/android-libs/`）

- `libnativewindow.so`：仅暴露 `ANativeWindow_*` 消费面（dequeue/queueBuffer/lock/unlockAndPost/setBuffersGeometry/setUsage…），**无 SurfaceControl/SurfaceTexture 建层 C API**。
- `libgui.so`：`SurfaceComposerClient::createSurface` / `Surface` / `SurfaceControl` 全为 C++ mangled 符号，无 C 导出；`libandroid.so` 建 Surface 入口是 JNI（`android_view_Surface_getNativeWindow(JNIEnv*, jobject)`）。
- `libbinder_ndk.so` 在（C 接口 binder），但建层封装不在 NDK 面。
- 结论：**纯 C native 进程无法自建图层**；要拿到合法 ANativeWindow，只能经 JNI（应用进程）或 libgui C++ 两条路之一。

### 9.2 候选路径

| 路径 | 形态 | 优点 | 成本/风险 |
|---|---|---|---|
| 甲：APK 壳进程 | 最小 APK（透明 Activity + SurfaceView/TextureView），framework 建 Surface，JNI 取 ANativeWindow 直给同进程 sidecar `.so` | Surface 归属合法、NDK 消费面直接可用、不碰 libgui C++ ABI；贴合 Android 模型 | 需 APK 构建链（SDK platform + build-tools aapt2/d8/apksigner 或手工拼 dex）；现有独立 C 二进制需改 `.so` 被 ART 加载 |
| 乙：native C++ helper | bionic NDK 编 C++ 小进程，`SurfaceComposerClient::createSurface` → `Surface` → `getNativeWindow`，ANativeWindow 经 parcel/socket 传给独立 C sidecar | sidecar 保持独立二进制，不改 ART 加载形态 | 需下载 Android NDK（r27c 约 663MB，SDK37 对齐）；对齐 libgui C++ ABI（`sp<>`/`String8`/`LayerMetadata`）；libgui 内部 ABI 版本耦合风险高 |

### 9.3 倾向与下一步

- 暂不在两条路径间硬拍板；先做不依赖建层的准备：把现有 napi/桩的 `OH_NativeWindow` 调用面（RequestBuffer/FlushBuffer/GetBufferHandle/AbortBuffer）对齐到 `ANativeWindow_dequeueBuffer/queueBuffer/lock/unlockAndPost` 语义，产出一份桥接映射表。
- 最小上屏验证顺序：① 拿到任意合法宿主 Surface；② C 侧经 NDK 面 dequeue 一帧纯色、填色、queueBuffer，确认宿主 composer 合成出屏；③ 再接 OH 渲染源。
- 前置待核查：vm 能否离线拉取 Android SDK platform/build-tools（路径甲）或 NDK r27c（路径乙），工具链落持久卷，禁 /tmp。

### 9.4 OH_NativeWindow ↔ ANativeWindow NDK 面映射表（真机 libnativewindow SDK37）

| OH 桩调用（native_window.h） | Android NDK 对应（ANativeWindow_*） | 语义/差异 |
|---|---|---|
| `OH_NativeWindow_NativeObjectReference(win)` | `ANativeWindow_acquire(win)` | 增引用计数 |
| `OH_NativeWindow_NativeObjectUnreference(win)` | `ANativeWindow_release(win)` | 减引用；为 0 释放 |
| `OH_NativeWindow_NativeWindowRequestBuffer(win,&buf,&fence)` | `ANativeWindow_dequeueBuffer(win,&buf,&fence)` | 取空闲缓冲；fence 出参 |
| `OH_NativeWindow_GetBufferHandleFromNative(nw)` | 无直连；`ANativeWindowBuffer_getHardwareBuffer` → `AHardwareBuffer` | OH `BufferHandle{fd,width,stride,height,format}` 改从 AHardwareBuffer 取（`AHardwareBuffer_lock`/planes） |
| `OH_NativeWindow_NativeWindowFlushBuffer(win,nw,fence,reg)` | `ANativeWindow_queueBuffer(win,nw,fence)` | 提交；OH 的 dirty region `reg` 在 Android 由 setBuffersGeometry/transform 与 BufferQueue 承担 |
| `OH_NativeWindow_NativeWindowAbortBuffer(win,nw)` | `ANativeWindow_cancelBuffer(win,nw,fence)` | 退回未用缓冲 |
| `OH_NativeWindow_NativeWindowHandleOpt(win,code,...)` | 拆为 `setBuffersGeometry/Format/Dimensions/Usage/BufferCount/DataSpace` 等具名 setter | OH 单函多 code，Android 一参一函 |
| 填色/写像素 | `dequeueBuffer` → `AHardwareBuffer_lock`(或 `ANativeWindow_lock`) 填 → `queueBuffer` | 老路径 `unlockAndPost`；新路径 lock/unlock 经 AHB |

**已在真机库确认存在的消费面**：acquire/release、dequeueBuffer/queueBuffer/cancelBuffer、lock/unlockAndPost、query/queryf、setBuffers{Geometry,Dimensions,Format,Usage,BufferCount,DataSpace}、setBuffersTimestamp/Transform、get{Width,Height,Format,DataSpace}、writeToParcel/readFromParcel、AHardwareBuffer 全套 lock/unlock/lockPlanes/lockAndGetInfo/acquire/release。

**未在 libnativewindow 找到**：建层（SurfaceControl/SurfaceComposerClient）C 接口——维持 9.1 结论，须经 JNI 或 libgui C++。

### 9.5 真机 libgui C 导出复核（r55）

- 非 mangled FUNC 导出仅 libc / liblog / atrace / systemTime 等基础项；**无任何 C 语言建层封装**。
- `SurfaceComposerClient`（`createSurface`/`Transaction`/`getDisplayState`…）全部为 C++ mangled `_ZN7android...` 符号；`Surface`/`SurfaceControl` 同为 mangled。
- 本机库内**未找到** `ASurfaceControl` / `ASurfaceTransaction` 这套 NDK C 封装；即纯 C native 进程无法经官方 NDK 面建层，维持 9.1 结论。
- 路径乙若落地：须用 bionic NDK 编 C++，按 mangled 签名对接 `SurfaceComposerClient::createSurface` → `Surface` → `getNativeWindow`；`sp<>`/`String8`/`LayerMetadata` 走 libc++ 与 libgui ABI，版本耦合 SDK37。

### 9.6 G5 宿主窗口适配拆解（首期精简版，不搬 paeonia 全套 hybris wsi）

**数据流（定型）**：
1. 宿主应用进程建 Surface（甲 JNI / 乙 libgui C++），拿到 `ANativeWindow*`；
2. wrap 层把 `ANativeWindow*` 包装成 sidecar 内的 OHNativeWindow 句柄（精简伪结构，非 donor 原生布局）；
3. XComponent 回调 `OnSurfaceCreated` 注入该句柄；帧泵 `RequestBuffer→填色→FlushBuffer` 经 wrap 转发 `dequeueBuffer→AHardwareBuffer_lock→queueBuffer`；
4. 触摸由 XComponent 回调采集，回灌桥 consumer/touch 口。

**与 paeonia wsi 的取舍**：`dijun_ohos_wsi_bridge.c`（2578 行）含 Mali/DPU AFBC modifier 校验、native_handle 导入导出、AIMapper v5/Gralloc4 shim，重依赖其 bionic hybris 命名空间；首期不搬。只实现窗口/缓冲转发最小面：acquire/release、dequeue/queue/cancel、几何与格式 setter、BufferHandle 经 AHB 取 fd/stride/width/height。

**待 NDK/工具链到位后联调**：① 构造合法宿主 Surface；② wrap 层 dequeue 一帧纯色、queueBuffer 上屏；③ 对齐 OH 帧泵 fence 所有权（FlushBuffer 接管 acquire fence）；④ VSync 相位接 `SET_DESIRED_PRESENT_TIMESTAMP`（运行时到位再做）。

### 9.7 宿主壳骨架落地（r56，路径甲离线）

新增 `profiles/xiaomi/munch/shell/` 与 `tools/munch_nw_bridge.{c,h}`：
- **native 桥 `libmunch_nw.so`**（NDK r27c，aarch64 shared）：接管 ANativeWindow（acquire/release）、几何查询；**纯色帧走 EGL**（`eglCreateWindowSurface`→`glClearColor`/`glClear`→`eglSwapBuffers`，buffer 尺寸由 SurfaceFlinger/gralloc 管理，native 不按高度自行写像素）。早期 legacy `ANativeWindow_lock`/`unlockAndPost` CPU 填帧在 munch HyperOS 几何失真（半高 dmabuf）越界 SIGSEGV，已弃用（见 9.10 旁注与真机 tombstone 29/30/31 现场）。JNI 导出 `nativeAttach/nativeDetach/nativeRenderSolid/nativeIsAttached`，`JNI_OnLoad` 注册到 `com/munch/ohos/NwBridge`。NEEDED：libnativewindow/libandroid/liblog/libEGL/libGLESv2/libdl/libc，无 bionic 宿主泄漏。
- **Java 对接**：`NwBridge.java`（loadLibrary("munch_nw") + native 声明）、`MainActivity.java`（全屏 SurfaceView，surfaceCreated→attach→renderSolid，surfaceDestroyed→detach）。
- **打包脚本** `build-shell-apk.sh`：aapt2 link + javac + d8 + 并入 dex/lib + 对齐签名；build-tools/android.jar 未就位时 skip 不报错。
- **待 build-tools 落持久卷后**：编出最小壳 APK → 真机安装启动 → 屏摄确认纯色帧经宿主 composer 合成；再接 OH 帧泵与触摸回灌。
- 编译入口已并入 `build-bsp-tools.sh`（[7b/9] 段，NDK 在位才编）。

### 9.8 NDK 图形/窗口子集 donor 闭包与符号覆盖（r59）

donor VYG-AL00（HarmonyOS 7.0.0.130，runtime API≥23，工程 NDK API20）审计库收敛：merged 414（基线 48 + extra 365 aarch64 ELF），`donor_closure_scan.py` 复核 **0 未抽 SONAME**，extra 目录 0 非 ELF 文本。

**补抽的 NDK 封装/对齐库**（system.img，regular ELF）：
| NDK 桩 | donor 实现 | 桩 FUNC | 真机 FUNC | 桩有真机缺 |
|---|---|---|---|---|
| libnative_drm.so | libnative_drm.so | 36 | 212 | 0 |
| libnative_window_manager.so | libnative_window_manager.so | 54 | 207 | 0 |
| libnative_color_space_manager.so | libnative_color_space_manager.so | 9 | 17 | 0 |
| libnative_window.so | libsurface.z.so（基线） | 35 | 1033 | 0 |
| libnative_buffer.so | libsurface.z.so（基线） | 16 | 1033 | 0 |
| libnative_fence.so | libsync_fence.z.so | 7 | 133 | 0 |
| libnative_vsync.so | libnative_vsync.so（基线） | — | — | 已闭包 |
| libnative_drawing.so | libnative_drawing_ndk.z.so（基线） | — | — | 已闭包 |
| libEGL.so / libGLESv3.so / libvulkan.so | 基线 | — | — | 已闭包 |

结论：图形/窗口面的 OH NDK C 桩导出符号在 donor 真机实现中**全部覆盖（0 缺失）**，真机导出为超集（含内部实现符号）。G5 运行时经 NDK 链接期可直接用桩符号，运行期由 donor 实现解析；软链别名（window/buffer→surface.z.so、fence→sync_fence.z.so）已落实目标库。

**遗留**：① libnative_drawing 桩名与真机 `libnative_drawing_ndk.z.so` 别名映射需在 BSP 链接/ld 配置里登记；② 运行期 fence 所有权（FlushBuffer 接管 acquire fence）随帧泵对接再验；③ 16KB 几何对齐待上 16K 页内核前处理（当前 4K 宿主不阻断）。

### 9.9 视口桥 ALLOC_SLOT 请求-响应回传（r61，离线）

此前桥 `handle_frame` 处理 ALLOC_SLOT 只判槽位分配成败，未把分到的 `slot_id` 回传消费侧；
reader 线程单向收帧，无 RESP 回包。补强（协议向后兼容，72B wire 结构与静态断言不变）：
- proto 新增 `MUNCH_VP_MSG_ALLOC_SLOT_RESP=8`：RESP 复用 72B wire msg，`slot_id`=槽号，
  `flags` 低 16 位=status（0 OK，负 errno 取绝对值），`frame_seq` 回显请求 seq。
- 桥 `handle_frame` 加 `conn_fd` 形参：ALLOC 成功回写 RESP（槽号/status），失败回写 -2 无空闲；
  离线自测直调（`conn_fd<0`）跳过写回。返回值改为槽号(>=0)/负 errno。
- 自测闭环：bridge 直调 6 checks、socketpair 回环 10 checks（含 RESP 槽号/状态回读 2 条），
  其余 napi/probe/selftest 全 PASS，0 失败。

**遗留**：消费侧 napi 控制口协议层已落地（r63：HELLO/ALLOC→RESP 取 `slot_id` 解析闭环）；
真机运行时到位后，按分配槽号 QUEUE_FRAME，接真实 bridge 控制口与帧泵。

### 9.10 BufferHandle ABI 偏移核对（r63 初判，r66 反汇编实证修正）

对照 NDK API20 头 `native_window/buffer_handle.h` 与 donor `libbuffer_handle.z.so`
（VYG-AL00 / HarmonyOS 7.0.0.130，API≥23）反汇编：`AllocateBufferHandle`@0x22b8、
`WriteBufferHandle`@0x24d8、`ReadBufferHandle`@0x26cc（aarch64-linux-gnu-objdump）。

**donor 真机运行时实测布局（56B 头部，无 `key` 字段）**：

| 偏移 | 字段 | 类型 | 反汇编证据 |
|---|---|---|---|
| 0x00 | fd | i32 | Allocate `str w8(-1),[x19]`；Write `[x19]` WriteBool+WriteFileDescriptor |
| 0x04 | width | i32 | Write `[x19,#4]` WriteInt32 |
| 0x08 | stride | i32 | Write `[x19,#8]` |
| 0x0c | height | i32 | Write `[x19,#12]` |
| 0x10 | size | i32 | Write `[x19,#16]` |
| 0x14 | format | i32 | Write `[x19,#20]` |
| 0x18 | usage | u64 | Write `[x19,#24]` WriteInt64 |
| 0x20 | virAddr | ptr | 不序列化（Parcel 跳过） |
| 0x28 | phyAddr | u64 | Write `[x19,#40]` WriteUint64 |
| 0x30 | reserveFds | u32 | Allocate `stp w21,w20,[x19,#48]`；Write 计数 `[x19,#48]` |
| 0x34 | reserveInts | u32 | Allocate 同 stp 高位；Write 计数 `[x19,#52]` |
| 0x38 | reserve[] | i32[] | Allocate malloc=(fds+ints)*4+**0x38**；Write reserveFds 数组 `x19+0x38` lsl2 |

**关键实证**：`AllocateBufferHandle` 分配大小 = (reserveFds+reserveInts)*4 + **0x38**，
即头部固定 56B、柔性数组从 0x38 起；头部无独立 `key` 字段。

**与 NDK 头的差异（版本差，非 proto 错）**：NDK API20 头 `buffer_handle.h` 在 virAddr 之后
含 `int32_t key`(0x28)，phyAddr 被挤到 0x30（0x2c 填充），头部 64B；donor HarmonyOS 7
运行时已无 `key`，phyAddr@0x28、reserve 计数前移到 0x30/0x34。字段序不同，对接时**以 donor
真机反汇编为准**，不照 NDK 头重排。

**proto 对齐结论**：`munch_ohos_buffer_handle_56b_t`（56B）偏移断言 virAddr@0x20、
phyAddr@0x28、reserveFds@0x30、reserveInts@0x34，与 donor 实测一致，**无需按 NDK 64B 重定**。
首期帧泵只附着 `bh->fd`(0x00，三方一致)；后续接 donor RenderService 缓冲时，phyAddr/reserve
字段按上述 56B 偏移读写。

> 修正注记：r63 初版曾按 NDK 头误判"proto 缺 `key`、须补字段并重排 64B"；r66 对 donor 真机库
> 反汇编实证后纠正——proto 56B 布局本就对齐当前 donor 运行时，`key` 仅存在于 NDK 头另一版本。
