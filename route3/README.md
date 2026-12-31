# route3 — 独立 OpenHarmony 路线 PID1 / 桩 / 打包器（munch / Redmi K40S）

本目录是路线3（独立开机进 OH 用户态，只复用 Android 内核与驱动，不经 Android 框架/壳 APK）的
**自研源码、桩源码、打包/闭包脚本与进度文档**。当前仍在真机 bring-up 中，非可直接刷机的成品。

## 目录
- `route3-init.c`、`munch_drm_present.c/.h`：静态 PID1 初始化器与 DRM/KMS 上屏探针（主机侧编译目标 aarch64）。
- `munch_oh_gpu_ui.c`：OH_Drawing + Turnip-KGSL 合成 UI 与触摸状态机（r476 源码快照已收录）。
- `munch_*.c/.S/.map`：各 LD_PRELOAD 桩（at/osacct/hi-log/trace/游戏解析/GLES/haptoken/rspatch/触摸/UI 探针）。
- `mk-route3-img.py`：把内嵌 OH erofs 的 LZMA-alone initramfs 打进 boot.img（仅 Python 标准库）。
- `closure-check.sh`：递归 NEEDED 闭包遍历，标出部署集缺失库。
- `stubbuild/`：桩源码与版本脚本；含 r307 hilog、r454 16MB host-log `munch_hilog_all.c`、
  r476 `xattr/munch_xattr_stub.c`、crashlog/parcel_guard/vdiprobe 等当前版本。
- `patches/initcfg/`：r476 当前 init 配置覆盖（`appspawn.cfg` 含 xattr/hilog/at/crashlog `LD_PRELOAD`）；
  不含 WiFi 凭据（`wpa_supplicant.conf` 永不入库）。
- `configs/kernel-r476.config`：从真机 `kernel.bin` 提取的 4.19.325 内嵌配置（离线证据）。
- `STATUS-checkpoint-r297.md`：r297 历史节点；最新状态见 `../docs/route3/STATUS-r476.md`。

## 复用前提（仓库不内置，需自备）
下列机型/闭源输入体积大或受许可约束，未入库：
1. 移植内核 `kernel.bin`；
2. 原厂 boot 基线镜像（`boot-v56.img` 类）与 footer 探针镜像；
3. OH 根盘 `rd/ohos.erofs`（含 donor 闭源库）与编译好的桩 `.z.so`；
4. 交叉工具链：aarch64 静态 gcc / clang-14 NDK + 头文件；
5. 新机型 BSP：display composer、GPU(KGSL/Turnip)、vendor 库、profile、块设备/UDC/renderD 节点。

## 路径与环境变量（可移植，不再写死本机绝对路径）
`mk-route3-img.py` / `closure-check.sh` 优先读环境变量，缺省相对脚本目录：

| 变量 | 作用 | 缺省 |
|---|---|---|
| `ROUTE3_ROOT` | 工程根目录 | 脚本所在目录 |
| `ROUTE3_KERNEL` | 移植内核路径 | `$ROOT/../hybris/kernel.bin` |
| `ROUTE3_BOOT_SRC` | 原厂 boot 基线 | `$ROOT/../dl/boot-v56.img` |
| `ROUTE3_FOOTER` | footer 探针镜像 | `$ROOT/../dl/boot-probe-drm8.img` |
| `ROUTE3_INIT` | PID1 init 二进制 | `$ROOT/route3-init` |
| `ROUTE3_RD` | OH ramdisk 目录 | `$ROOT/rd` |
| `ROUTE3_GZ` | 输出 cpio.gz | `$ROOT/rd-route3.cpio.gz` |
| `ROUTE3_DONOR_LIB` | donor 库根目录 | `$ROOT/build/donor-fw-stage/system/lib64` |
| `ROUTE3_DONOR_EXT` | donor 扩展库目录 | `$ROOT/build/dl/donor-platformsdk-ext` |
| `ROUTE3_MUNCHLIB` | 本地桩库目录 | `$ROOT/build/route3/rd/munchlib` |
| `ROUTE3_EROFSLIST` | erofs 在库清单 | `$HERE/erofs-lib64-full.txt` |
| `ROUTE3_NDK_BIN` / `ROUTE3_READELF` | NDK readelf 目录/可执行 | 工具链 NDK 路径 |

## 编译参考（munch 实测）
```bash
# PID1（静态）
export PATH=<aarch64-toolchain>/bin:$PATH
aarch64-linux-gnu-gcc -O2 -static -w -I <hdr/include> \
  -o route3-init route3-init.c munch_drm_present.c

# 桩（clang-14 + lld，GNU ld 不认 map 版本节点）
clang-14 --target=aarch64-linux-gnu -fPIC -shared -O2 -w -nostdlib \
  -fuse-ld=lld --sysroot=<sysroot> \
  -Wl,--version-script=<map> -o <out.z.so> <stub.c>

# 打包
python3 mk-route3-img.py <out.img> --kernel <kernel.bin> --src <boot-base.img> \
  --init <route3-init> --rd <rd-dir>
```
改 `rd/` 后必须 fresh 打 LZMA-alone；`--reuse-gz` 才复用旧 cpio.gz。

## 现状（r476，详见 `../docs/route3/STATUS-r476.md`）
r476 已把 SettingsData/Hds/Animatronix HSP 注入、app 数据库目录预创建、`user.security` xattr stub、
16 MiB host 日志上限合入源码并完成镜像离线核查；目标是让 SettingsData 与 SceneBoard 的 RDB 打开
不再报 `14800017 / StoreConfig is changed.`，让 SceneBoard 越过 ThemeComponent 的
`com.huawei.hmos.hdscomponent/HdsAestheticComponent` 依赖。真实桌面完整上屏仍待真机验证。
注意：Windows 无人值守当前的 r476–r483 是另一套小镜像构建，推送云主机 r476 前需先对齐。

## 历史快照与未入库内容
r297 完整源码快照 tarball（`munch-route3-source-r297.tar.gz`，SHA256
`10255cbdb93a4c6537410bc9c1067902b132a59d00813d7c203cf111145e7c07`，CDN
https://aka.doubaocdn.com/s/XoYu5UvU56 ）保留作历史存档；r476 完整源码快照包：`K40S_munch_route3_src_r476.tar.gz`（97 项，SHA256 `21f409fd3373eff020a01c5e68f5735eca1179dd41f2586690189fb9056dcff7`，CDN https://aka.doubaocdn.com/s/Mjezg6tDYv ），内含 `route3-init.c`、`munch_oh_gpu_ui.c`、`configs/kernel-r476.config`、全部当前桩源码、initcfg、rd/etc 脚本与 configs；完整 snapshot 不含 README.md。
下列机型/闭源输入仍不入库：`kernel.bin`、原厂 boot 基线、`ohos.erofs`、编译好的 `.z.so`/HAP/HSP、
交叉工具链、华为上游 `base_installer.cpp`/`checker.cpp`、以及任何 WiFi 凭据。
