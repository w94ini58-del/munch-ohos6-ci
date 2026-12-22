# 路线 1：容器套 Android —— munch 进展记录（2026-12-22）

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

## 落地修订（对照 dijun）
1. 放弃完整 PID1 容器形态；走 sidecar 模型：共享宿主 PID/USER，仅独立挂载命名空间 + cgroup2 冻结。
2. 去掉 BPF_CGROUP_DEVICE 守卫，节点控制靠权限位 + SELinux。
3. 存储桥用 MS_BIND/普通 fuse；属性区对本机 A17 bionic libc 复核 ABI。
4. G1 权限通道已通；剩余硬阻塞是 G5（OH native 子集 + HAP 工具链）与 G4（视口桥对接已通 ION/PRIME/KMS scan-out）。

## 第二轮精读补充
- 宿主桥自身就要 `dlopen(libnative_vsync.z.so)`：G5 的 OH native 子集是宿主桥前置。
- 帧通路：宿主 4 槽 DMA-BUF+acquire_fence → viewport.sock；HAP napi 收帧封 56B BufferHandle(`DJMD`) 进 OHNativeWindow。
- IPC：24B 头 SOCK_SEQPACKET + SCM_RIGHTS + SO_PEERCRED，魔数 DJSC，max 16 FD / 64K；协议头可复用，路径改 munch。
- 设备配方 `device.yaml` 已起草：`docs/route1/bsp/profiles/xiaomi/munch/device.yaml`；完整拆解文档在持久卷 `build/bsp-munch/`。

## 源码快照（20261222）
- `route1-src-20261222.tar.gz`（189599B，60 文件），sha256 `32862e67caaa8307e46c38834dd4c5d4ff40e6129f02c65d602170007d174890`
- 含 bsp/（device.yaml、HARDWARE.md、fs 脚本、sidecar-services.cfg、SELinux cil 占位、探针/sidecar 源码、构建/打包脚本）+ hybris/ 桥接源码 + 拆解文档；`MANIFEST.sha256` 清单可逐项校验。
- 不含 devlibs 厂商 .so、工具链、内核头、内核副本（按 REBUILD.md 从持久卷保留或真机重拉）。

## 硬约束
不回退 A14/A15 LineageOS/crDroid；不走 GSI/DSU；不用双槽 B 位或覆盖替换；
产物/工具链/头文件只放持久卷，禁 /tmp；上机走 fastboot boot 临时盘，不动原厂分区。
