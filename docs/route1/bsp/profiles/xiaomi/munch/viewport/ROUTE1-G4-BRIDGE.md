# G4 视口桥落地设计 — munch 宿主侧 viewport bridge（路线 1 sidecar）

> 状态：**离线骨架设计**。协议契约见 `munch_vp_proto.h`（20 项自测 PASS）；已验证的真机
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

> 落地状态（2026-12-23 第十轮）：`munch_drm_present.c/.h` 已复制进本目录保持 bsp 闸门自包含；
> 适配层 `tools/vp_drm_mp.c` 把 mp_* 绑成宿主桥 `vp_drm_ops`（import_fd/pageflip/wait_flip，
> 首次 flip 前 mp_set_mode），随 `build-bsp-tools.sh` 静态 aarch64 编译 + qemu 冒烟；真机打开失败
> 时 ops 保留 NULL，present 线程跳过 DRM 操作。

## 5. VSync 相位（`vsync_phase.shm`，64B 对齐）

- 宿主 present 线程每 flip 成功一次：`atomic` 写 `hw_vsync_ts_ns`、`host_publish_cnt++`、`seq` 奇偶翻写。
- 周期 `period_ns = MUNCH_HOST_HW_VSYNC_NS = 8,333,333`（120Hz）；sidecar 读相位调度合成，不反向控制宿主。
- SHM 落点 `MUNCH_VSYNC_SHM_HOST_PATH`；初始化在 main 阶段，magic `AVSY` 校验。

## 6. 触摸回灌路径

- sidecar 上行 `munch_vp_touch_frame_t`（32B，魔数 `ATCH`）：action / pointer_id / x,y Q16 / pressure / ts。
- 宿主桥映射为 uinput `ABS_MT_SLOT/TRACKING_ID/POSITION_X/Y` + 抬起/落下；设备节点 `/dev/uinput`
  （`uhid_device`，10,223，0660）。坐标按面板 1080×2400 与挖孔/圆角 inset 换算，不做缩放裁剪之外的 UI 逻辑。
- v1 裁剪（见 `vp_touch_uinput.c`）：单槽跟踪、竖屏，不做横竖屏旋转逆映射；多槽与旋转方向待上机按 InputReader 活动方向补。

## 7. 离线可做 vs 必须上机

| 项 | 离线（qemu/交叉编译） | 上机（真机 root/宿主 shell） |
|---|---|---|
| 协议编解码、槽位状态机、seq/校验逻辑 | ✅ 可编 + 自测（仿 `munch_vp_selftest`） | — |
| SCM_RIGHTS 收发、VSync SHM 读写 | ✅ socketpair 自测（含 host 桥 reader 回环） | — |
| DRM open/connector/mode 选择 | 仅编译 | ✅ 真机跑（复用 drm8 已验证通路） |
| fence wait（槽位持有 fence_fd，present 线程 poll 2000ms 后关闭）/ PRIME 导入 / pageflip | fence 抽取+等待/关闭路径已编译；PRIME 导入/pageflip 真机 | ✅ 真机 |
| uinput 注入 | ✅ 编译适配 + 触摸回环自测 | ✅ 真机 |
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
| 宿主桥线程骨架（accept/reader/present/touch/vsync）+ DRM/触摸 ops 挂钩表 | `tools/munch_viewport_bridge.c` | ✅ 纳入离线闸门静态 aarch64 编译 + qemu `--selftest` 6 项 0 失败；VSync 定时器兜底（去 OH 化）；双通道 listener：`viewport.sock` 控制/槽位 + `viewport_consumer.sock` 帧广播（poll 轮询，同构 reader）；reader 按 `HAS_FENCE_FD` 抽取第二个 SCM_RIGHTS fd 入槽位，present 线程 fence poll 等待后关闭；DRM/uinput 实现留上机 |
| 已验证 KMS 层复用 + ops 适配 | `munch_drm_present.c/.h`、`tools/vp_drm_mp.c` | ✅ 复制进 bsp 目录；mp_open/pick_target/import/pageflip/wait_flip/set_mode 绑定进 `vp_drm_ops`；真机跑通 PRIME 导入/flip/vblank 留上机 |
| uinput 触摸回灌适配 | `tools/vp_touch_uinput.c` | ✅ 注册 `/dev/uinput` 触摸设备（BTN_TOUCH + ABS_MT_SLOT/TRACKING_ID/POSITION_X/Y/PRESSURE），单槽竖屏 v1；Q16→像素/压力 0..1024；接入 `vp_touch_ops`，open 失败留 NULL；真机注入/方向旋转留上机 |
| reader/accept 通路回环自测 | `tools/munch_viewport_bridge.c` | ✅ `--selftest` 内含 socketpair 回环：起 reader 线程走 recvmsg + SCM_RIGHTS 提取 + handle_frame 分派，hello/alloc/queue/release 闭环 8 项 0 失败；bind 监听口与真机 accept 留上机 |
| touch 通路回环自测 | `tools/munch_viewport_bridge.c` | ✅ touch 线程 bind/accept MUNCH_TOUCH_SOCK，touch reader 收 32B 帧解码后经 `vp_touch_ops` 注入；socketpair 回环 5 项 0 失败（fake ops 记录 action/坐标 Q16 透传）；真机 uinput 注入留上机 |
| 协议契约 / 自测 | `munch_vp_proto.h`、`munch_vp_selftest.c` | ✅ 闸门 36 项自测 0 失败（含 16 项桥核心检查） |
| sidecar 设备节点桥接（fs 层） | `profiles/xiaomi/munch/fs/munch_sidecar_fs.sh` | ✅ `bind_dev_nodes()` 按 `sidecar-devices.json` tier=sidecar_core 列表（fuse/binder/hwbinder/vndbinder）MS_BIND 进 sidecar `/dev`；`--bind-dev <root>/dev` 分发接好；dry-run 列 `MS_BIND`、缺失记 `BIND_NODE_MISSING`；host_bridge 节点留宿主域、periph 后置；纳入闸门 step5 自测，断言 fuse/binder 绑定行 |
| 消费侧 napi 骨架（host-test 路径，零 OH 依赖） | `tools/munch_viewport_napi.c` | ✅ 纳入闸门静态编译 + qemu `--selftest` 16 项 0 失败；`__OHOS__` 路径待 NDK/donor 到位接通（见 G5 文档） |

**尚未上机**：socket accept 实战、SCM_RIGHTS 真机收发、PRIME 导入、pageflip、uinput 注入；fence 抽取/等待/关闭路径已在骨架内走通，同步语义（sidecar fence 是否可直接作 acquire_fence）仍需上机核对。这些在宿主域对接 drm8 已验证的 ION/PRIME/KMS 通路时填 ops 表。
**硬阻塞不变**：消费侧 HAP/ETS 工具链 + OH NDK + 供体 `.z.so` 未就绪前，桥只能到"接收外部注入帧并上屏"的桩阶段；host 桥本身已不依赖 OH native 库。

## 10. 真机自测记录（2026-12-23，Magisk root / 内核 4.19.325-cip135-st19）

5 个静态 aarch64 ELF 经 CDN 中转 push 到 `/data/local/tmp/munch-selftest/`（目录先 `chown shell:shell` 否则 adb push Permission denied），`su -c` 下运行：

| ELF | 真机结果 |
|---|---|
| `munch_vp_selftest` | 36 项 0 失败 PASS（含 72B/32B/56B/64B 紧凑断言、槽位 round-robin/耗尽/丢旧/释放、SCM_RIGHTS fd、vsync 相位） |
| `munch_host_bridge --selftest` | 6 + 8 + 5 = 19 项 0 失败 PASS（HELLO/ALLOC/QUEUE/RELEASE 分派；socketpair 回环入队/释放；touch 回环 DOWN/坐标 Q16 透传） |
| `munch_viewport_napi --selftest` | 22 项 0 失败 PASS（帧字段回读、dmabuf fd 接收、槽位分配/PRESENTED/释放、触摸帧回灌回环；VSync SHM 跨 mmap 闭环：写端造 64B 共享区，读端 attach magic 校验通过，period_ns/seq 回读一致） |
| `munch_sidecar_init --selftest` | PASS（骨架起 pid，无特权副作用） |
| `probe-priv` | 能力清单复核：CAP_SYS_ADMIN/CHROOT/CHOWN/MKNOD/SETUID/SYS_PTRACE 全 1；unshare NEWNS/NEWNET OK，**NEWPID/NEWUSER EINVAL(22)**；binderfs 挂载+私有实例 OK；mount_bind OK；**pivot_root EINVAL(22)**；cgroup2 freeze 写 OK；chown OK；open /dev/fuse OK；open kgsl OK（root 上下文，区别于裸 PID1 超时） |

合计真机 77 项自测 0 失败，与离线闸门一致；静态 ELF 在本机内核 4.19 上运行正常。仍未上机的是接真机显示/输入设备的 ops 实战（accept/SCM_RIGHTS 真链路/PRIME/pageflip/uinput 注入）。

### 10.1 真机通道落点预检（2026-12-23，root）

bridge 新增 `--probe-listen` 轻量模式：只建目录 + bind 三条 UNIX socket，不起 DRM/uinput/present/vsync、不常驻。真机 `su -c` 跑结果：

```
PROBE bind /data/virt_service/ipc_run/viewport.sock -> OK fd=3
PROBE bind /data/virt_service/ipc_run/viewport_consumer.sock -> OK fd=4
PROBE bind /data/virt_service/ipc_run/viewport_touch.sock -> OK fd=5
PROBE channels ok=3/3
```

- `/data/virt_service/ipc_run` 目录 root 下可创建；三条 `SOCK_SEQPACKET` socket 全部 bind 成功，**未被 SELinux 拦截**。
- 退出后 socket 路径残留：`root:root` 0666，上下文 `u:object_r:system_data_root_file:s0`（目录在 `/data` 下，未打专属标签）；下次 bind 前 `unlink` 清理。
- **shell(2000) 身份访问被拒**（`Permission denied`，目录 root 0755）：宿主桥须以 root 身份（Magisk 模块/特权服务）拉起；sidecar 进程跨域 connect 需后续在 `munch_sidecar.cil` 里 allow 对 `system_data_root_file` 的 connect，或给落点目录打专属 selabel。
- 待上机：DRM card0 open/connector 选择、PRIME 导入、pageflip、uinput 设备创建与注入（drn8 探针已验证 KMS 通路，桥侧 ops 表待真实帧源接通）。

### 10.2 完整 daemon 真机起监听（2026-12-23，root）

`munch_host_bridge` 不经 `--probe-listen`，直接起完整 daemon（root，futex_wait accept 循环）：

- 在 `/data/virt_service/ipc_run/` 创建 `viewport.sock` / `viewport_consumer.sock` / `viewport_touch.sock` + `vsync_phase.shm`(64B)，root 下 bind/创建与 SHM 挂载**未被 SELinux Enforcing DENY**。
- 进程进入真实 `accept` 监听循环；本轮无消费侧连接接入，监听口已就位，**连接级联（connect→回调→帧收发）仍待 napi 接入**。
- 测后已 kill 进程、清理 socket/shm，目录保留。
- 复验：`munch_vp_selftest` 真机 36 项 0 失败（含 `scm_rights_fd_received`、帧 payload match、桥槽位状态机、触摸坏 magic 解码）；`probe-priv` 能力基线与历史一致（NEWPID/NEWUSER EINVAL 死路复核，kgsl/fuse/binderfs open OK）。

### 10.3 旁路直 KMS 止损与帧交付转向（2026-12-23，root）

**实测结论（r52/r53）**：探针喂真 ION dma-buf 帧（system heap 25，1080×2400/stride4352 ABGR8888，10,444,800B），bridge present 线程导入失败，`presented=0`，日志细分到子步骤：

```
present slot 0 FAIL rc=-13 step=set_master errno=13 dmabuf=12
```

- EACCES(-13) 卡在 **SET_MASTER**，PRIME_FD_TO_HANDLE / ADDFB2 尚未到达。
- card0 master 持有者排查：`vendor.qti.hardware.display.composer-service`（QTI composer 3.0 HAL，真机 PID 1352）持有；AOSP SurfaceFlinger 仅经它合成，**停 surfaceflinger 不释放其 master**。
- 标准 DRM 框架：已有 master 时第二个进程 SET_MASTER 返回 EACCES。bridge 作为 sidecar 旁路去抢宿主 compositor 的 master 属架构性错误，会打断宿主显示；**此路止损，不再反复停 composer 抢 master**。

**真机显示栈事实（采集）**：
- 缓冲分配：QTI gralloc（`gralloc.kona.so`/`libgralloc.qti.so`/`allocator-service`）；`/dev/ion` 在（10,61，4.19 老内核 ION），**无 `/dev/dma_heap`**；renderD128/kgsl 由 SF/composer/systemui/桌面等应用进程持有。
- 显示链路：应用 Surface → BufferQueue → SF → composer-service → card0 master → DSI。
- EGL/gralloc/vulkan 平台：adreno / kona；无 A17 GSI/DSU 依赖。

**转向（路线1 正道）**：host 桥只做 IPC/缓存/触摸转发，不直 KMS。sidecar OH 渲染结果须绑定宿主一个 **Surface（ANativeWindow/BufferQueue）**，由宿主 composer 正常合成上屏：
1. 宿主最小客户端（最小 APK 的 SurfaceView/TextureView，或 native service 用 SurfaceControl/SurfaceTexture）创建 Surface，ANativeWindow 句柄经 socket 给 bridge；
2. sidecar `OH_NativeWindow` 桩对接该 ANativeWindow（dequeue/queueBuffer），缓冲走宿主 gralloc/allocator-service 分配，dma-buf 交 composer 识别；
3. host 桥 consumer.sock 仅做帧/触摸转发，不 import、不 pageflip、不抢 master。

**遗留 G4 待办**：当前探针 ION 帧分配链路本身已通（alloc/queue rc0）；等 BufferQueue 通道落地后，帧源从"探针自填 ION 纯色"换成"宿主 Surface dequeue 缓冲"。

### 10.4 宿主 native 图形栈可用性核查（2026-12-23，root）

真机 `/system/lib64` 具备完整 native 图形栈，**无需打 APK 即可在 native 层创建宿主 Surface**：

- `libgui.so`（2.42MB）、`libnativewindow.so`、`libandroid.so`、`libgralloctypes.so`；
- `android.hardware.graphics.bufferqueue@1.0/2.0.so`、`graphics.allocator`、`graphics.mapper@2/3/4.0`、`graphics.composer3`；
- 缓冲分配走 QTI gralloc/allocator-service；`/dev/ion` 在，无 `/dev/dma_heap`（4.19 老内核 ION）。

**落地形态（修正）**：宿主客户端可用纯 native（libgui SurfaceControl/SurfaceTexture + libnativewindow ANativeWindow）建图层，不必依赖最小 APK。侧车 native 客户端经 dlopen 这些系统库取 ANativeWindow，dequeue/queueBuffer 走 BufferQueue，缓冲由宿主 gralloc 分配；host 桥仍只做 fd/触摸转发。

### 10.5 宿主图形库导出符号面（2026-12-23，真机库已拉持久卷 `donor-hmos/android-libs/`）

- **libnativewindow.so（NDK 公开面齐全）**：`ANativeWindow_dequeueBuffer / queueBuffer / cancelBuffer / lock / unlockAndPost / setBuffersGeometry / setBuffersDimensions / setBuffersFormat / setUsage / setBufferCount / setBuffersDataSpace / query / acquire / release / writeToParcel / readFromParcel` 等，可被 OH_NativeWindow 桩直接对接。
- **libgui.so**：Surface/SurfaceControl/SurfaceTexture 均为 C++ mangled 符号（`_ZN7android...`），无 C 导出；纯 C 侧直接建图层需解析 C++ ABI，复杂。最小可行落地：宿主侧先有 Surface（framework APK 或 C++ 小工具经 libgui SurfaceControl 建图层），再把 ANativeWindow 交给 sidecar；sidecar 经 libnativewindow NDK 面 dequeue/queueBuffer。
- 缓冲类型：ABGR8888 LINEAR；宿主 gralloc/allocator-service 分配，ION system heap 兜底。
