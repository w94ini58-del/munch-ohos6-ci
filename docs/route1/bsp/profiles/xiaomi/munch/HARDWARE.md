# munch（Redmi K40S）硬件矩阵 — R1 sidecar 路线

> 事实来源：2026-12-22 真机 Magisk root 在线探针 + `getprop` + drm8/gfx 系列上机记录。
> 状态标注：**实测**＝已在本机真机/离线门禁中确认；**TBD**＝需手机在线采集或编译阶段确认。
> 参照 dijun（XRING O1 / 6.18.67 + 自写全套内核驱动）是另一档；本表只列 munch 现有 Android 宿主上的可用事实。

## 1. 平台与内核

| 子系统 | 事实 | 状态 | 备注 |
|---|---|---|---|
| 设备 | Redmi K40S，codename `munch`，型号 `22021211RC`，SN `21181a0d` | 实测 | 平台 `kona`，arm64-v8a |
| SoC | Qualcomm SM8250-AC，骁龙 870（kona） | 实测 | 骁龙 870 量产平台 |
| CPU | 1× Cortex-A77 @2.96GHz + 3× Cortex-A77 @2.42GHz + 4× Cortex-A55 @1.80GHz | TBD | 频率以 `/proc/cpuinfo` 在线复核 |
| 出厂系统 | HyperOS `OS4.0.31.0.XEOCNXM`，Android 17（SDK 37），release-keys | 实测 | `ro.debuggable=0`，`ro.secure=1`，SELinux **Enforcing** |
| 内核 | `4.19.325-cip135-st19-Extreme++Gaming-HyperOS-BMW-gfcf366797808` | 实测 | 厂商/定制内核；另立 6.6 mainline 备胎线（kbuild/），未亮屏 |
| 根权限 | Magisk root，`u:r:magisk:s0`，CapEff `0x1ffffffffff` | 实测 | 含 SYS_ADMIN/CHROOT/CHOWN/MKNOD/SETUID/PTRACE；**CAP_BPF(39) 未置** |
| Bootloader | unlocked，`verifiedbootstate=orange`，A/B 槽 | 实测 | 探针一律 `fastboot boot` 临时引导，不写原厂分区 |

## 2. 命名空间 / 内核能力（G1 判定，root 下实测）

| 能力 | 结果 | 结论 |
|---|---|---|
| `unshare(CLONE_NEWNS)` | OK | 独立挂载命名空间可用（sidecar 主路径） |
| `unshare(CLONE_NEWNET)` | OK | 新网络命名空间可用（可选） |
| `unshare(CLONE_NEWUTS)` | OK | UTS 命名空间可用 |
| `unshare(CLONE_NEWUSER)` | **EINVAL**，`CONFIG_USER_NS` off | 不能建用户命名空间 |
| `unshare(CLONE_NEWPID)` | **EINVAL**，`CONFIG_PID_NS` off | 不能建 PID 命名空间 → 放弃完整 PID1 容器形态 |
| binderfs 挂载 | OK（`CONFIG_ANDROID_BINDERFS=y`） | 私有 binderfs 可建节点 |
| bind-mount | OK | 目录绑定挂载可用（存储桥主路径） |
| cgroup2 freezer | OK | `/sys/fs/cgroup`，`cgroup.freeze` 可写，熄屏冻结可用 |
| cgroup device 控制器 | **未置**（`CONFIG_CGROUP_DEVICE` off） | BPF_CGROUP_DEVICE 白名单不可用；设备访问控制改靠权限位 + SELinux |
| FUSE passthrough | 节点缺失（无 `parameters/passthrough`、无 `max_stack_depth`） | 仅普通 fuse；回退 MS_BIND 直通或普通 fuse |
| EROFS | config.gz 标注 off，但 `/apex/*.erofs` loop 挂载实测成功 | sidecar 镜像优先 erofs loop，失败回退 ext4/f2fs 目录 |
| `/dev/ion` | 在，主 10,61；**无 `/dev/dma_heap`** | 沿用已验证 ION/PRIME 路径 |

## 3. GPU / 显示 / 内存分配

| 子系统 | 事实 | 节点 / 驱动 | 状态 | 备注 |
|---|---|---|---|---|
| GPU | Adreno 650（kona） | `/dev/kgsl-3d0`，system 666；kgsl 厂商驱动 | 实测 | 宿主 shell 内 `eglInitialize=1`，`GL_RENDERER=Adreno 650` |
| GPU 裸 PID1 路径 | 裸 initramfs PID1 内 open kgsl **ETIMEDOUT(110)**，连带 EGL_BAD_ALLOC | — | 实测（死路） | 缺整条厂商 GPU 上电链路；该直开线已判死，不再回头 |
| 显示 DRM | 1080×2400，msm-drm-kona | `/dev/dri/card0`、`/dev/dri/renderD128`，graphics 666 | 实测 | drm8 链路 PASS：ION dma-buf→PRIME→ADDFB2→SETCRTC→PAGE_FLIP→WAIT_VBLANK，屏上七彩色带+顶部渐变 |
| 刷新 / DPI | 120Hz 候选、dpi 440 候选 | sysfs modes | TBD | 在线核对 `drm` connector modes / 密度 |
| DMA-BUF 分配 | ION 为主，无 dma_heap | `/dev/ion` | 实测 | 视口桥帧槽位先对齐 ION/PRIME，不依赖 dma_heap |
| 触摸回灌 | `/dev/uinput` | TBD | TBD | 参照视口桥经 `viewport_touch.sock` 回灌；节点路径在线采集 |

## 4. 调制解调 / 连接 / 外设（TBD 待在线采集）

> 下列子系统在 R1 首期不要求 OH 直驱，先由 Android 宿主管；表格记录后续 sidecar 桥接要映射的节点/守护进程。

| 子系统 | 平台事实（kona 典型） | 节点 / 守护进程 | 状态 | 备注 |
|---|---|---|---|---|
| Modem / RIL | Qualcomm modem（Q6 固件在 modem 分区） | TBD：`/dev/qemu_bus`/高通中继、ril-daemon | TBD | sidecar 服务清单 `ril_modem` 待按本机 daemon 映射 |
| 相机 | Qualcomm ISP（msm_camera） | TBD：`/dev/kmsg-cam`/cam 节点、cameraserver | TBD | 首期借宿主相机；NV12 DMA-BUF 按需桥接 |
| 音频 | QDSP6 / ADSP（audio DSP） | TBD：`/dev/adsp`、audio HAL、audio_policy_config | TBD | sidecar 音频桥参照 `audio-bt-dac` 骨架 |
| WiFi / 蓝牙 | Qualcomm WCN6850（kona 平台） | TBD：wlan/BT 固件节点、`wpa_supplicant`/`bluetooth` | TBD | 在线核对固件目录与固件名 |
| NFC | munch 是否带 NFC 待核 | TBD | TBD | 部分 K40S 批次无 NFC，先在线 `getprop`/节点确认 |
| 指纹 | 侧边电容指纹（kona 典型） | TBD：`/dev/fp*`/goodix/goodix 驱动 | TBD | 首期不接入 OH |
| 传感器 | 加速度/陀螺/光线/距离 | TBD：`/dev/sensor*`、sensors HAL | TBD | 在线采集 |
| USB | dwc3-qcom，gadget/host 双角色 | TBD：`/dev/usb*`、ttyGS0 | TBD | 6.6 备胎线卡在 USB gadget；R1 宿主 USB 不受影响 |
| 存储 | UFS（kona） | TBD：UFS 设备节点、`/data` f2fs | TBD | `/data` 106G，可用 97G；不重格式化宿主数据分区 |
| 电源/充电 | Qualcomm PMIC（PM8250） | TBD：charger/fuel-gauge 节点 | TBD | 充电旁路百分比 TBD；首期交宿主电源管理 |

## 5. 分区与 BYOF 素材（实测）

| 分区 / 素材 | 事实 | 状态 |
|---|---|---|
| system / vendor / system_ext / product / odm | erofs 只读挂载 | 实测 |
| `/apex` | tmpfs + loop erofs；runtime/art/compos/media/npumanager/uwb/virt/vndk v30/v31 等 | 实测 |
| bionic libc | `/apex/com.android.runtime/lib64/bionic/libc.so` | 实测；属性区 ABI 须对本机 A17 libc 复核，不套 OS4.0.5.0 常量 |
| linkerconfig | 运行时 `/linkerconfig/ld.config.txt`（276K）；`/system/etc/linkerconfig` 不存在 | 实测 |
| `/vendor/lib64` | 824 个库 | 实测（devlibs 闭包基线 60 个已拉持久卷） |
| `/vendor/etc/sidecar` | 不存在，需自建 | 实测 |
| 数据分区 | `/data` 106G，可用 97G；sidecar 大根盘 erofs 拟放 `/data/munch-ext/` | 实测 |

## 6. 待在线采集清单（阶段 1 回填 device.yaml）

1. CPU 各核频率（`/proc/cpuinfo` / `cpufreq`）；display connector modes、刷新率、DPI。
2. Modem/相机/音频/WiFi/BT/NFC/指纹/传感器/USB/电源的设备节点与守护进程名。
3. 分区表（`ls -l /dev/block/by-name`）与只读保护分区清单（persist/modem/nvram/nvdata/nvcfg/protect1/2）。
4. 充电旁路百分比、待机 CPU 预算。
5. `/dev/uinput`、`/dev/fuse`、binderfs 节点权限与 SELinux 上下文。
