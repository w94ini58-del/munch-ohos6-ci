# munch BSP 骨架（路线 1：sidecar 套 Android）

Redmi K40S / munch（SM8250-AC / 骁龙 870 / Adreno 650）板级配置位。参照基线 dijun
（Xiaomi 15S Pro / XRING O1），core 仓源码在 `$B/paeonia-core/`，外部只读参照在
`$B/ref-paeonia/{bsp,builder}`。

> 持久卷约定：本目录全部产物位于持久卷 `/home/user/harmony-munch/build/bsp-munch/`。
> 云主机 `/` overlay（含 `/tmp`、`/usr`）会被周期清空，**禁止**在那里存工具链/头/产物；
> 日志落 `$B/logs/`，交叉工具链在 `$B/toolchain/`，内核头在 `$B/hdr/`，构建产物在 `$B/build/`。

## 目录与产物

- `profiles/xiaomi/munch/device.yaml` —— 声明式设备配方（builder schema 校验，TBD 字段待在线回填）
- `profiles/xiaomi/munch/HARDWARE.md` —— 硬件矩阵：平台/内核能力/GPU/显示/外设/分区素材，标注实测 vs TBD
- `profiles/xiaomi/munch/fs/munch_sidecar_fs.sh` —— sidecar EROFS 暂存吸收、挂载（直挂→loop 回退）、
  FUSE passthrough 探测（不可用回退 MS_BIND/普通 fuse）；`--dry-run` / `--self-test` 离线自测
- `profiles/xiaomi/munch/android-container/` —— 容器 `.prop` 三件套（build/default/prop.default）
- `tools/` —— `munch_sidecar_init`（sidecar 引导骨架）、`probe-priv`（特权/命名空间探针）源码 + 静态二进制
- `build-bsp-tools.sh` —— 一键离线交叉编译 + strip + qemu selftest（`--clean` 重编）
- `selinux/`、`vendor/bin/`、`manifest/` —— SELinux delta、特权服务清单、VINTF/privapp 占位

## 已确认事实（2026-12-22 真机 Magisk root 实测）

| 项 | 值 |
|---|---|
| codename / 型号 | munch / 22021211RC，SN 21181a0d，platform `kona` |
| SoC / GPU | SM8250-AC 骁龙 870 / Adreno 650 |
| 内核 | `4.19.325-cip135-st19-Extreme++Gaming-HyperOS-BMW` |
| Android | 17（SDK 37），HyperOS `OS4.0.31.0.XEOCNXM`，SELinux Enforcing |
| root | Magisk，`u:r:magisk:s0`，CapEff `0x1ffffffffff`，CAP_BPF 未置 |
| 命名空间 | NEWNS/NEWNET/NEWUTS OK；**NEWUSER/NEWPID EINVAL**（内核关闭） |
| 容器形态 | 放弃 PID1 隔离容器，走 dijun sidecar：共享宿主 PID/USER，仅 NEWNS + cgroup2 冻结 |
| 存储 | ION `/dev/ion`（10,61），无 `/dev/dma_heap`；FUSE passthrough 节点缺失；EROFS loop 可挂 |
| 上屏 | drm8 KMS 链路 PASS（ION/PRIME/ADDFB2/SETCRTC/PAGE_FLIP/WAIT_VBLANK） |

## 待在线采集（阶段 1 回填 device.yaml / HARDWARE.md §4）

- CPU 频率、display modes/刷新率/DPI；uinput/USB/modem/相机/音频/WiFi/BT/NFC/指纹/传感器节点与守护进程
- 分区表（`/dev/block/by-name`）与只读保护分区；充电旁路百分比
- 本机 A17 bionic `libc.so` 属性区 ABI 复核（不套 OS4.0.5.0 常量）

## 复编译

```sh
source "$B/toolchain/setup-env.sh"
bash "$B/build/bsp-munch/build-bsp-tools.sh" --clean
sh   "$B/build/bsp-munch/profiles/xiaomi/munch/fs/munch_sidecar_fs.sh" --self-test "$B/logs/fs-mock"
```
