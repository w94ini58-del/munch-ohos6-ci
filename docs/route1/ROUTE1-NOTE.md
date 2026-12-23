# 路线 1：容器套 Android —— munch 进展记录（2026-12-23）

## 选型
复核三条路线后，用户选定 **路线 1**：保留可运行的 Android 宿主，OH 运行时作 sidecar/容器启动，
缓冲交宿主 compositor 合成，GPU 由宿主管；参照 PaeoniaOS/core 源码借鉴落地。

## 参照架构（PaeoniaOS，实测仅 dijun / Xiaomi 15S Pro）
- 宿主特权启动器 `dijun_anco_ns_init.c`：clone(NEWPID/NEWNS/NEWUTS/NEWNET)、私有 binderfs、
  子根盘 pivot_root、cgroup2 freezer、veth 接入 netns、sec_mux 目录 root:1000。
- 容器内自带 Android 17 最小根盘，`anco_early_setup.c` 铺设 APEX/linkerconfig。
- 视口桥 `dijun_anco_viewport_bridge.c`：OH NativeVSync + DMA-BUF/fence 零拷贝 + Unix socket。
- 板级 `.prop`/SELinux/TEE DRM 在外部 `PaeoniaOS-Devices/*-bsp`，构建在 `PaeoniaOS/builder`。

## munch 现状
- 已有：DRM/KMS 裸 ioctl 上屏真机 PASS（drm8）；60 个厂商 DSO 闭包加载；gralloc mapper 自举；
  离线复编译闸门通过；完整重建包 v2 已备份（见仓库根 cdn.txt / latest.txt）。
- 缺口：G2 容器 rootfs 素材；G3 munch BSP；G4 显示 HDI 桥；G5 OH 6.x 用户态构建链；G6 侧车 IPC/挂载守卫移植。

## 真机实测（2026-12-22 晚，Magisk root，在线）
- root：`su -c id`=uid0(root)，context `u:r:magisk:s0`；CapEff 含 SYS_ADMIN/CHROOT/CHOWN/MKNOD/SETUID/PTRACE。
- 命名空间：NEWNS/NEWNET/NEWUTS 可用；**USER_NS、PID_NS 内核关闭**（EINVAL）。
- binderfs 挂载 OK；bind-mount OK；cgroup2 `cgroup.freeze` 可写 OK。
- `CONFIG_CGROUP_DEVICE` 未置 → BPF 设备白名单不可用；FUSE passthrough 节点缺失；无 `/dev/dma_heap`，沿用 `/dev/ion`。
- EROFS：config.gz 标 off，但 apex erofs loop 实测可挂；sidecar 镜像先 erofs loop，回退 ext4/f2fs。
- rootfs：vendor/lib64 824 库；apex 全集；linkerconfig 在 `/linkerconfig/ld.config.txt`；bionic libc 在 `/apex/com.android.runtime/lib64/bionic/`。
- SELinux Enforcing；ro.debuggable=0，release-keys；内核 `4.19.325-cip135-st19-Extreme++Gaming-HyperOS-BMW`。

## 在线事实回填（2026-12-22 第二轮采集）
- 显示：1080×2400，dpi 440（density 2.75，物理 394.7×394.3 dpi），60/90/120Hz 默认 120；顶部居中挖孔 80px，圆角 106px；HDR 2/3/4。
- 外设：NFC NXP NQ（`/dev/nq-nci`，I2C）；指纹 goodix（`/dev/goodix_fp`）；WiFi `wlan0`/`p2p0` 驱动 cnss_pci；modem qcrild + IPA/rmnet_data0..6；音频 ADSP；23 个 V4L2 subdev。
- 节点 SELinux 上下文（`ls -Z`）：ion_device/gpu_device/graphics_device/uhid_device/fuse_device/fingerprint_device/nfc_device/sensors_device/vendor_qdsp_device/vendor_ipa_dev。
- 分区：bootchain 与只读保护分区已按 `/dev/block/by-name` 实测回填 `device.yaml` `safety`；不重格式化宿主 /data。

## 第六轮在线实测补充（2026-12-22 23:30，手机插 Windows PC，adb 只读）
- **WiFi/BT**：实载 **QCA6390（WCN6855）**，Wi-Fi 6，2.4G/5G，max 1200 Mbps；驱动 `cnss_pci`，平台节点 `b0000000.qcom,cnss-qca6390`，BT 节点 `vendor:bt_qca6390`，LE Audio SWB。固件 `/vendor/firmware/wlan/qca_cld/qca6390/{wlan_mac.bin,WCNSS_qcom_cfg.ini}`；厂商目录另含未启用 qca6490 备用 bundle。
- **相机 V4L2**：video0=cam-req-mgr、video1=cam_sync、video32/33 空名 cvp 节点；media0/1；cvp；23 个 subdev 映射（cpas/isp/6×csiphy/actuator/4×sensor/4×eeprom/3×flash/icp/jpeg/fd）见 HARDWARE.md §4.1。
- **传感器 slot/ID**（dmesg `CAM-SENSOR Probe success`）：slot0 0x20 id 0x0582、slot1 0x20 id 0x0596、slot2 0x6c id 0x885a、slot3 0x6e id 0x02e0；料号/角色复核见第八轮。
- **QSEE**：`/dev/qseecom` 501,0，system:drmrpc 0660，`tee_device`；伴生 `qsee_ipc_irq_spss`（509,0，`vendor_qsee_ipc_irq_spss_device`）、`sp_keymaster_ssr`（234,3，`vendor_sp_keymaster_ssr_device`）。
- 离线闸门：`build-bsp-tools.sh --clean` 重编 3 个静态 ELF，qemu 冒烟 20 项全 PASS。

## 第八轮在线实测补充（2026-12-22 23:50，手机插 Windows PC，adb root）
- **binderfs 私有实例**：`mount binder <dir> -t binder`（选项 `rw,relatime,max=1048576`）后内核自动创建 `binder`(484,5)/`binder-control`(484,4)/`hwbinder`(484,6)/`vndbinder`(484,7) 四节点；SELinux 类型自动继承既有 `binder_device/hwbinder_device/vndbinder_device`，无需新 CIL 类型。私有节点 0600 root:root（系统实例 hwbinder/vndbinder/binder 为 0666），非 root 打开需在 sidecar init 阶段 chmod 或按 uid 映射授权。
- **pivot_root**：root shell 内 bind-mount 成功后 `pivot_root` 仍 **EINVAL(22)**；切根路径回退 `chroot` + MS_BIND 层叠，不照搬参照的 pivot_root 步骤。
- **节点 open**：`/dev/fuse`、`/dev/kgsl-3d0` 在 root shell 可 open（与宿主 shell 一致；裸 PID1 直开 kgsl 超时的死路结论不变）。
- **传感器料号复核**（对照 `/vendor/lib64/camera` 厂商库）：slot0 0x0582=IMX582 主摄、slot1 0x0596=IMX596 前置、slot2 0x885a=OV64B40 系 64MP 批次备选、slot3 0x02e0=GC02M1 微距；仓内批次变体 OV8856（ultra/超广角）、S5K5E8YX（景深）、IMX563 本机未探测到。
- 探针源码 `probe-priv.c` 新增 `binderfs_node` 枚举（getxattr `security.selinux` + rdev major/minor + mode），真机结构化 JSON 回收；离线闸门 20 项 PASS，probe-priv BuildID `aeacc541343b6315c425d773781388ca17568f27`。

## bionic 属性区 ABI 复核（离线，本机 A17 libc.so）
- 被测 devlibs libc.so（BuildID `48c4b183...`，aarch64 not stripped）；入口 `__system_property_area_init` → `SystemProperties::AreaInit`。
- 反汇编 `prop_area::map_fd_ro`：头 +8 magic `0x504f5250`（"PROP"）、+12 version `0xfc6ed0ab`，**与 dijun 参照常量一致**，可沿用 `dijun_prop_area.h`。
- 面积/头长/值长/初始占用属 dijun 内部仿真布局，随合成区构造按源码偏移自检；详见快照 `bsp/PROP-ABI-VERIFY.md`。

## 视口桥协议契约（离线 munch 化，2026-12-22 23:00）
- `profiles/xiaomi/munch/viewport/munch_vp_proto.h`：提取参照 AVP4/ATCH/DJMD/AVSY/DJSC 契约，面板按本机 1080×2400 / stride 4352 / 120Hz 8.333ms 落定；帧消息 72B、触摸帧 32B、BH 56B、VSync SHM 64B、sidecar 帧头 24B。
- `viewport/munch_vp_selftest.c` + 静态 aarch64 ELF `tools/munch_vp_selftest`：qemu 下 20 项检查全 PASS（尺寸/偏移、DJMD pack/extract 往返、SCM_RIGHTS 帧收发、VSync 发布计数）；已纳入 `build-bsp-tools.sh --clean` 一键闸门。
- 分配器裁剪：本机无 `/dev/dma_heap`，帧槽位先走 `/dev/ion`，其次 memfd 兜底；首期 LINEAR（drm8 已验证），AFBC 白名单对接时按本机 DPU/gralloc 复核。
- G4 宿主桥落地设计：`viewport/ROUTE1-G4-BRIDGE.md`（线程模型、4 槽生命周期、复用 hybris 已验证 mp_* DRM 层、VSync SHM/触摸回灌、离线可编 vs 必须上机边界、风险待办）。

## 第九轮离线落地（2026-12-23，G4 桥核心 + 骨架）
- 桥核心 `munch_vp_bridge.h/.c`：4 槽状态机（FREE/QUEUED/PRESENTED/RELEASED）、帧校验（尺寸/stride 对齐/format 白名单/LINEAR modifier）、round-robin 分配、丢旧帧保最新、统计计数、VSync SHM 相位发布、触摸帧解码；不依赖 DRM/线程/厂商库。
- 宿主桥线程骨架 `tools/munch_viewport_bridge.c`：accept/reader/present/touch/vsync 五线程 + DRM/触摸 ops 挂钩表；host gcc `-fsyntax-only` 干净。
- **Host 侧 VSync 去 OH 化**：参照桥靠 `OH_NativeVSync`（`libnative_vsync.z.so`）驱动 120Hz 相位；本骨架改由纯 POSIX 定时器线程（真机可换 DRM vblank wait）发布 SHM，host 桥不再 `dlopen` 任何 OH native 库。
- 自测追加 16 项桥核心检查（分配/占满/四类非法帧拒绝/丢旧计数/上屏发布/释放复用/触摸解码/坏 magic），闸门 **36 项 0 失败**；桥核心已与 selftest 链接进 `build-bsp-tools.sh` 一键闸门。
- 未上机：socket accept 实战、SCM_RIGHTS 真机收发、fence wait、PRIME 导入、pageflip、uinput 注入；这些在宿主域对接 drm8 已验证的 ION/PRIME/KMS 通路时填 ops 表。
- 硬阻塞：消费侧 HAP/ETS 工具链 + OH NDK + 供体 `.z.so` 未就绪前，桥只能到"接收外部注入帧并上屏"的桩阶段；host 桥本身已不依赖 OH native。

## 容器根盘 APEX/linkerconfig 引导映射（对照 `anco_early_setup.c`，离线分析）
- 静态 APEX：参照 `/system/apex_static/<mod>` → `/apex/<mod>`（bind+remount ro，失败回退 symlink）；munch 把 runtime/art/compos/media/npumanager/uwb/virt/vndk 等抽成静态目录或 erofs 微镜像进 sidecar 根盘。
- linkerconfig：**本机 `/system/etc/linkerconfig` 不存在**，运行时文件在 `/linkerconfig/ld.config.txt`（276K），根盘引导从该运行时文件取，不照搬参照路径。
- apex-info-list.xml 从本机 `/apex/apex-info-list.xml` 抽；bionic 运行库用本机 A17 副本（devlibs 闭包基线 60 个已在持久卷）。

## 落地修订（对照 dijun）
1. 放弃完整 PID1 容器形态；走 sidecar 模型：共享宿主 PID/USER，仅独立挂载命名空间 + cgroup2 冻结。
2. 去掉 BPF_CGROUP_DEVICE 守卫，节点控制靠权限位 + SELinux。
3. 存储桥用 MS_BIND/普通 fuse；属性区 magic/version 已对本机 A17 bionic 复核一致。
4. pivot_root 不可用 → 切根回退 chroot + MS_BIND 层叠。
5. G1 权限通道已通；剩余硬阻塞是 G5（OH NDK + 供体 .z.so + HAP/ETS 工具链）与 G4（视口桥对接已通 ION/PRIME/KMS scan-out）。

## 第二轮精读补充（已修订）
- 参照桥宿主侧原需 `dlopen(libnative_vsync.z.so)` 取 OH_NativeVSync；**本 munch 落地已剥离该依赖**，VSync 相位由定时器/vblank 兜底，G5 不再把宿主桥 native 库列为前置。
- 帧通路：宿主 4 槽 DMA-BUF+acquire_fence → viewport.sock；HAP napi 收帧封 56B BufferHandle(`DJMD`) 进 OHNativeWindow。
- IPC：24B 头 SOCK_SEQPACKET + SCM_RIGHTS + SO_PEERCRED，魔数 DJSC，max 16 FD / 64K；协议头可复用，路径改 munch。
- 设备配方 `device.yaml` 已起草并过 builder schema 校验：`docs/route1/bsp/profiles/xiaomi/munch/device.yaml`；完整拆解文档在持久卷 `build/bsp-munch/`。

## VYG-AL00 donor 全量包审计（2026-12-23，离线）
- **样本**：VYG-AL00 / AL30（Mate 80 Pro 系列）dbankcdn 全量 BASE；cust `207.0.0.130(C00)`、system `207.0.0.070`、versionCode 20700130，2026-12-02 打包。
- **版本/API 判定**：官方清单 Mate 80 基线 `6.0.0.130(SP8…)` 起即 HarmonyOS 6 / API23；本包 `207.0.0.130` 对应 **HarmonyOS 7.0.0.130**，**运行时 API ≥23 ≥ 本工程 NDK API20**，满足"NDK 头 ≤ 运行时"硬约束，方向正确可入库。
- **解包链路**：`update.bin` 无标准 `0x55AA5AA5` 子块头，为 hisi 私有 manifest 容器；用 `SimomYung/unpack_huawei_package` 解析 65 组件表，按偏移/大小抽出 5 个 EROFS（system/chip_prod/sys_prod/vendor/anco_hmos）。
- **三件套已定位并核架构**：`libace_napi.z.so`（platformsdk）、`libace_ndk.z.so`（顶层）、`libsurface.z.so`（chipset-sdk-sp 真实库）；5 个已抽库全部 `ELF 64-bit aarch64 stripped`，NEEDED 闭包已列。
- **待办**：成批抽视口/napi 依赖库跑 `check_oh_closure.py` 全量闭包；定位 `OH_ArkUI_*`/`OH_NativeXComponent_*` 归属库（候选 `libace_compatible_components.z.so`/`libace_engine_pa_ark.z.so`/`libarkruntime.so`）；入库前五项审计回填。完整实测见快照 `profiles/xiaomi/munch/ROUTE1-DONOR-HMOS-OTA.md`。

## 源码快照（20261223 r39，当前基线）
- `route1-src-20261223-r39.tar.gz`（307345B，101 文件），sha256 `31bdea45e2f46e4ca25dad5080cd3ea2e61b03d206900294dcc0dca8fb40d7e8`；CDN 短链待上传。
- 含 bsp/（device.yaml、HARDWARE.md、PROP-ABI-VERIFY.md、viewport/ 协议头+自测+桥核心+G4 桥设计、fs 脚本、sidecar-services.cfg、SELinux cil 占位、探针/sidecar/宿主桥/napi 骨架源码、构建/打包脚本、hap-signer 11 源文件 + `gen-test-certs.sh`）+ hybris/ 桥接源码 + 拆解文档；`MANIFEST.sha256` 清单可逐项校验。
- 不含 devlibs 厂商 .so、工具链、内核头、内核副本（按 REBUILD.md 从持久卷保留或真机重拉）；测试私钥 `certs/` 不入库。
- r38 基线（已被取代）：303733B/100 文件，sha `4119038cbd2fcc324f38ef1fb7bd0194ef91a62a59aa2a580ee52718bbaf403a`。
- r37 基线（已被取代）：262991B/89 文件，sha `d54943835065cb66d274f5521a5186fb09703e19d10cff78e8aace77b1d38933`。

## 硬约束
不回退 A14/A15 LineageOS/crDroid；不走 GSI/DSU；不用双槽 B 位或覆盖替换；
产物/工具链/头文件只放持久卷，禁 /tmp；上机走 fastboot boot 临时盘，不动原厂分区。
