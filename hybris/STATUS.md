# Munch (K40S / SM8250-AC) Hybris 移植状态（截至 2026-12-22 夜）

## 已跑通
- DRM/KMS 裸 ioctl 上屏：ION dma-buf → PRIME_FD_TO_HANDLE → ADDFB2 → SETCRTC →
  PAGE_FLIP → WAIT_VBLANK，drm8 真机 PASS（屏上七彩色带 + 顶部渐变，屏摄回传）。
- 厂商 DSO 闭包 60 个（20M raw）在探针 PID1 内 load_batch rc=0；gralloc1 mapper
  进程内自举成功；EGL/GLES 入口符号解析齐备。

## 卡点（事实）
- 探针 PID1 内 `/dev/kgsl-3d0` open ETIMEDOUT(110)，重试 / permissive 均无效；
  `eglInitialize` 返回 EGL_BAD_ALLOC(0x3003)，`gfx_bootstrap rc=-6`。
- 已排除：闭包缺失、mapper 自举、SELinux、开机竞态、固件目录未挂载。
- 对照：Android shell 内同一套厂商库 eglInitialize=1、GL_RENDERER=Adreno 650
  （GPU 已被 SurfaceFlinger 点亮，有完整运行时）。
- 裸 initramfs PID1 缺 GPU 上电链路（PMIC/时钟/固件/属性/binder）；探针层无
  kgsl 源码 / 串口 / root，无法继续定位。

## 参照结论（PaeoniaOS/core）
PaeoniaOS 不是独立 OS：OH 运行时跑在 Android 容器内，由仍在运行的 Android 宿主
持有 GPU/EGL/gralloc/合成；hybris-bridge 含 Mesa PanVK/Turnip 兜底路由。官方自测
仅 Xiaomi 15S Pro（dijun）一台，其余 SoC 均跨设备未验证。
- 路线 1（容器套 Android，有先例）：保留 Android 宿主，OH sidecar 启动，OH 缓冲
  交宿主 composer 合成。
- 路线 2（Mesa Turnip 走 DRM）：若根因是 GPU 未上电 / 固件缺失，Mesa 同样取不到
  GPU，裸加速仍撞同一堵墙。
- 路线 3（CPU 软件渲染 + 已通的 DRM scan-out）：喂 CPU 合成帧可显示静态/动画 UI，
  无硬件加速。

## 完整离线重建包（2026-12-22）
- `munch-ohos-complete-20261222.tar.gz` 228M（238,332,143 B，1600 文件）：
  源码 + devlibs 60 .so + rd-probe 根盘 + kernel.bin + 工具链 deb 缓存 55 个 +
  内核 uapi 头 + paeonia-core 上游 + boot-v56.img 保底回退 + 预编译探针/桥接库 + RESTORE.md。
- CDN `https://aka.doubaocdn.com/s/5GvCkYC3PH`
  sha256 `678c742e276ed1af79d122f0050a52a3a7ff4cafb125526771ac34e3567416fb`
  校验包 `https://aka.doubaocdn.com/s/dkaUzbo3Rm`
- 未入包（可重建）：`toolchain/root`、`usr`、`qemu`、`py`——首次运行由
  `toolchain/setup-env.sh` 从 `deb/` 离线 `dpkg-deb -x` 解包；旧内核实验产物与本轮无关。
- 恢复步骤与目录映射见包内 `RESTORE.md`；纯源码快照见下节。

## 源码快照（2026-12-22）
- 完整源码快照（41 文件，含 munch 定制 .c/.h、覆盖头、脚本、清单、重建说明 REBUILD.md）：
  CDN `https://aka.doubaocdn.com/s/uf14CYYl9h`
  sha256 `f3d6018df8e7c63ac24ff496f975440f2ea2a7b81c51852b0cef7ce4a9751bf5`
  校验包 `https://aka.doubaocdn.com/s/JcBX23X158`
- 持久卷正本：`/home/user/harmony-munch/build/hybris-snapshot-20261222/hybris/`
  与 `/home/user/harmony-munch/build/hybris/`；重建步骤见包内 `REBUILD.md`。
- 厂商库 devlibs（60 .so / 20M）、kernel.bin、rd-probe 根盘不入 Git，按
  `manifest/DEVLIB-MANIFEST.txt` 从真机 /vendor 拉取。

## 镜像 / 日志（CDN 备查）
- gfx5 `boot-probe-gfx5.img` sha256 `fa2e913a5449…` CDN `yDfbD0NFQp`；
  gfx4 `VcNXkDVvNG`；gfx3 `94uSmiCZ3v`；gfx2 `9zuUDUWi0V`；gfx1 `6qMYZrPLrS`。
- 源码 / 对象 / 工具链持久卷：`/home/user/harmony-munch/{toolchain,hdr,build/hybris}`。
  超大 `.c`（gfx-selftest 133K、shim 40K、shim_try 37K、probe-init 22K、probe-gfx 19K、
  munch_gfx 13.7K、munch_drm_present 13.1K、preflight 20K）以快照包为准，未逐文件入库。
