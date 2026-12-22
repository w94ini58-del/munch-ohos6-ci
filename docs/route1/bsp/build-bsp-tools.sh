#!/bin/bash
# munch R1 BSP 特权工具一键离线构建（sidecar 引导骨架 + 特权探针）
#
# 产物（全部落在持久卷 build/bsp-munch/tools/，不碰 /tmp、不依赖 /usr apt）：
#   munch_sidecar_init   sidecar 引导骨架（静态 aarch64，可 --selftest 冒烟）
#   probe-priv          真机 root 下特权/命名空间/能力探针（静态 aarch64）
#
# 用法：
#   bash build-bsp-tools.sh          # 增量
#   bash build-bsp-tools.sh --clean  # 清空产物重编
set -euo pipefail

B=/home/user/harmony-munch
source "$B/toolchain/setup-env.sh"

TOOLS="$B/build/bsp-munch/tools"
LOG="$B/logs"
QEMU="$B/toolchain/qemu/x/usr/bin/qemu-aarch64-static"
GCC=aarch64-linux-gnu-gcc
CFLAGS="-static -O2 -Wall -Wextra -D_GNU_SOURCE"

mkdir -p "$TOOLS" "$LOG"
[ "${1:-}" = "--clean" ] && rm -f "$TOOLS/munch_sidecar_init" "$TOOLS/probe-priv"

echo "[1/4] 编译 munch_sidecar_init"
$GCC $CFLAGS -o "$TOOLS/munch_sidecar_init" "$TOOLS/munch_sidecar_init.c"
aarch64-linux-gnu-strip -s "$TOOLS/munch_sidecar_init"

echo "[2/4] 编译 probe-priv"
$GCC $CFLAGS -o "$TOOLS/probe-priv" "$TOOLS/probe-priv.c"
aarch64-linux-gnu-strip -s "$TOOLS/probe-priv"

echo "[3/4] qemu 冒烟（sidecar --selftest）"
"$QEMU" "$TOOLS/munch_sidecar_init" --selftest | tee "$LOG/sidecar-selftest.out"
grep -q '"selftest":"PASS"' "$LOG/sidecar-selftest.out" || { echo "致命：sidecar selftest 未 PASS"; exit 1; }

echo "[4/4] 产物校验"
file "$TOOLS/munch_sidecar_init" "$TOOLS/probe-priv"
ls -l "$TOOLS/munch_sidecar_init" "$TOOLS/probe-priv"
echo "OK: BSP 工具离线构建完成"
