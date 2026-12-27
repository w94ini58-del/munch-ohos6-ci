# route3 — 独立 OpenHarmony 路线 PID1 / 桩 / 打包器（munch / Redmi K40S）

本目录是路线3（独立开机进 OH 用户态，只复用 Android 内核与驱动，不经 Android 框架/壳 APK）的
**自研源码、桩源码、打包/闭包脚本与进度文档**。当前仍在真机 bring-up 中，非可直接刷机的成品。

## 目录
- `route3-init.c`、`munch_drm_present.c/.h`：静态 PID1 初始化器与 DRM/KMS 上屏探针（主机侧编译目标 aarch64）。
- `munch_*.c/.S/.map`：各 LD_PRELOAD 桩（at/osacct/hi-log/trace/游戏解析/GLES/haptoken/rspatch/触摸/UI 探针）。
- `mk-route3-img.py`：把内嵌 OH erofs 的 LZMA-alone initramfs 打进 boot.img（仅 Python 标准库）。
- `closure-check.sh`：递归 NEEDED 闭包遍历，标出部署集缺失库。
- `stubbuild/`：桩源码与版本脚本（含历史 `.bak`）。
- `fix/`、`inspect-sb/`、`inspect-sl/`：补丁桩与 HAP 模块配置样本。
- `erofs-lib64-full.txt` 等：部署在库清单 / donor 库清单。
- `doc-route3-README.md`：长周期进展与踩坑记录；`STATUS-checkpoint-r297.md`：最新复工节点。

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

## 现状（见 STATUS-checkpoint-r297.md）
宿主 `com.ohos.sceneboard` 子进程能被 appspawn 拉起，但拿不到 samgr/501(AppMgr) 代理，
未 AttachApplication，11s `LIFECYCLE_TIMEOUT` 被 SIGKILL；foundation 在回收后析构期次生 SIGSEGV。
