# 路线 1：容器套 Android —— munch 进展记录（2026-12-22）

## 选型
复核三条路线后，用户选定 **路线 1**：保留可运行的 Android 宿主，OH 运行时作 sidecar/容器启动，
缓冲交宿主 compositor 合成，GPU 由宿主管；参照 PaeoniaOS/core 源码借鉴落地。

## 参照架构（PaeoniaOS，实测仅 dijun / Xiaomi 15S Pro）
- 宿主特权启动器 `dijun_anco_ns_init.c`：clone(NEWPID/NEWNS/NEWUTS/NEWNET)、私有 binderfs、
  子根盘 pivot_root、cgroup2 freezer、veth 接入 netns、sec_mux 目录 root:1000。
- 容器内自带 Android 17 最小根盘，`anco_early_setup.c` 铺设 APEX/linkerconfig。
- 视口桥 `dijun_anco_viewport_bridge.c`：OH NativeVSync + DMA-BUF/fence 零拷贝 + Unix socket。
- 板级 `.prop`/SELinux/TEE DRM 在外部 `PaeoniaOS-Devices/*-bsp`，构建在 `PaeoniaOS/builder`；
  参照实现把启动器作为 post-fs-data 的 `/vendor/bin/` 特权服务拉起。

## munch 现状
- 已有：DRM/KMS 裸 ioctl 上屏真机 PASS（drm8）；60 个厂商 DSO 闭包加载；gralloc mapper 自举；
  离线复编译闸门通过；完整重建包 v2 已备份（见仓库根 cdn.txt / latest.txt）。
- 缺口：G1 特权通道（无 root，shell uid=2000）；G2 容器 rootfs 素材；G3 munch BSP；
  G4 显示 HDI 桥；G5 OH 6.x 用户态构建链；G6 侧车 IPC/挂载守卫移植。

## 本轮离线产出
- `docs/route1/bsp/`：munch BSP 目录骨架与 `.prop` 占位（字段待在线采集回填）。
- `docs/route1/tools/probe-priv.c`：特权/命名空间探针源码；离线 aarch64 静态编译通过，
  qemu 冒烟输出 JSON 正常。上机逐项探测 caps/unshare/binderfs/bind+pivot_root/cgroup2/chown/
  /dev/fuse/kgsl 的 errno，用于界定 G1 卡点。
- 完整拆解文档 `ROUTE1-CONTAINER-PLAN-munch.md` 在持久卷 `build/bsp-munch/` 与项目目录，
  随下一个完整包归档。

## 第二轮精读补充
- 宿主桥自身就要 `dlopen(libnative_vsync.z.so)`：G5 的 OH native 子集是宿主桥前置，不只服务 OH UI。
- 帧通路：宿主 4 槽 DMA-BUF+acquire_fence → viewport.sock；HAP napi 收帧封 56B BufferHandle(`DJMD`) 进 OHNativeWindow，
  零拷贝；触摸→uinput；通知/分享/剪贴板走 ime.sock；相机借 NV12 DMA-BUF。
- sidecar step1 入 v1 cgroup `/dev/frz`、`/dev/pids` 并 unshare(NEWNS)+MS_SLAVE；step2 私有 cgroup2 + BPF device 白名单
  （需 CAP_BPF/SYS_ADMIN；v1 层级要宿主 init 预挂）。挂载产物为 core/cam/modem/npu/uwb/TEE 六份只读 EROFS，munch 暂缺。
- 属性区复刻 OS4.0.5.0 bionic libc ABI；munch 为 A17，需对本机 libc.so 重新核对常量。
- IPC 契约：24B 头 SOCK_SEQPACKET + SCM_RIGHTS + SO_PEERCRED，魔数 DJSC，max 16 FD / 64K，目录 `/dev/unix/socket/dijun`；协议头可复用，路径改 munch 段。
- core 仓不含任何 `.rc`；特权服务注册在外部 builder/bsp。stock 无 root 的 shell 无法起命名空间/binderfs/cgroup，
  落地要么取 root，要么产出把特权服务编进 vendor/system 的定制镜像（builder+签名+SELinux 放行）。

## 硬约束
不回退 A14/A15 LineageOS/crDroid；不走 GSI/DSU；不用双槽 B 位或覆盖替换；
产物/工具链/头文件只放持久卷，禁 /tmp；上机走 fastboot boot 临时盘，不动原厂分区。
