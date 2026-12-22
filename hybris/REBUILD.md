# munch（K40S / SM8250-AC / Adreno 650）hybris 源码快照 — 重建说明

快照日期：2026-12-22。对应真机阶段：drm8 上屏链路 PASS；接合探针 gfx1→gfx5 卡在
`eglInitialize EGL_BAD_ALLOC`（kgsl open ETIMEDOUT 110）。详见 `hybris/STATUS.md`。

## 1. 目录约定（持久卷，禁止 /tmp、/usr）

- `$B=/home/user/harmony-munch`
- 工具链：`$B/toolchain/`（`aarch64-linux-gnu-gcc-11.4.0`，`bin/` 下有 readelf/nm/objdump）
- 内核 uapi 头：`$B/hdr/include/`（含 `drm/*.h`、`linux/msm_kgsl.h`）
- 本快照源码：`$B/build/hybris/`（归档副本在 `build/hybris-snapshot-20261222/hybris/`）
- 上游参照：`$B/paeonia-core/`（clone of https://github.com/PaeoniaOS/core.git）
- 设备厂商库（devlibs，60 个 .so，20M，**不在本快照内**）：`$B/build/hybris/devlibs/`，
  清单见 `manifest/DEVLIB-MANIFEST.txt`；需从真机 `/vendor/lib64`、`/vendor/lib64/egl`、
  `/vendor/lib64/hw` 按清单 `adb pull` 补齐。
- 内核副本 `kernel.bin`（51,433,480B）与 `rd-probe/` 根盘不在快照内，从持久卷保留。

## 2. 恢复编译环境（冷启 ~38s，离线）

```bash
export PATH=$B/toolchain/bin:$PATH
bash $B/toolchain/setup-env.sh
```

## 3. 构建 libdijun_hybris.so（桥接库）

```bash
cd $B/build/hybris
bash tools/build-hybris-munch.sh          # 增量；--clean 清空重编
```

脚本做五件事：由设备 `libGLESv2_adreno.so` 现算 GLES 符号表 → overlay 头替换符号数 →
生成跳板池 → 编译上游 `hybris-bridge` 各 .c/.S + 本地 munch 适配 → 链接 `libdijun_hybris.so`
→ 闭包未定义符号审计。

## 4. 构建探针二进制（probe-gfx）

```bash
cd $B/build/hybris
# 先编 gfx 自举 TU（main 改名避免与探针 main 冲突）
aarch64-linux-gnu-gcc -O2 -static -Dmain=gfx_selftest_main \
  -I$B/hdr/include -I. -c gfx-selftest.c -o _gs.o
# 链接探针
aarch64-linux-gnu-gcc -O2 -static -I$B/hdr/include -I. \
  -o probe-gfx probe-gfx.c _gs.o munch_gfx.c munch_drm_present.c \
  munch_ion_alloc.c munch_bionic_host_shim.c \
  $(ls *.o | grep -v munch_musl_compat | grep -v _gs.o | tr '\n' ' ') \
  -ldl -lpthread -lgcc_eh -lm
# 离线预检（退出码 0 = 可上机）
python3 preflight.py --binary probe-gfx
```

## 5. 打镜像

```bash
cp -a probe-gfx rd-probe/init && chmod +x rd-probe/init
python3 tools/mk-probe-img.py <out.img> --kernel ./kernel.bin --init ./probe-gfx --rd ./rd-probe
```

newc(cpio)+gzip，再由 `pack-boot.py` 封 boot.img；内核必须同尺寸 51,433,480B，不符从
`build/dl/boot-v56.img` 重抽。

## 6. 上机与回传（Windows 侧）

- adb/fastboot：`C:\Program Files (x86)\小陈工作室\XiaoChenTool\tool\`
- 探针盘走 NCM gadget `ncm.usb0`（VID:PID `1d6b:0104`），设备 `192.168.42.1/24`，
  HTTP `:8080 GET /log`；宿主配 `192.168.42.2/24`。ACM ttyGS0 不可用。
- 探针 hold 约 300s 后自动 `reboot` 回 Android，期间 adb/fastboot 不可见属正常。

## 7. 快照文件分组

- `src/`：munch 定制 C/头 + 生成的 `.inc`（`.inc` 可由 `tools/gen_gles_syms_munch.py` 重生）。
- `src-overlay/`：桥接 lazy_loader / dual_router / musl_shim 本地覆盖（二选一，勿同时链）。
- `include/`：overlay 头（符号数已按实测替换）。
- `tools/`：构建/预检/打镜像/闭包审计脚本。
- `manifest/`：设备厂商库清单（DT_NEEDED 闭包）。
- `docs/`：构建记录、接合计划、完整状态结论。

## 8. 已知卡点（勿重复踩）

- 裸 PID1 探针内 `/dev/kgsl-3d0` open `ETIMEDOUT(110)`，连带 `eglInitialize` 失败；
  已排除闭包缺失、mapper 自举、SELinux、开机竞态、固件目录挂载。根因属裸环境缺 GPU
  上电链路（PMIC/时钟/固件/属性/binder），探针层无 kgsl 源码/串口/root 定位不动。
- 参照 PaeoniaOS 架构：OH 跑在 Android 容器内复用宿主 GPU，裸 initramfs 自起 GPU 是错层。
  路线排序见 `hybris/STATUS.md`。
