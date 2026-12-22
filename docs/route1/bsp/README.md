# munch BSP 骨架（路线 1：容器套 Android）

参照外部 `PaeoniaOS-Devices/<vendor>-<soc>-bsp` 目录约定，为 Redmi K40S / munch 预留板级配置位。
参照基线是 dijun（Xiaomi 15S Pro / XRING O1），本机未克隆外部 bsp 仓，以下均为占位骨架，
字段待手机在线采集后回填。

## 目录

- `profiles/xiaomi/munch/android-container/` —— 容器 `.prop` 三件套（build/default/prop.default）
- `selinux/` —— SELinux delta（cil 片段、独立域、最小授权），对应 dijun `selinux_delta_*.cil`
- `vendor/bin/` —— 宿主特权原生服务清单（ns_init / sidecar_init / viewport_bridge / lease_ctl），
  对应 dijun `/vendor/bin/dijun_*` 与 `post-fs-data` 启动条目
- `manifest/` —— VINTF manifest fragment、privapp 权限 XML、设备节点/白名单清单

## 已确认的 munch 事实（待复核回填）

| 项 | 值 |
|---|---|
| codename | munch |
| model | 22021211RC |
| SoC | SM8250-AC（骁龙 870），platform `kona` |
| GPU | Adreno 650 |
| 内核 | 4.19.325-cip131-st15-perf+ |
| Android | 17 |
| 屏 | 1080×2400 |
| bootloader | unlocked，verifiedbootstate=orange |
| root | 无（shell uid=2000，su 空返回）——路线 1 首要硬门槛 |

## 待在线采集（阶段 1）

- 内核配置：`CONFIG_FUSE_PASSTHROUGH`、binderfs、cgroup2 freezer、user namespace、BPF cgroup device
- 设备节点：`/dev/kgsl-3d0`、`/dev/dri/*`、`/dev/dma_heap/*`、`/dev/ion`、`/dev/uinput`、UDC 名称
- 板级 sysfs：充电/功耗/音频/相机节点（对照 dijun `smart_chg` 等路径）
- /system、/apex、/vendor 清单（容器 rootfs 素材与 DT_NEEDED 闭包基线）
