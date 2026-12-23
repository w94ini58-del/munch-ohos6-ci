# munch（Redmi K40S）硬件矩阵 — R1 sidecar 路线

> 事实来源：2026-12-22 真机 Magisk root 在线探针 + `getprop` + `dumpsys` + drm8/gfx 系列上机记录。
> 状态标注：**实测**＝已在本机真机/离线门禁中确认；**TBD**＝需手机在线采集或编译阶段确认。
> 参照 dijun（XRING O1 / 6.18.67 + 自写全套内核驱动）是另一档；本表只列 munch 现有 Android 宿主上的可用事实。

## 1. 平台与内核

| 子系统 | 事实 | 状态 | 备注 |
|---|---|---|---|
| 设备 | Redmi K40S，codename `munch`，型号 `22021211RC`，SN `21181a0d` | 实测 | 平台 `kona`，arm64-v8a |
| SoC | Qualcomm SM8250-AC，骁龙 870（kona） | 实测 | `ro.board.platform=kona`，`ro.soc.model=SM8250` |
| CPU | 1× Cortex-A77 @2.96GHz（cpu7）+ 3× Cortex-A77 @2.42GHz（cpu4-6）+ 4× Cortex-A55 @1.80GHz（cpu0-3） | 实测 | cpufreq 三档 max：cpu0 1804800、cpu4 2419200、cpu7 3187200；governor schedutil |
| 出厂系统 | HyperOS `OS4.0.31.0.XEOCNXM`，Android 17（SDK 37），release-keys | 实测 | `ro.debuggable=0`，`ro.secure=1`，SELinux **Enforcing** |
| 内核 | `4.19.325-cip135-st19-Extreme++Gaming-HyperOS-BMW-gfcf366797808` | 实测 | 厂商/定制内核；另立 6.6 mainline 备胎线（kbuild/），未亮屏 |
| 根权限 | Magisk root，`u:r:magisk:s0`，`uid=0/gid=0`，CapEff `0x1ffffffffff` | 实测 | 含 SYS_ADMIN/CHROOT/CHOWN/MKNOD/SETUID/PTRACE；**CAP_BPF(39) 未置** |
| Bootloader | unlocked，`verifiedbootstate=orange`，A/B 槽 | 实测 | 探针一律 `fastboot boot` 临时引导，不写原厂分区 |

## 2. 命名空间 / 内核能力（G1 判定，root 下实测）

| 能力 | 结果 | 结论 |
|---|---|---|
| `unshare(CLONE_NEWNS)` | OK | 独立挂载命名空间可用（sidecar 主路径） |
| `unshare(CLONE_NEWNET)` | OK | 新网络命名空间可用（可选） |
| `unshare(CLONE_NEWUTS)` | OK | UTS 命名空间可用 |
| `unshare(CLONE_NEWUSER)` | **EINVAL**，`CONFIG_USER_NS` off | 不能建用户命名空间 |
| `unshare(CLONE_NEWPID)` | **EINVAL**，`CONFIG_PID_NS` off | 不能建 PID 命名空间 → 放弃完整 PID1 容器形态，改 sidecar 模型 |
| binderfs 挂载 | OK（`CONFIG_ANDROID_BINDERFS=y`） | 私有 binderfs 可建节点；私有实例节点类型沿用既有 `binder_device/hwbinder_device/vndbinder_device`，无需新 CIL 类型；节点默认 0600 root:root（系统实例为 0666），非 root 访问需 init 时 chmod，见 §3.1 |
| bind-mount | OK | 目录绑定挂载可用（存储桥主路径） |
| pivot_root | **EINVAL(22)**（root shell 实测，bind-mount 已成功后） | 不能用 pivot_root 切根；sidecar 根盘装配回退 `chroot` + MS_BIND 层叠，不依赖 pivot_root |
| cgroup2 freezer | OK | `/sys/fs/cgroup`，`cgroup.freeze` 可写，熄屏冻结可用 |
| cgroup device 控制器 | **未置**（`CONFIG_CGROUP_DEVICE` off） | BPF_CGROUP_DEVICE 白名单不可用；设备访问控制改靠权限位 + SELinux |
| FUSE passthrough | `/dev/fuse` root shell 可 open；passthrough 参数缺失（无 `parameters/passthrough`、无 `max_stack_depth`） | 仅普通 fuse；回退 MS_BIND 直通或普通 fuse |
| EROFS | config.gz 标注 off，但 `/apex/*.erofs` loop 挂载实测成功 | sidecar 镜像优先 erofs loop，失败回退 ext4/f2fs 目录 |
| `/dev/ion` | 在，主 10,61；**无 `/dev/dma_heap`** | 沿用已验证 ION/PRIME 路径 |

## 3. GPU / 显示 / 内存分配

| 子系统 | 事实 | 节点 / 驱动 | 状态 | 备注 |
|---|---|---|---|---|
| GPU | Adreno 650（kona） | `/dev/kgsl-3d0`，system:system 503,0，666；kgsl 厂商驱动 | 实测 | 宿主 shell 内 `eglInitialize=1`，`GL_RENDERER=Adreno 650` |
| GPU 裸 PID1 路径 | 裸 initramfs PID1 内 open kgsl **ETIMEDOUT(110)**，连带 EGL_BAD_ALLOC | — | 实测（死路） | 缺整条厂商 GPU 上电链路；该直开线已判死，不再回头 |
| 显示 DRM | 1080×2400，msm-drm-kona | `/dev/dri/card0`（226,0）、`/dev/dri/renderD128`（226,128），root:graphics 666 | 实测 | drm8 链路 PASS：ION dma-buf→PRIME→ADDFB2→SETCRTC→PAGE_FLIP→WAIT_VBLANK，屏上七彩色带+顶部渐变 |
| 分辨率 / DPI | 1080×2400；density 440（2.75），物理 xDpi 394.705 / yDpi 394.307 | `dumpsys display` | 实测 | density 440；物理密度约 395 dpi |
| 刷新率 | 60 / 90 / 120 Hz，默认 mode2 120Hz | 三 mode（1=60, 2=120, 3=90） | 实测 | HDR 类型 2/3/4；max luminance 420 nits |
| 挖孔 / 圆角 | 顶部居中挖孔，top inset 80px（x 513–567，宽 54px）；圆角半径 106px | DisplayCutout | 实测 | 挖孔居中，与屏摄一致 |
| DMA-BUF 分配 | ION 为主，无 dma_heap | `/dev/ion` | 实测 | 视口桥帧槽位先对齐 ION/PRIME，不依赖 dma_heap |
| 触摸回灌 | `/dev/uinput`，uhid:uhid 10,223，0660 | `uhid_device` | 实测节点 | 参照视口桥经 `viewport_touch.sock` 回灌 |

### 3.1 节点 SELinux 上下文（`ls -Z` 实测，2026-12-22）

| 节点 | object_r 类型 |
|---|---|
| `/dev/ion` | `ion_device` |
| `/dev/kgsl-3d0` | `gpu_device` |
| `/dev/dri/card0`、`/dev/dri/renderD128` | `graphics_device` |
| `/dev/uinput` | `uhid_device` |
| `/dev/fuse` | `fuse_device` |
| `/dev/goodix_fp` | `fingerprint_device` |
| `/dev/nq-nci` | `nfc_device` |
| `/dev/sensors` | `sensors_device` |
| `/dev/adsprpc-smd` | `vendor_qdsp_device` |
| `/dev/ipa` | `vendor_ipa_dev` |
| `/dev/qseecom`（501,0，system:drmrpc 0660） | `tee_device` |
| `/dev/qsee_ipc_irq_spss`（509,0） | `vendor_qsee_ipc_irq_spss_device` |
| `/dev/sp_keymaster_ssr`（234,3） | `vendor_sp_keymaster_ssr_device` |
| 相机 `/dev/video*`、`/dev/v4l-subdev*`、`/dev/media*`、`/dev/cvp` | `video_device` |
| `/dev/ccid_bulk`、`/dev/ccid_ctrl` | `device` |
| 系统 binderfs `/dev/binderfs/binder`（484,1，0666） | `binder_device` |
| 系统 binderfs `/dev/binderfs/binder-control`（484,0，0600） | `binder_device` |
| 系统 binderfs `/dev/binderfs/hwbinder`（484,2，0666） | `hwbinder_device` |
| 系统 binderfs `/dev/binderfs/vndbinder`（484,3，0666） | `vndbinder_device` |
| 私有 binderfs 实例节点（实测 484,4–7，0600 root:root） | 同上三类既有类型，自动继承 |

> 私有 binderfs（`mount binder <dir> -t binder`，选项 `rw,relatime,max=1048576`）挂载后内核自动创建 `binder`/`binder-control`/`hwbinder`/`vndbinder` 四个节点，SELinux 类型与系统实例一致；`binder_logs` 目录类型 `binderfs_logs`。私有实例节点权限位 0600，区别于系统实例 hwbinder/vndbinder/binder 的 0666；sidecar 若以非 root 身份打开需在 init 阶段 `chmod 0666` 或按 uid 映射授权。

> sidecar CIL 占位规则按上述既有类型对齐；自研服务域 `munch_sidecar_init/viewport_bridge/freezer_daemon` 需在 BSP 注册时显式 `allow` 对应设备类型。

### 3.2 视口桥协议契约（离线 munch 化，`viewport/munch_vp_proto.h`）

参照 dijun viewport 桥（4 槽 DMA-BUF + acquire_fence + 240Hz 触摸回灌 + OH NativeVSync），已按 munch 真机参数裁剪出离线契约，离线自测 20 项全 PASS（qemu aarch64）。

| 契约项 | munch 取值 / 布局 | 备注 |
|---|---|---|
| 帧槽位 | 4 槽，`ANCO_VP_MAX_SLOTS=4` | DMA-BUF + acquire_fence 零拷贝 |
| 视口帧消息 | `munch_vp_wire_msg_t` 72B，魔数 `AVP4` | SOCK_SEQPACKET + SCM_RIGHTS（≤16 FD / 64K） |
| 触摸帧 | `munch_vp_touch_frame_t` 32B，魔数 `ATCH` | 经 `viewport_touch.sock` 回灌 `/dev/uinput` |
| BufferHandle | 56B OHOS BH，`reserve[0]=DJMD`，reserve[1..2]=modifier 高低 32 位 | 离线自测 pack/extract 往返 PASS |
| VSync SHM | 64B 对齐，魔数 `AVSY`，120Hz 周期 8,333,333ns | 宿主发布相位，sidecar 读相位 |
| sidecar 帧头 | 24B，魔数 `DJSC`，version 0x0001 | 核心/音频/RIL/相机等子系统复用 |
| 帧缓冲区分配 | **无 `/dev/dma_heap`**，先 `/dev/ion`，其次 memfd 兜底 | 不照搬参照的 `dma_heap/system` |
| 落地格式 | 首期 LINEAR modifier；AFBC 白名单须对接时按本机 DPU/gralloc 复核 | drm8 已验证 LINEAR scan-out |
| Socket 落点 | `/data/virt_service/ipc_run/{viewport,viewport_consumer,viewport_touch,ime}.sock`；VSync SHM `vsync_phase.shm` | 运行目录由 `munch_sidecar_init` 建立 |

> 待对接：宿主桥仍需 `dlopen(libnative_vsync.z.so)`（OH native 子集，G5 前置）；视口桥尚未对接本机已通的 ION/PRIME/KMS scan-out（G4）。

## 4. 调制解调 / 连接 / 外设（2026-12-22 在线回填）

> R1 首期 OH 不直驱下列子系统，先由 Android 宿主管；表格记录后续 sidecar 桥接要映射的节点/守护进程。

| 子系统 | 平台事实 | 节点 / 守护进程（ps 实测） | 状态 | 备注 |
|---|---|---|---|---|
| Modem / RIL | Qualcomm modem（Q6 固件在 modem 分区） | `qcrild`（×2）；`/dev/ipa`（`vendor_ipa_dev`）；`rmnet_data0..6` + `rmnet_ipa0` + `rmnet_mhi0` | 实测 | 数据通道 IPA；侧车服务 `ril_modem` 映射 qcrild |
| 相机 | Qualcomm ISP（msm_camera） | `cameraserver`、`android.hardware.camera.provider@2.4-service_64`；V4L2 映射见下 | 实测 | 首期借宿主相机；NV12 DMA-BUF 按需桥接 |
| 音频 | QDSP6 / ADSP（audio DSP） | `audioserver`、`android.hardware.audio.service`、`adsprpcd`、`uaudio_svc`；`/dev/adsprpc-smd`（`vendor_qdsp_device`） | 实测 | `/proc/asound` 无 ALSA 卡可见；音频经 ADSP 子系统 RPC |
| WiFi | **QCA6390（WCN6855）**，Wi-Fi 6，2.4G/5G，max 1200 Mbps；驱动 `cnss_pci`，平台节点 `b0000000.qcom,cnss-qca6390` | 固件 `/vendor/firmware/wlan/qca_cld/{WCNSS_qcom_cfg.ini,qca6390,qca6490}`；接口 `wlan0`/`p2p0`/`wifi-aware0`；`cnss-daemon` running | 实测 | 2026-12-23 真机复核：`/sys/class/net/wlan0/device/uevent` PCI_ID `17CB:1101`，subsys `17CB:0108`，OF_FULLNAME `/soc/qcom,pcie@1c00000/pcie0_rp/cnss_pci`；qca6490 为备用 bundle；DT 节点 cnss-qca6390 |
| 蓝牙 | QCA6390 集成 BT，LE Audio SWB，A2DP/HFP/ASHA/BAP 全开 | 平台节点 `vendor:bt_qca6390`；`bluetooth_a/b` 分区；`btpower` | 实测 | 固件节点随 modem 子系统加载 |
| NFC | **带 NFC**，NXP NQ 方案 | `/dev/nq-nci`（`nfc_device`）；`nqnfc_2_0_hal_service`（running）；`ro.nfc.port=I2C` | 实测 | 之前“批次无 NFC”猜测已排除；secure NFC 开启 |
| 指纹 | 屏下 goodix | `/dev/goodix_fp`（`fingerprint_device`）；`ro.boot.fpsensor=goodix`，`ro.hardware.fp.vendor=fpc,goodix` | 实测 | 首期不接入 OH；goodix 驱动 |
| 传感器 | 加速度/陀螺/光线/距离/皮肤温 | `/dev/sensors`（`sensors_device`）；`dumpsys sensorservice` 117 项条目 | 实测 | sensors HAL 经宿主 |
| USB | dwc3-qcom，gadget/host 双角色 | `at_usb0/1/2`、`mtp_usb`、`usb-ffs`、`usb_accessory`、`btpower` | 实测 | 6.6 备胎线卡在 USB gadget；R1 走宿主 USB 不受影响 |
| 存储 | UFS（kona） | UFS 设备节点；`/data` f2fs | 实测 | 分区表与只读保护清单见 device.yaml `safety`；不重格式化宿主数据分区 |
| 电源/充电 | Qualcomm PMIC PM8250；BQ2597x 双充 | `/sys/class/power_supply/`：`battery`、`bms`、`bq2597x-master`、`bq2597x-slave`、`dc`、`main`、`pc_port`、`usb` | 实测 | 无充电旁路电路；当前电量 100%，温度 16.8°C；首期交宿主电源管理 |

### 4.1 相机 V4L2 节点映射（`/sys/class/video4linux/*/name` 实测）

| 节点 | name | 用途 |
|---|---|---|
| `video0` | `cam-req-mgr` | 相机请求管理器 |
| `video1` | `cam_sync` | 同步/围栏 |
| `video32`、`video33` | （空名） | cvp/捕获相关未命名节点 |
| `media0`、`media1` | media 控制器 | — |
| `cvp` | cvp 视频处理 | — |
| `v4l-subdev0` | `cam-cpas` | CPAS |
| `v4l-subdev1` | `cam-isp` | ISP |
| `v4l-subdev2..7` | `cam-csiphy-driver` | 6× CSI PHY |
| `v4l-subdev8` | `cam-actuator-driver` | 对焦马达 |
| `v4l-subdev9..12` | `cam-sensor-driver` | 4× 传感器；槽位/ID 见下表（dmesg `CAM-SENSOR Probe success` 实测） |
| `v4l-subdev13..16` | `cam-eeprom` | 4× 传感器 OTP 校准 EEPROM |
| `v4l-subdev17..19` | `cam-flash-dev` | 3× 补光灯/闪光灯 |
| `v4l-subdev20` | `cam-icp` | ISP 后处理 |
| `v4l-subdev21` | `cam-jpeg` | JPEG 编码 |
| `v4l-subdev22` | `cam-fd` | 人脸检测 |

#### 传感器槽位 / ID 实测（dmesg `CAM-SENSOR Probe success`）

| slot | 从机地址 | sensor_id | 料号（对照 `/vendor/lib64/camera` 厂商库） | 角色 |
|---|---|---|---|---|
| 0 | 0x20 | 0x0582 | IMX582（`com.qti.sensor.munch_imx582.so`，wide 批次） | 主摄 |
| 1 | 0x20 | 0x0596 | IMX596（`com.qti.sensor.munch_imx596.so`，front 批次） | 前置 |
| 2 | 0x6c | 0x885a | OV64B40 系（`com.qti.sensor.munch_ov64b40.so`，64MP wide 批次；ID→料号待驱动 ID 表终核） | 主摄（批次备选） |
| 3 | 0x6e | 0x02e0 | GC02M1（`com.qti.sensor.munch_gc02m1.so`，macro 批次） | 微距 |

> 厂商库同时在仓但本机未探测到的批次变体：OV8856（`ov8856`，ultra/超广角批次）、S5K5E8YX（`umi_sunny_s5k5e8yx_depth`，景深批次）、IMX563（`imx563.so`）；同型号 EEPROM/actuator 按厂牌（ofilm/sunny/aac）出多份 `.so/.bin`，属批次差异。料号→硬件角色的最终映射以 vendor DT / sensor 驱动 ID 表为准。

## 5. 分区与 BYOF 素材（实测）

| 分区 / 素材 | 事实 | 状态 |
|---|---|---|
| system / vendor / system_ext / product / odm | erofs 只读挂载 | 实测 |
| bootchain（绝不下刷） | `xbl_a/b`、`xbl_config_a/b`、`abl_a/b`、`aop_a/b`、`boot_a/b`、`vendor_boot_a/b`、`dtbo_a/b`、`vbmeta_a/b`、`vbmeta_system_a/b`、`devcfg_a/b`、`featenabler_a/b`、`imagefv_a/b`、`cdt`、`ddr`、`metadata` | 实测（by-name） |
| 只读保护分区 | `persist`、`persistbak`、`modem_a/b`、`modemst1/2`、`keymaster_a/b`、`keystore`、`vm-keystore`、`apdp`、`dip`、`secdata`、`devinfo`、`frp`、`misc`、`cmnlib_a/b`、`cmnlib64_a/b`、`multiimgqti_a/b`、`multiimgoem_a/b`、`oem_misc1`、`countrycode`、`cust` | 实测（by-name） |
| `/apex` | tmpfs + loop erofs；runtime/art/compos/media/npumanager/uwb/virt/vndk v30/v31 等 | 实测 |
| bionic libc | `/apex/com.android.runtime/lib64/bionic/libc.so` | 实测；属性区 ABI 须对本机 A17 libc 复核，不套 OS4.0.5.0 常量 |
| linkerconfig | 运行时 `/linkerconfig/ld.config.txt`（276K）；`/system/etc/linkerconfig` 不存在 | 实测 |
| `/vendor/lib64` | 824 个库 | 实测（devlibs 闭包基线 60 个已拉持久卷） |
| `/vendor/etc/sidecar` | 不存在，需自建 | 实测 |
| 数据分区 | `/data` 106G，可用 97G；sidecar 大根盘 erofs 拟放 `/data/munch-ext/` | 实测 |

## 6. 剩余待采集 / TBD 清单

1. ~~WiFi 芯片具体型号与固件文件名~~ **已闭环**：QCA6390（WCN6855），固件 `/vendor/firmware/wlan/qca_cld/qca6390/`，见 §4。
2. ~~相机 ISP 字符设备名与 `/dev` 完整节点清单；`/dev/qseecom` SELinux 类型~~ **已闭环**：V4L2 映射见 §4.1，qseecom=`tee_device`（501,0）。4 颗传感器 slot/ID 已采（§4.1 表）；具体料号与角色映射待 vendor DT / sensor 驱动复核。
3. ~~binderfs 私有挂载后的节点 SELinux 上下文与现有域~~ **已闭环**：私有实例节点自动继承既有 `binder_device/hwbinder_device/vndbinder_device` 类型，详见 §3.1；残留项仅为私有节点 0600 → 非 root 打开的授权方式在 sidecar init 落地时确定。
4. ~~属性区 `__properties__` ABI 常量~~ **已闭环**：对本机 A17 libc.so 反汇编复核，magic `0x504f5250`、version `0xfc6ed0ab` 与参照一致；见 `PROP-ABI-VERIFY.md`。面积/头长/值长/初始占用随合成区构造按偏移自检。
