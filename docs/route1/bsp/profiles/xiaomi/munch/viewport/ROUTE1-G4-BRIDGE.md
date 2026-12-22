# G4 视口桥落地设计 — munch 宿主侧 viewport bridge（路线 1 sidecar）

> 状态：**离线骨架设计 + 桥核心已落地**。协议契约见 `munch_vp_proto.h`；已验证的真机
> DRM scan-out 通路在 hybris `munch_drm_present.c`（drm8 上机 PASS：ION dma-buf→PRIME→
> ADDFB2→SETCRTC→PAGE_FLIP→WAIT_VBLANK，屏上七彩色带+顶部渐变）。
> 本文把参照 dijun 视口桥职责裁剪到 munch 宿主侧可落地的最小闭环，标注哪些离线可编、哪些必须上机。

## 1. 职责划分（R1 sidecar 模型）

- **宿主（Android 侧，本桥运行域）**：持有 DRM master、EGL/gralloc、KGSL；接收 sidecar 经
  `viewport.sock` 发来的帧 dmabuf + acquire_fence，完成 PRIME 导入、pageflip、VSync 相位发布；
  触摸回灌经 `/dev/uinput`。VSync 相位由纯 POSIX 定时器（或 DRM vblank）兜底发布，host 桥不 `dlopen` OH native 库。
- **sidecar（OH 运行时）**：合成 OH 画面进 4 槽之一，封 56B BufferHandle(`DJMD`) 与 72B
  `munch_vp_wire_msg_t`，SCM_RIGHTS 传 fd；订阅 VSync SHM 相位；触摸事件经 `viewport_touch.sock` 上行。
- **不复用**：裸 PID1 直开 kgsl + 厂商 EGL 那条线（五轮真机判死，见 STATUS S.17）。GPU 上电/EGL 全在宿主完成。

## 2. 进程/线程模型（宿主桥 `munch_viewport_bridge`）

| 线程 | 职责 | 阻塞点 |
|---|---|---|
| main / setup | 开 `/dev/dri/card0`、`mp_pick_target`、`mp_load_mode`；建 `ipc_run` 目录与 socket；VSync SHM 初始化 | 一次性 |
| accept 线程 | `viewport.sock` `accept` 连接，每条连接挂读帧协程/线程 | `accept(2)` |
| 帧接收工作池（≥2） | `recvmsg` 收 72B 帧头 + SCM_RIGHTS fd；校验 magic/尺寸/维度；槽位登记 | `recvmsg` |
| present 线程（单条，串行 flip） | fence wait（`MUNCH_VP_FENCE_MAX_WAIT_MS=2000`）→ `mp_import`（缓存 fb）→ `mp_pageflip` → `mp_wait_flip`；更新 VSync SHM `host_publish_cnt`/`hw_vsync_ts_ns` | WAIT_VBLANK |
| touch 读线程 | `viewport_touch.sock` 收 32B `munch_vp_touch_frame_t`，映射到 uinput 事件注入 | `recvmsg` |
| vsync 线程 | 纯 POSIX 120Hz 定时器发布 SHM 相位（真机可换 DRM vblank wait） | `clock_nanosleep` |

> 单 present 线程保证 flip 顺序与 OH 提交顺序一致；工作池只做解析/入队，不直接碰 DRM。

## 3. 帧槽位生命周期（4 槽，`MUNCH_VP_MAX_SLOTS=4`）

状态机：`FREE → QUEUED → PRESENTED → RELEASED → FREE`。

1. `MUNCH_VP_MSG_HELLO`：sidecar 报到，协商面板宽高/stride/format（契约默认 1080×2400 / 4352 / ABGR8888 LINEAR）。
2. `MUNCH_VP_MSG_ALLOC_SLOT`：桥返回空闲 slot_id（round-robin 或 LRU）；槽位绑定 dmabuf fd + 尺寸 + format + modifier。
3. `MUNCH_VP_MSG_QUEUE_FRAME`：帧入队；`flags & HAS_FENCE_FD` 时先等 acquire fence 再导入。
4. present 线程 flip 成功后置 `PRESENTED`，回 `MUNCH_VP_MSG_FRAME_READY`（seq 回填）。
5. `MUNCH_VP_MSG_RELEASE_SLOT`：sidecar 释放上一帧；槽位回 `FREE`，关闭旧 dmabuf fd。
6. `MUNCH_VP_MSG_QUERY_STATS`：返回在队/已呈现/丢弃计数与当前模式。

校验纪律（沿用 drm8 教训）：
- 宽高必须等于面板实测值；stride 按 64B 对齐（4352）；`pitch = stride_px * 4` 传 ADDFB2，不能传像素 stride。
- modifier 首期只接受 `MUNCH_DRM_MOD_LINEAR`；AFBC 槽位须先按本机 DPU/gralloc 白名单复核（离线 TBD）。
- 无 `/dev/dma_heap`：帧分配先走 `/dev/ion`，memfd 兜底；导入路径与 drm8 一致。

## 4. 复用已验证的 DRM 层（hybris `munch_drm_present.c`）

宿主桥直接复用以下函数，不重写 ioctl 序列（结构体宽度已静态断言钉死）：

| 桥步骤 | 复用 | 备注 |
|---|---|---|
| 打开卡 / 取资源 | `mp_open` | SET_MASTER 失败不致命 |
| 选主屏 connector | `mp_pick_target` | 优先 DSI（手机主屏） |
| 定模式/分辨率 | `mp_load_mode` / `mp_query_mode` | 避免照 max_width 申请大缓冲 |
| dmabuf → fb | `mp_import` | PRIME_FD_TO_HANDLE + ADDFB2（退路 ADDFB） |
| 上屏 | `mp_pageflip` + `mp_wait_flip` | 同步等 vblank，与 drm8 一致 |
| 绑模式 | `mp_set_mode` | 4.19 老布局 / 5.7+ 新布局双试 |

> 移植注意：`munch_drm_present.c/.h` 当前在 hybris 构建目录；接入 bsp 桥时把头文件路径纳入
> `build-bsp-tools.sh` 的 include 列表，或把该层复制进 `tools/` 保持 bsp 闸门自包含。

## 5. VSync 相位（`vsync_phase.shm`，64B 对齐）

- 宿主 present 线程每 flip 成功一次：`atomic` 写 `hw_vsync_ts_ns`、`host_publish_cnt++`、`seq` 奇偶翻写。
- 周期 `period_ns = MUNCH_HOST_HW_VSYNC_NS = 8,333,333`（120Hz）；sidecar 读相位调度合成，不反向控制宿主。
- SHM 落点 `MUNCH_VSYNC_SHM_HOST_PATH`；初始化在 main 阶段，magic `AVSY` 校验。
- 定时器线程独立维持 120Hz 节拍；host 侧不依赖 `libnative_vsync.z.so`。

## 6. 触摸回灌路径

- sidecar 上行 `munch_vp_touch_frame_t`（32B，魔数 `ATCH`）：action / pointer_id / x,y Q16 / pressure / ts。
- 宿主桥映射为 uinput `ABS_MT_SLOT/TRACKING_ID/POSITION_X/Y` + 抬起/落下；设备节点 `/dev/uinput`
  （`uhid_device`，10,223，0660）。坐标按面板 1080×2400 与挖孔/圆角 inset 换算，不做缩放裁剪之外的 UI 逻辑。

## 7. 离线可做 vs 必须上机

| 项 | 离线（qemu/交叉编译） | 上机（真机 root/宿主 shell） |
|---|---|---|
| 协议编解码、槽位状态机、seq/校验逻辑 | ✅ 可编 + 自测（仿 `munch_vp_selftest`） | — |
| SCM_RIGHTS 收发、VSync SHM 读写 | ✅ socketpair 自测 | — |
| DRM open/connector/mode 选择 | 仅编译 | ✅ 真机跑（复用 drm8 已验证通路） |
| fence wait / PRIME 导入 / pageflip | 仅编译 | ✅ 真机 |
| uinput 注入 | 仅编译 | ✅ 真机 |
| EGL/gralloc/KGSL 接合 | — | ✅ 必须在宿主域（G5 前置 OH native 子集） |

## 8. 风险与待办

- **AFBC modifier**：首期 LINEAR 通路上屏；AFBC 白名单须对接时 `drmModeGetFormat`/gralloc 复核，离线不臆造。
- **fence 来源**：sidecar 合成 fence 是否可直接作为 acquire_fence 传宿主，需上机核对同步语义；先按有 fence 等待、无 fence 直通两条分支写。
- **双缓冲/撕裂**：单 present 线程串行 flip；若 OH 提交快于 vblank，队列积压时丢旧帧保最新帧（`QUEUED` 槽位被新帧覆盖即丢弃旧帧）。
- **G5 硬阻塞**：消费侧（HAP napi）依赖 OH NDK 头（`ace/xcomponent`、`napi`、`native_buffer`、`native_window`）与 OHNativeWindow/BufferHandle 运行时 `.z.so`；工具链与供体库未就绪前，桥只能跑到"接收外部注入帧并上屏"的桩阶段，不能端到端跑 OH 合成。
- **Host 侧 OH 依赖已剥离**：参照桥靠 `OH_NativeVSync`（`libnative_vsync.z.so`）驱动 120Hz 相位；本骨架改由纯 POSIX 定时器线程（真机可换 DRM vblank wait）发布 SHM，host 桥不再 `dlopen` 任何 OH native 库。
- **SELinux**：桥服务域需在 CIL 占位里 `allow` `graphics_device`/`uhid_device`/`drm_device`；当前先 permissive 跑通再收 enforcing。

## 9. 落地进度（2026-12-23 离线）

| 模块 | 文件 | 状态 |
|---|---|---|
| 桥核心（状态机/校验/分配/丢旧/计数/VSync/触摸解码） | `munch_vp_bridge.h`、`munch_vp_bridge.c` | ✅ 离线编译 + 自测通过 |
| 宿主桥线程骨架（accept/reader/present/touch/vsync）+ DRM/触摸 ops 挂钩表 | `tools/munch_viewport_bridge.c` | ✅ host gcc `-fsyntax-only` 干净；VSync 定时器兜底（去 OH 化）；DRM/uinput 实现留上机 |
| 协议契约 / 自测 | `munch_vp_proto.h`、`munch_vp_selftest.c` | ✅ 闸门 36 项自测 0 失败（含 16 项桥核心检查） |

**尚未上机**：socket accept 实战、SCM_RIGHTS 真机收发、fence wait、PRIME 导入、pageflip、uinput 注入；这些在宿主域对接 drm8 已验证的 ION/PRIME/KMS 通路时填 ops 表。
**硬阻塞不变**：消费侧 HAP/ETS 工具链 + OH NDK + 供体 `.z.so` 未就绪前，桥只能到"接收外部注入帧并上屏"的桩阶段；host 桥本身已不依赖 OH native 库。
