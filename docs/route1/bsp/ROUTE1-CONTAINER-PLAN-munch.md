# 路线 1：容器套 Android —— munch（Redmi K40S / SM8250-AC / Adreno 650）落地拆解

> 选定路线：参照 PaeoniaOS/core，把 OH 运行时作为隔离容器/侧车跑在仍在运行的 Android 宿主之上，
> GPU/EGL/gralloc/合成由宿主管，OH 缓冲经桥交宿主 compositor 呈现。本文基于 vm 本地
> `paeonia-core/`（PaeoniaOS/core 检出）源码逐文件对照，标注复用面、缺口与硬门槛。
> 日期：2026-12-22。设备事实：Android 17，内核 4.19.325-cip131，平台 kona，无 root
> （shell uid=2000，`su` 空返回），bootloader unlocked，verifiedbootstate=orange，屏 1080×2400。

## 1. 参照架构（PaeoniaOS 实测基线：Xiaomi 15S Pro / dijun / XRING O1）

核心仓五个子系统，路线 1 主要用前三个 + 视口桥：

| 子系统 | 参照源码 | 职责 | 运行身份 |
|---|---|---|---|
| `android-container/runtime` | `host/dijun_anco_ns_init.c`、`container/anco_early_setup.c`、`host/dijun_anco_viewport_bridge.c`、`host/anco_fuse_passthrough.c`、`host/dijun_anco_lease_ctl.c` | 宿主特权启动器：隔离命名空间容器、容器内 Android 17 rootfs 引导、视口 DMA-BUF 零拷贝、FUSE 直通存储、cgroup2 熄屏冻结、音/相机/IME/APK 桥 | 宿主侧特权原生服务（`/vendor/bin/...`，SELinux 独立域） |
| `sidecar-runtime` | `dijun_sidecar_init.c`、`dijun_sidecar_mounts.c`、`dijun_prop_area.c`、`include/dijun_sidecar_protocol.h` | Bionic 命名空间侧车启动器、只读挂载守卫、共享属性内存池、类型化 Unix socket / DMA-BUF IPC 协议 | 共享宿主 init 命名空间，仅 `unshare(CLONE_NEWNS)` + 私有 cgroup2 + BPF 设备 cgroup |
| `hybris-bridge` | `loader/`、`router/`、`bridge/`（TPIDR_EL0 双 TLS 跳板、Musl↔Bionic ABI 垫片、WSI 桥、Mesa PanVK/Turnip 兜底） | 进程内零拷贝 GPU 跳板与 ABI 垫片 | 容器/侧车进程内 |
| `early-bringup` | `stage1-init/`、`usb-udc-guard/` | PID1 启动路由、USB ACM/HDC 守卫 | 早期阶段，路线 1 暂不依赖 |
| `device-parts` | `control-center/`、`bootanimation/` | 设置页硬件控制、120Hz GLES3 开机动画 | OH 侧 HAP/原生 |

### 1.1 容器启动链（`dijun_anco_ns_init.c` 实测代码）

1. `w45_ns_prepare_host` 准备宿主侧目录、binderfs、cgroup2 freezer、sec_mux 目录。
2. `clone(CLONE_NEWPID|CLONE_NEWNS|CLONE_NEWUTS|CLONE_NEWNET|SIGCHLD)` 起容器子进程
   （`ns_init.c:443`）。
3. 子进程 `container_pid1_entry`：`sethostname` → `w45_ns_assemble_child_rootfs` 组装子根盘 →
   `pivot_root` → 引导容器内 Android 17（`anco_early_setup.c`：静态 APEX 只读挂载、
   linkerconfig/ld.config.txt、apex-info-list.xml）。
   > **munch 实测修订**：本机 `pivot_root` 在 root shell 内 EINVAL(22)（bind-mount 成功后），
   > 切根路径回退 `chroot` + MS_BIND 层叠；参照源码的 pivot_root 步骤不照搬。
4. 宿主 `fork+exec /system/bin/ip link set <veth> netns <pid>` 把虚拟网卡接入容器 netns。
5. 私有 binderfs：`mount("binder", binderfs_dir, "binder", ...)` + `BINDER_CTL_ADD` 建节点
   （`common/w45_anco_common.c:646`、`host/anco_r5_common.c:411`）。
6. cgroup2 `cgroup.freeze` 熄屏冻结；`/data/virt_sec_mux` 0750 root:1000 物理隔离。
7. 视口桥：宿主持 `OH_NativeVSync`（8.26ms 相位）+ 4 槽 Mali/Adreno DMA-BUF + acquire_fence，
   经 `viewport.sock` / `viewport_consumer.sock` 与 OH HAP `XComponent` 零拷贝交换帧；
   触摸经 `/dev/uinput` 回灌；相机按需借 NV12 DMA-BUF。

### 1.2 打包与分发（外部仓，本地未克隆）

- 板级 `.prop`、厂商 TEE DRM 后端、SELinux delta、privapp 权限 XML 都在
  `PaeoniaOS-Devices/<vendor>-<soc>-bsp`（参照 `xiaomi-xring-o1-bsp`）。
- 构建镜像在 `PaeoniaOS/builder`；参照实现把启动器作为 `post-fs-data` 阶段 `/vendor/bin/` 服务拉起，
  配独立 SELinux 域（如 `u:r:dijun_ddgr_seed:s0`），平台签名 APK 走 privapp。
- 结论：**路线 1 在参照里不是"未 root 手机上跑个 App"，而是一套带特权原生服务的定制 Android 镜像**。

## 2. munch 现状对照

### 2.1 已有（可直接复用）

- DRM/KMS 裸 ioctl 上屏链路真机 PASS（drm8）：ION dma-buf → PRIME_FD_TO_HANDLE → ADDFB2 →
  SETCRTC → PAGE_FLIP → WAIT_VBLANK，屏上七彩色带 + 顶部渐变。
- 60 个厂商 DSO 闭包在探针 PID1 内 `load_batch rc=0`；gralloc1 mapper 进程内自举成功；
  EGL/GLES 入口符号解析齐备。
- 交叉工具链（aarch64 gcc 11.4，离线自愈）、内核 uapi 头、devlibs 镜像、源码快照与 228M
  完整重建包已落持久卷/CDN/GitHub。
- `hybris-bridge` 的 loader/router/bridge 已在本机构建出 `libdijun_hybris.so`，离线门禁通过。

### 2.2 缺口（按硬门槛排序）

| # | 缺口 | 说明 | 卡在哪 |
|---|---|---|---|
| G1 | **特权执行通道** | 命名空间 clone、binderfs mount、bind-mount/pivot_root、cgroup2 写、chown root:1000、`ip netns` 全部需要 root/CAP_SYS_ADMIN；stock shell uid=2000 无权 | 无 root；也无平台签名/系统服务位 |
| G2 | **容器 Android rootfs 素材** | 参照容器内自带 Android 17 最小根盘（system/apex_static、linkerconfig、APEX、linker）；munch 需从本机 /system、/apex 抽取裁剪成容器根盘 | 手机在线才能拉取；尚无 rootfs 打包脚本 |
| G3 | **munch BSP 板级配置** | `.prop`、SELinux delta cil、privapp 权限 XML、vendor 服务清单、TEE DRM 后端；现仓库只有 dijun 参照值 | 外部 bsp 仓未克隆；munch 节点路径未采集 |
| G4 | **显示 HDI / 视口桥对接** | 参照视口桥走 OH NativeVSync + dma-heap DMA-BUF 槽位 + Unix socket；本机已有 ION/PRIME/KMS 直出路径，需要把两者对齐成一条帧通路 | OH 侧 HDI 工件缺失；无 OH runtime 包 |
| G5 | **OH 6.x 用户态构建链** | 无 aarch64 g++、无 musl/OH 交叉环境、无 OH runtime/HAP 工件 | 工具链需补 |
| G6 | **侧车 IPC/属性区/挂载守卫移植** | `sidecar-runtime` 骨架跨设备未实测，需按 munch 裁剪 BPF 设备 cgroup 白名单（参照默认封锁 `/dev/dri/card0`，munch 节点号 226:0） | 源码可借鉴，未编译上机 |

## 3. 参照源码 → munch 移植映射

| 参照文件 | 职责 | munch 复用方式 | 改造点 |
|---|---|---|---|
| `host/dijun_anco_ns_init.c` | 宿主容器启动器 | 骨架借鉴：命名空间/binderfs/cgroup/veth 流程 | 去掉 dijun  Sec_mux/MiTEE Widevine 节点；路径改 munch；先做 `--self-test/--dry-run` |
| `container/anco_early_setup.c` | 容器根盘 APEX/linkerconfig 引导 | 直接借鉴 APEX 只读挂载与 ld.config 拷贝逻辑 | 根盘来源改 munch 本机抽取的 system/apex |
| `host/dijun_anco_viewport_bridge.c` | 视口 VSync/DMA-BUF/fence/触摸/相机桥 | 借鉴 4 槽 DMA-BUF + acquire_fence + socket 协议 | 分配器从 dma_heap/system 对齐本机 ION 路径；帧落点先接已通的 DRM scan-out，再接宿主 SurfaceFlinger |
| `host/anco_fuse_passthrough.c` | FUSE 直通存储 | 借鉴 FUSE passthrough 挂载判定 | 依赖内核 `CONFIG_FUSE_PASSTHROUGH`，需先在 munch 内核确认 |
| `host/dijun_anco_lease_ctl.c` | 冻结/解冻租约 | 借鉴 freezer lease 文件协议 | cgroup2 目录名改 munch |
| `sidecar-runtime/dijun_sidecar_init.c` | 侧车 10 步引导 | 借鉴共享宿主命名空间 + NEWNS + cgroup2 + BPF 设备 cgroup | BPF 白名单按 munch 设备节点重列；去掉快充守卫默认项 |
| `sidecar-runtime/dijun_prop_area.c`、`include/dijun_sidecar_protocol.h` | 属性池/IPC 协议头 | 直接借鉴协议结构 | 路径与 key 前缀改 munch |
| `hybris-bridge/*` | GPU 跳板/ABI 垫片 | 已在本机构建复用 | Adreno blob 路径已接；Turnip 兜底留路线 2 备用 |
| `viewport_hap/`（ETS + napi） | OH 侧 XComponent 消费帧 | 协议借鉴 | 需要 OH 工具链出 HAP，当前 G5 阻塞 |

## 4. 分阶段落地计划

### 阶段 0（离线，当前可做）
- 完成本拆解；建立 munch BSP 目录骨架（`profiles/munch/android-container/`、`selinux/`、`vendor/bin/` 占位 + README）。
- 拉取并研读外部 `PaeoniaOS-Devices/xiaomi-xring-o1-bsp` 与 `PaeoniaOS/builder`（联网时克隆），对照 dijun 的 `.prop`/SELinux/服务注册写法。
- 离线编写**特权探针**（上机用）：在 shell 下逐项探测 `unshare(CLONE_NEWNS/NEWNET/NEWPID)`、`mount binderfs`、`mount --bind`、cgroup2 写、`ip netns`、`chown root:1000`、`/dev/fuse` 打开的返回值与 errno，一次性界定 G1 到底卡在哪一层。
- 核对 munch 内核：`CONFIG_FUSE_PASSTHROUGH`、binderfs、cgroup2 freezer、user namespace 支持情况（proc/config.gz 或 /proc/self/ns 在线探测）。

### 阶段 1（需手机在线）
- 跑特权探针，固化 munch 权限/节点/内核能力清单。
- 从本机 /system、/apex、/vendor 抽取容器 rootfs 素材清单（DT_NEEDED 闭包已有 devlibs 60 个做基线）。
- 采集 munch 板级节点路径（功耗/充电/音频/相机/触摸 uinput），填 BSP `.prop`。

### 阶段 2（容器骨架离线编译）
- 移植 ns_init / early_setup 到 munch 命名，先在 `--dry-run`/自测 sysroot 下过编译与单元测试。
- 打包 munch 容器最小 rootfs（system 裁剪 + apex 静态挂载 + linkerconfig）。
- 补 aarch64 g++/Musl 交叉环境（G5）。

### 阶段 3（显示桥）
- 视口桥 DMA-BUF/fence 槽位对接本机已通 ION/PRIME/KMS scan-out；先出静态/动画帧上屏，再谈宿主 compositor 合成。
- 触摸回灌 uinput、VSync 相位对齐。

### 阶段 4（OH 侧对接，阻塞于 G5）
- OH runtime/HAP 工件接入；视口 HAP 消费帧；display HDI 桥打通。

## 5. 硬约束（沿用既有决策，不回退）

- 不接受 Android 14/15 的 LineageOS/crDroid 等旧版 ROM；不走 A17 GSI/DSU；不用双槽 B 位或覆盖替换形态；
  不为 K80 Pro 刷 EMUI16 包到 K40S。
- 编译产物/工具链/头文件只放持久卷 `/home/user/harmony-munch/{toolchain,hdr,build}`，禁 /tmp、禁依赖 /usr apt 包。
- 手机离线期间只做离线工作；上机探针走 fastboot boot 临时盘，不动原厂系统分区。

## 6. 主要风险

- **G1 是最大不确定项**：若 munch 既无 root、又无法出带特权 vendor 服务的定制镜像，路线 1 无法在 stock 机落地；阶段 0/1 的特权探针就是用来先判定这一点。
- 参照仅 dijun 一台真机实测，sidecar/视口/容器骨架跨设备未验证，munch 大概率要改 BPF 白名单、节点路径与 SELinux 策略。
- 容器内自带 Android rootfs 体积与维护成本高；FUSE_PASSTHROUGH 依赖内核配置，需先核实。
- OH 6.x 用户态构建链（G5）是阶段 4 的前置阻塞，离线阶段先把宿主侧桥接做扎实。

## 7. 第二轮源码精读补充（2026-12-22 晚）

精读视口桥 HAP/napi、sidecar 初始化/挂载/属性区/协议头后，补充以下事实与缺口：

### 7.1 宿主侧也依赖 OH 原生子集
- 视口桥宿主进程 `dijun_anco_viewport_bridge.c` 直接 `dlopen("libnative_vsync.z.so")`（回退 `libnative_vsync.so`），
  取 `OH_NativeVSync_Create/Destroy/RequestFrame/GetPeriod`。即 **G5 的 OH 原生工件不只服务 OH UI，宿主桥接自身就要带一份
  OH native runtime 子集（vsync/native window）**，缺它宿主桥起不来。
- 帧通路：宿主 4 槽 DMA-BUF + acquire_fence 经 `viewport.sock` 发出；OH HAP 的 napi（`libdijun_anco_view.so`）
  经 `viewport_consumer.sock` 收帧，封成 56B BufferHandle（魔数 `DJMD`=0x444A4D44，AFBC modifier）直接进 OHNativeWindow，
  零 CPU 拷贝；触摸经 `viewport_touch.sock` → `/dev/uinput`；通知/分享/剪贴板走 `ime.sock`；相机按需借 NV12 DMA-BUF。
- OH 侧 `AncoViewportBridge.ts` 只是 ability 包装，真正收帧在 napi C 层；HAP 走标准 OH UIAbility 生命周期。

### 7.2 sidecar 启动链与挂载产物
- `dijun_sidecar_init.c` 10 步引导：
  - step1 入宿主 v1 cgroup `/dev/frz/dijun_sidecar`（freezer）与 `/dev/pids/dijun_sidecar`（pids.max=512），
    `unshare(CLONE_NEWNS)` + `MS_REC|MS_SLAVE`；
  - step2 私有 cgroup2 + `BPF_CGROUP_DEVICE` 白名单（放触摸/音频/基带/相机，默认封 `/dev/dri/card0` 等）；
  - 这些 v1 cgroup 层级需宿主 init 预先挂载，BPF device 控制器要 `CAP_BPF/CAP_SYS_ADMIN`。
- 挂载产物是多份只读 EROFS 镜像：`core`、`cam`、`modem`、`npu`、`uwb`、`mitee-pay`（`dijun_sidecar_mounts.c`），
  属 BSP 交付物；munch 当前一份都没有，需按本机 /vendor、/system 内容裁剪生成。
- 属性区 `dijun_prop_area.c` 逐指令复刻 OS4.0.5.0 `com.android.runtime.apex` bionic `libc.so` 的
  `__properties__` 序列化（magic `0x504F5250`、ver `0xfc6ed0ab`、SETPROP2=`0x00020001`）。
  **munch 是 Android 17，bionic 属性 ABI 需对本机 libc.so 重新核对**，不能直接套 OS4.0.5.0 常量。

### 7.3 IPC 协议契约（可直接借鉴）
- `dijun_sidecar_protocol.h`：24B 定长头，`SOCK_SEQPACKET` + `SCM_RIGHTS` + `SO_PEERCRED`；
  魔数 `DJSC`=0x444A5343，版本 0x0001，最大 payload 65536B、最大 16 个 FD；socket 目录 `/dev/unix/socket/dijun`；
  子系统枚举：CORE/KM/GK/FP/AUDIO/RIL/CAM。路径前缀可整体改 munch 段，协议头结构复用。

### 7.4 特权部署机制（core 仓内不含）
- core 仓内**没有任何 `.rc` / init 启动条目**；服务身份（`/vendor/bin/dijun_*`、SELinux 独立域、privapp、
  平台签名 APK）都在外部 `PaeoniaOS-Devices/*-bsp` 与 `PaeoniaOS/builder` 镜像构建里。
- 结论强化 G1：stock 无 root 的 shell 既不能起命名空间/binderfs/cgroup，也没有 `.rc` 注册位；
  路线 1 落地要么取得 root，要么产出一套把特权服务编进 vendor/system 的定制镜像（builder 体系 + 签名 + SELinux 放行）。

### 7.5 munch 待补清单（更新）
| 缺口 | 本轮补充 |
|---|---|
| G1 特权 | 还需宿主 init 预挂 `/dev/frz`、`/dev/pids`；BPF device 控制器需 CAP_BPF |
| G2 rootfs/产物 | 除 system/apex 外，还要 core/cam/modem/npu/uwb/TEE 六份 sidecar EROFS 裁剪 |
| G4 显示桥 | 宿主桥要先备 `libnative_vsync.z.so`；帧槽位先对接已通 ION/PRIME/KMS |
| G5 构建链 | 需 OH native runtime 子集 + HAP 工具链；aarch64 g++/musl 交叉环境尚缺 |
| G6 侧车 | 属性区按 munch A17 bionic libc 复核；IPC 协议头可复用，路径改 munch |

### 7.6 外部 BSP / builder 对照（已克隆只读副本：`ref-paeonia/bsp`、`ref-paeonia/builder`）
- **设备配方是声明式 `device.yaml`**（builder schema 校验，必备 `byof_inputs`：`zero_remote_blobs` +
  `local_partitions`）。已据 munch 事实起草 `profiles/xiaomi/munch/device.yaml`，TBD 字段待在线采集。
- **镜像合成两条路线**：A 纯开源 OH base erofs（预制工件计划中）；B BYOF（bring-your-own-file），
  用本机自有分区 + 开源适配层本地合成，builder 只出规划与 EROFS 打包工具（64KiB cluster）。
- **侧车 EROFS 布局（dijun 参照）**：内置微镜像 `npu_runtime / uwb_fw / hyper_fusion / anco_engine_r5`
  放 `/vendor/etc/sidecar/*.erofs`；大根盘 `anco_os4_gms_rootfs.erofs` 放 `/data/dijun-ext/`；
  挂载优先 backed-by-file（6.18 `CONFIG_EROFS_FS_BACKED_BY_FILE`），失败回退 loop。
- **FUSE passthrough 判定项**：`/dev/fuse`、`/proc/filesystems` 含 fuse、`/sys/module/fuse/parameters/passthrough`、
  `/sys/fs/fuse/max_stack_depth`（上限 2）；munch 内核 4.19.325 需在线核实这些节点是否存在。
- **特权服务 .rc 范式**：`service <name> /vendor/bin/hw/<bin>`，`class hal`、`user system`、`group system`、
  `oneshot`/`disabled`；ns_init/sidecar_init/viewport_bridge 的注册由 builder 注入镜像 vendor init。
- **BSP 配套件**：`profiles/<vendor>/<codename>/{android-container/*.prop, board.conf, fs/*.sh, HARDWARE.md,
  flasher/}`，`common/<periph>/{src,selinux,tests}`。munch 骨架已建同名目录，HARDWARE 矩阵与 fs 脚本待补。

### 7.7 容器根盘 APEX/linkerconfig 引导映射（对照 `anco_early_setup.c`，离线分析）
参照 `anco_early_setup.c` 在容器根盘内做三件事，munch 素材来源按本机实测替换：

| 步骤 | 参照源 → 容器目标 | munch 素材来源 / 差异 |
|---|---|---|
| 静态 APEX | `/system/apex_static/<mod>` → `/apex/<mod>`，先 `MS_BIND|MS_REC` 再 remount ro；失败回退绝对路径 symlink | 本机 `/apex` 为 tmpfs+loop erofs；G2 需把 runtime/art/compos/media/npumanager/uwb/virt/vndk v30/v31 等抽成静态目录或 erofs 微镜像进 sidecar 根盘 |
| linkerconfig | `/system/etc/linkerconfig/ld.config.txt` → `/linkerconfig/ld.config.txt`；每模块 `ld.config.txt` 软链 `../ld.config.txt` | **本机 `/system/etc/linkerconfig` 不存在**；运行时 linkerconfig 在 `/linkerconfig/ld.config.txt`（276K），根盘引导应从该运行时文件取，不照搬 `/system/etc/linkerconfig` 路径 |
| apex-info-list | `/system/apex_static/apex-info-list.xml` → `/apex/apex-info-list.xml` | 从本机 `/apex/apex-info-list.xml` 抽；self-test 用最小 runtime 条目兜底 |
| bionic 运行库 | `com.android.runtime/lib64/bionic`、`com.android.art/bin` 入根盘 | devlibs 闭包基线 60 个已在持久卷；bionic `libc.so` 用本机 A17 副本（BuildID `48c4b183...`） |

> 约束：sidecar 根盘不重格式化宿主 `/data`；大根盘 erofs 拟放 `/data/munch-ext/`；APEX/linkerconfig 引导逻辑可借鉴参照代码，路径与源目录按上表改 munch。

## 8. 真机实测（2026-12-22 晚，Magisk root，在线）

设备：`22021211RC` / munch / kona / arm64-v8a；HyperOS `OS4.0.31.0.XEOCNXM`，Android 17，release-keys，
`ro.debuggable=0`，`ro.secure=1`，SELinux **Enforcing**；内核 `4.19.325-cip135-st19-Extreme++Gaming-HyperOS-BMW`。
`su -c id` = `uid=0(root) gid=0(root)`，context `u:r:magisk:s0`。

### 8.1 特权与命名空间实测（root 下）
| 检查项 | 结果 | 说明 |
|---|---|---|
| CapEff | `0x1ffffffffff`，含 CAP_SYS_ADMIN/CHROOT/CHOWN/MKNOD/SETUID/PTRACE | 权限位齐备；CAP_BPF(39) 未置 |
| `unshare(CLONE_NEWNS)` | OK | 独立挂载命名空间可用 |
| `unshare(CLONE_NEWNET)` | OK | 新网络命名空间可用 |
| `unshare(CLONE_NEWUTS)` | 配置 y | UTS 命名空间可用 |
| `unshare(CLONE_NEWUSER)` | **EINVAL**，`CONFIG_USER_NS` 关闭 | 不能建用户命名空间 |
| `unshare(CLONE_NEWPID)` | **EINVAL**，`CONFIG_PID_NS` 关闭 | 不能建 PID 命名空间 |
| binderfs 挂载 | **OK**（`CONFIG_ANDROID_BINDERFS=y`） | 私有 binderfs 可建节点 |
| bind-mount | **OK** | 目录绑定挂载可用 |
| cgroup2 freezer | **OK**（`/sys/fs/cgroup`，`cgroup.freeze` 可写） | 熄屏冻结可用 |
| cgroup device 控制器 | **`CONFIG_CGROUP_DEVICE` 未置** | BPF_CGROUP_DEVICE 设备白名单不可用 |
| FUSE passthrough | 节点缺失（无 `parameters/passthrough`、无 `max_stack_depth`） | 仅普通 fuse，无 passthrough |
| EROFS | config.gz 标注 off，但 `/apex/*.erofs` loop 挂载实测成功 | 运行时可用；sidecar 镜像可先 erofs loop，失败回退 ext4/f2fs |
| ION | `/dev/ion` 在（10,61）；无 `/dev/dma_heap` | 沿用已验证的 ION/PRIME 路径 |
| GPU/显示节点 | `/dev/kgsl-3d0` system 666；`/dev/dri/card0`、`renderD128` graphics 666 | 节点权限正常 |

### 8.2 rootfs 素材清单（在线采集）
- `/vendor/lib64` 824 个库；apex 全集：runtime/art/compos/media/npumanager/uwb/virt/vndk v30/v31 等；
  bionic `libc.so` 在 `/apex/com.android.runtime/lib64/bionic/`。
- linkerconfig 运行时落在 `/linkerconfig/ld.config.txt`（276K），`/system/etc/linkerconfig` 不存在。
- 分区：system_ext/product/vendor/odm 为 erofs 只读；`/apex` 为 tmpfs + loop erofs；`/data` 106G 可用 97G。
- 无 `/vendor/etc/sidecar`（需自建）。

### 8.3 对 munch 落地路线的修订（对照 dijun 参照）
1. **放弃完整 PID1 容器形态**：PID_NS/USER_NS 关闭，做不了 dijun `ns_init` 那种隔离子进程容器；
2.   采用 **dijun sidecar 模型**——共享宿主 PID/USER，仅 `unshare(NEWNS)`（+可选 NEWNET/NEWUTS）+ cgroup2 冻结。
2. **去掉 BPF 设备守卫**：cgroup device 控制器关闭，节点访问控制改靠节点权限位 + SELinux 策略，不移植 `BPF_CGROUP_DEVICE`。
3. **存储桥**：FUSE passthrough 不可用，用 MS_BIND 直通或普通 fuse；sidecar 镜像优先 erofs loop，回退 ext4/f2fs 目录。
4. **属性区**：必须对本机 A17 bionic `libc.so` 复核 `__properties__` ABI（参照 OS4.0.5.0 常量不能直接套）。
5. **G1 结论**：root 通道已通，路线 1 在 munch 上可按 sidecar 形态推进；剩余硬阻塞是 G5（OH native 子集 + HAP 工具链）
   与 G4（视口桥对接已通的 ION/PRIME/KMS scan-out）。

## 9. 本轮离线进展（2026-12-22 23:00）

- **视口桥协议契约 munch 化**：`profiles/xiaomi/munch/viewport/munch_vp_proto.h` 提取参照 AVP4/ATCH/DJMD/AVSY/DJSC 契约，
  面板参数按本机 1080×2400 / stride 4352 / 120Hz 8.333ms 落定；帧消息 72B、触摸帧 32B、BH 56B、VSync SHM 64B、sidecar 帧头 24B。
- **离线自测**：`viewport/munch_vp_selftest.c` + 静态 aarch64 ELF `tools/munch_vp_selftest`，qemu 下 20 项检查全 PASS
  （尺寸/偏移、DJMD pack/extract 往返、SCM_RIGHTS 帧收发、VSync 发布计数）；已纳入 `build-bsp-tools.sh --clean` 一键闸门。
- **分配器裁剪**：本机无 `/dev/dma_heap`，视口帧槽位先走 `/dev/ion`，memfd 兜底；AFBC modifier 白名单留待对接时按本机 DPU/gralloc 复核，首期 LINEAR（drm8 已验证）。
- **属性区 ABI 闭环**：magic/version 对本机 A17 libc 复核一致（见 `PROP-ABI-VERIFY.md`）；面积/头长/值长/初始占用随合成区构造自检。
- 未上机：视口桥本体（G4）、宿主桥 OH native 子集 dlopen（G5）；HAP/ETS 消费侧仍缺 OH 工具链。
