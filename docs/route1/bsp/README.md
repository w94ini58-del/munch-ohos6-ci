# munch BSP 骨架（路线 1：sidecar 套 Android）

Redmi K40S / munch（SM8250-AC / 骁龙 870 / Adreno 650）板级配置位。参照基线 dijun
（Xiaomi 15S Pro / XRING O1），core 仓源码在 `$B/paeonia-core/`，外部只读参照在
`$B/ref-paeonia/{bsp,builder}`。

> 持久卷约定：本目录全部产物位于持久卷 `/home/user/harmony-munch/build/bsp-munch/`。
> 云主机 `/` overlay（含 `/tmp`、`/usr`）会被周期清空，**禁止**在那里存工具链/头/产物；
> 日志落 `$B/logs/`，交叉工具链在 `$B/toolchain/`，内核头在 `$B/hdr/`，构建产物在 `$B/build/`。
> 持久卷旁支：`$B/ohos-sdk-6.0/native/`（OH NDK 6.0.0.47 / API-20：sysroot 头 + aarch64 库 + clang15）、
> `$B/toolchain/erofs-root/`（erofs-utils 1.5）、`$B/toolchain/pylibs/`（lz4/zstd，PYTHONPATH 引入）、`$B/ohos-min/`（现存 donor erofs 镜像）。

## 目录与产物

- `profiles/xiaomi/munch/device.yaml` —— 声明式设备配方（builder schema 校验通过；本轮在线事实已回填，剩余 TBD 见 HARDWARE.md §6）
- `profiles/xiaomi/munch/HARDWARE.md` —— 硬件矩阵：平台/内核能力/GPU/显示/外设/分区素材，标注实测 vs TBD
- `profiles/xiaomi/munch/fs/munch_sidecar_fs.sh` —— sidecar EROFS 暂存吸收、挂载（直挂→loop 回退）、
  FUSE passthrough 探测（不可用回退 MS_BIND/普通 fuse）；`--dry-run` / `--self-test` 离线自测
- `profiles/xiaomi/munch/android-container/` —— 容器 `.prop` 三件套（build/default/prop.default）
- `profiles/xiaomi/munch/viewport/` —— 视口桥协议契约、桥核心、宿主桥骨架、G4/G5 落地设计文档
- `profiles/xiaomi/munch/hap/` —— munch viewport HAP 包布局占位（G5，未编译/未签名）
- `tools/` —— `munch_sidecar_init`（sidecar 引导骨架）、`probe-priv`（特权/命名空间探针）、
  `munch_host_bridge`（宿主桥骨架）、`munch_viewport_napi`（消费侧 napi 骨架 host-test 路径）源码 + 静态二进制；
  `check_oh_closure.py`（OH .so 未定义符号闭包审计，0 泄漏判据）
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
| 显示 | 1080×2400，dpi 440（2.75），60/90/120Hz 默认 120，顶部居中挖孔 80px，圆角 106px |
| 外设 | NFC NXP NQ I2C；指纹 goodix；WiFi `wlan0`/`p2p0` 驱动 cnss_pci；modem qcrild + IPA/rmnet；音频 ADSP；23 个 V4L2 subdev |
| 分区 | bootchain/只读保护分区已按 by-name 实测回填 device.yaml `safety`；不重格式化宿主 /data |

## 剩余 TBD（HARDWARE.md §6）

- WiFi 芯片型号/固件名；相机 ISP 私有节点名；`/dev/qseecom` 与 binderfs 节点 SELinux 类型
- 本机 A17 bionic `libc.so` 属性区 ABI 复核（不套 OS4.0.5.0 常量）

## 复编译

```sh
source "$B/toolchain/setup-env.sh"
bash "$B/build/bsp-munch/build-bsp-tools.sh" --clean
sh   "$B/build/bsp-munch/profiles/xiaomi/munch/fs/munch_sidecar_fs.sh" --self-test "$B/logs/fs-mock"
```

工具链自愈说明：`setup-env.sh` 从 `toolchain/deb/*.deb` 离线恢复；`cpio` 是宿主 amd64 工具，
deb 内落点为 `./bin/cpio`（非 `usr/bin/`），脚本已兼容两处；若闸门报 `cpio 不可用`，
`dpkg-deb -x deb/cpio_*.deb toolchain/root/` 后确保 `toolchain/bin/cpio` 指向可执行文件即可。

erofs 依赖自愈：`toolchain/erofs-root/` 的 erofs-utils 1.5 是 x86-64 动态链接二进制，
非 libc 依赖（`libselinux.so.1` / `liblz4.so.1` / `libpcre2-8.so.0` / `libuuid.so.1`）已随二进制
复制进 `erofs-root/lib/x86_64-linux-gnu/`，`setup-env.sh` 启动时把该目录加进 `LD_LIBRARY_PATH`；
libc/ld 仍留宿主基础库（系统库，清空风险低）。`toolchain/pylibs/` 的 lz4/zstd 为纯 python
wheel，PYTHONPATH 引入即可，不依赖宿主库。
