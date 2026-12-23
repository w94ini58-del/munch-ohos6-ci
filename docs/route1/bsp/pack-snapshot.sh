#!/bin/bash
# R1（munch sidecar）源码快照打包：把 BSP 骨架 + hybris 桥接源码 + 拆解文档打成离线可重建快照。
# 产物落持久卷 build/dl/，禁 /tmp；不含 devlibs 厂商 .so、工具链、内核头、内核副本（见 REBUILD.md）。
set -euo pipefail

B=/home/user/harmony-munch
STAMP="${STAMP:-20261222}"
SNAP="route1-snapshot-$STAMP"
STAGE="$B/build/$SNAP"
DL="$B/build/dl"
BSP="$B/build/bsp-munch"
HYB_SNAP="$B/build/hybris-snapshot-20261222/hybris"

rm -rf "$STAGE"
mkdir -p "$STAGE/bsp" "$STAGE/hybris" "$STAGE/docs"

# 1) BSP 源码（剔除可重建的静态 ELF 与日志）
mkdir -p "$STAGE/bsp/profiles"
cp -a "$BSP/README.md" "$STAGE/bsp/"
cp -a "$BSP/PROP-ABI-VERIFY.md" "$STAGE/bsp/"
cp -a "$BSP/build-bsp-tools.sh" "$BSP/pack-snapshot.sh" "$STAGE/bsp/"
cp -a "$BSP/selinux" "$BSP/vendor" "$BSP/manifest" "$STAGE/bsp/"
cp -a "$BSP/profiles/xiaomi" "$STAGE/bsp/profiles/"
# 壳 APK 构建产物（apk/dex/class）属可重建产物，不入源码快照
rm -rf "$STAGE/bsp/profiles/xiaomi/munch/shell/build"
# tools 只带源码，不带静态二进制
mkdir -p "$STAGE/bsp/tools"
cp -a "$BSP/tools/"*.c "$STAGE/bsp/tools/"
cp -a "$BSP/tools/"*.h "$STAGE/bsp/tools/" 2>/dev/null || true
cp -a "$BSP/tools/"*.py "$STAGE/bsp/tools/" 2>/dev/null || true
# hap-signer 主机侧签名工具源码（排除 build/ 产物与 certs/ 测试私钥）
mkdir -p "$STAGE/bsp/tools/hap-signer"
cp -a "$BSP/tools/hap-signer/"*.c "$BSP/tools/hap-signer/"*.h "$STAGE/bsp/tools/hap-signer/"
cp -a "$BSP/tools/hap-signer/gen-test-certs.sh" "$STAGE/bsp/tools/hap-signer/"

# 2) 已 curated 的 hybris 桥接源码快照
cp -a "$HYB_SNAP/." "$STAGE/hybris/"

# 3) 拆解方案文档
cp -a "$BSP/ROUTE1-CONTAINER-PLAN-munch.md" "$STAGE/docs/"

# 4) REBUILD 说明
cat > "$STAGE/REBUILD.md" <<'EOF'
# munch R1 sidecar 源码快照（20261222）

> 路线 1：OH 运行时作为 sidecar 跑在仍在运行的 Android 宿主上；GPU/EGL/gralloc/合成交宿主。
> 设备：Redmi K40S / munch / SM8250-AC / Adreno 650 / Android 17 / 内核 4.19.325-cip135-st19。

## 目录

- `bsp/` —— munch BSP 骨架：device.yaml、HARDWARE.md、fs 挂载/EROFS 脚本、sidecar/探针源码、构建脚本
- `hybris/` —— hybris-bridge 桥接库与探针源码（含 include/src/tools/manifest）
- `docs/ROUTE1-CONTAINER-PLAN-munch.md` —— 路线 1 拆解、G1–G6 缺口、真机实测结论

## 持久卷约定（冷启后先恢复环境）

- `$B=/home/user/harmony-munch`；工具链 `$B/toolchain/`，内核头 `$B/hdr/`，产物 `$B/build/`，日志 `$B/logs/`
- 禁止在 `/tmp`、`/usr` 存工具链/头/产物（周期清空）

```bash
export PATH=$B/toolchain/bin:$PATH
bash $B/toolchain/setup-env.sh
```

## 重建

```bash
# BSP 工具（sidecar 骨架 + 特权探针）
bash $B/build/bsp-munch/build-bsp-tools.sh --clean

# hybris 桥接库 / probe-gfx（devlibs 厂商 .so 不在快照内，按 hybris/manifest/DEVLIB-MANIFEST.txt 从真机 adb pull）
cd $B/build/hybris
bash build-hybris-munch.sh --clean
python3 preflight.py --binary probe-gfx

# OH .so 链接闭包审计（NDK 在位时由 build-bsp-tools.sh 第 7 步自动跑；0 泄漏）
python3 $B/build/bsp-munch/tools/check_oh_closure.py
```

## 不在快照内（需从持久卷保留或真机重拉）

- devlibs 厂商 .so（60 个，清单见 `hybris/manifest/DEVLIB-MANIFEST.txt`）
- 交叉工具链、内核 uapi 头、内核副本、probe 根盘
- 上游参照 `paeonia-core/`、`ref-paeonia/`（可重新 clone）
EOF

# 5) 清单 sha256
( cd "$STAGE" && find . -type f ! -name MANIFEST.sha256 -print0 | sort -z | xargs -0 sha256sum ) > "$STAGE/MANIFEST.sha256"

# 6) 打包
mkdir -p "$DL"
OUT="$DL/route1-src-$STAMP.tar.gz"
tar -C "$B/build" -czf "$OUT" "$SNAP"
sha256sum "$OUT" > "$OUT.sha256"

echo "OK: $OUT"
cat "$OUT.sha256"
echo "快照文件数: $(find "$STAGE" -type f | wc -l)"
