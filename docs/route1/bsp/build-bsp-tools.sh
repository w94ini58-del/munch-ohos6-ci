#!/bin/bash
# munch R1 BSP 特权工具一键离线构建（sidecar 引导骨架 + 特权探针）
#
# 产物（全部落在持久卷 build/bsp-munch/tools/，不碰 /tmp、不依赖 /usr apt）：
#   munch_sidecar_init   sidecar 引导骨架（静态 aarch64，可 --selftest 冒烟）
#   probe-priv          真机 root 下特权/命名空间/能力探针（静态 aarch64）
#   munch_vp_selftest   视口桥协议/状态机自测（静态 aarch64）
#   munch_viewport_napi 消费侧 napi 骨架 host-test 路径（静态 aarch64，不引用 OH NDK）
#   libmunch_viewport.z.so 消费侧 OH .so（NDK 链接；仅 NDK 在位时产出，闭包审计 0 泄漏）
#
# 用法：
#   bash build-bsp-tools.sh          # 增量
#   bash build-bsp-tools.sh --clean  # 清空产物重编
set -euo pipefail

B=/home/user/harmony-munch
source "$B/toolchain/setup-env.sh"

TOOLS="$B/build/bsp-munch/tools"
VP="$B/build/bsp-munch/profiles/xiaomi/munch/viewport"
LOG="$B/logs"
QEMU="$B/toolchain/qemu/x/usr/bin/qemu-aarch64-static"
GCC=aarch64-linux-gnu-gcc
STRIP=aarch64-linux-gnu-strip
HOST_GCC=gcc
CFLAGS="-static -O2 -Wall -Wextra -D_GNU_SOURCE -std=c11"

mkdir -p "$TOOLS" "$LOG"
[ "${1:-}" = "--clean" ] && rm -f "$TOOLS/munch_sidecar_init" "$TOOLS/probe-priv" "$TOOLS/munch_vp_selftest" "$TOOLS/munch_host_bridge" "$TOOLS/munch_viewport_napi" "$TOOLS/vp_link_probe" "$TOOLS/libmunch_viewport.z.so" "$TOOLS/libmunch_nw.so" && rm -rf "$TOOLS/hap-signer/build"

echo "[1/7] 编译 munch_sidecar_init"
$GCC $CFLAGS -o "$TOOLS/munch_sidecar_init" "$TOOLS/munch_sidecar_init.c"
$STRIP -s "$TOOLS/munch_sidecar_init"

echo "[2/7] 编译 probe-priv"
$GCC $CFLAGS -o "$TOOLS/probe-priv" "$TOOLS/probe-priv.c"
$STRIP -s "$TOOLS/probe-priv"

echo "[3/7] 编译视口桥协议自测 munch_vp_selftest"
$GCC $CFLAGS -I"$VP" -o "$TOOLS/munch_vp_selftest" "$VP/munch_vp_selftest.c" "$VP/munch_vp_bridge.c"
$STRIP -s "$TOOLS/munch_vp_selftest"

echo "[4/7] 编译宿主桥骨架 munch_host_bridge + 消费侧 napi 骨架 munch_viewport_napi（host-test 路径）"
$GCC $CFLAGS -I"$VP" -I"$B/hdr/include" -o "$TOOLS/munch_host_bridge" \
    "$TOOLS/munch_viewport_bridge.c" "$TOOLS/vp_drm_mp.c" "$TOOLS/vp_touch_uinput.c" \
    "$VP/munch_vp_bridge.c" "$VP/munch_drm_present.c"
$STRIP -s "$TOOLS/munch_host_bridge"
$GCC $CFLAGS -DMUNCH_HOST_VIEW_TEST -I"$VP" -o "$TOOLS/munch_viewport_napi" \
    "$TOOLS/munch_viewport_napi.c" "$VP/munch_vp_bridge.c"
$STRIP -s "$TOOLS/munch_viewport_napi"
$GCC $CFLAGS -I"$VP" -o "$TOOLS/vp_link_probe" "$TOOLS/vp_link_probe.c" "$TOOLS/munch_ion_alloc.c"
$STRIP -s "$TOOLS/vp_link_probe"

echo "[5/7] fs 脚本自测（EROFS 暂存/解析/挂载/fuse 探测/设备节点桥接 dry-run）"
FSMOCK="$B/build/mock-fs-selftest"
rm -rf "$FSMOCK"; mkdir -p "$FSMOCK"
sh "$B/build/bsp-munch/profiles/xiaomi/munch/fs/munch_sidecar_fs.sh" --self-test "$FSMOCK" | tee "$LOG/fs-selftest.out"
grep -q "MUNCH_SIDECAR_FS_SELFTEST_PASS" "$LOG/fs-selftest.out" || { echo "致命：fs 脚本 selftest 未 PASS"; exit 1; }
rm -rf "$FSMOCK"

echo "[6/7] qemu 冒烟（sidecar / viewport 协议 / 宿主桥骨架 / napi 骨架）"
"$QEMU" "$TOOLS/munch_sidecar_init" --selftest | tee "$LOG/sidecar-selftest.out"
grep -q '"selftest":"PASS"' "$LOG/sidecar-selftest.out" || { echo "致命：sidecar selftest 未 PASS"; exit 1; }
"$QEMU" "$TOOLS/munch_vp_selftest" | tee "$LOG/vp-selftest.out"
grep -q '"selftest":"PASS"' "$LOG/vp-selftest.out" || { echo "致命：viewport selftest 未 PASS"; exit 1; }
"$QEMU" "$TOOLS/munch_host_bridge" --selftest | tee "$LOG/host-bridge-selftest.out"
grep -q '"selftest":"PASS"' "$LOG/host-bridge-selftest.out" || { echo "致命：宿主桥骨架 selftest 未 PASS"; exit 1; }
"$QEMU" "$TOOLS/munch_viewport_napi" --selftest | tee "$LOG/napi-selftest.out"
grep -q '"selftest":"PASS"' "$LOG/napi-selftest.out" || { echo "致命：napi 骨架 selftest 未 PASS"; exit 1; }
"$QEMU" "$TOOLS/vp_link_probe" --selftest | tee "$LOG/link-probe-selftest.out"
grep -q '"selftest":"PASS"' "$LOG/link-probe-selftest.out" || { echo "致命：链路探针 selftest 未 PASS"; exit 1; }

echo "[7/7] OH NDK 链接闭包审计（NDK 在位才跑；缺失则 skip）"
OH_CLANG="$B/ohos-sdk-6.0/native/llvm/bin/aarch64-unknown-linux-ohos-clang"
OH_SYS="$B/ohos-sdk-6.0/native/sysroot"
OH_LIB="$OH_SYS/usr/lib/aarch64-linux-ohos"
if [ -x "$OH_CLANG" ] && [ -d "$OH_LIB" ]; then
  "$OH_CLANG" --sysroot "$OH_SYS" -I"$VP" -D__OHOS__ -fPIC -c "$TOOLS/munch_viewport_napi.c" \
      -o "$LOG/oh-napi.o"
  "$OH_CLANG" --sysroot "$OH_SYS" -shared -fPIC -o "$TOOLS/libmunch_viewport.z.so" \
      "$LOG/oh-napi.o" "$OH_LIB/libace_napi.z.so" "$OH_LIB/libace_ndk.z.so" "$OH_LIB/libnative_window.so"
  rm -f "$LOG/oh-napi.o"
  python3 "$TOOLS/check_oh_closure.py" "$TOOLS/libmunch_viewport.z.so"
else
  echo "  [skip] OH NDK 不在持久卷，跳过 OH .so 链接与闭包审计"
fi

echo "[7b/9] Android NDK 宿主窗口包装层 libmunch_nw.so（路径甲；NDK 在位才编，缺失则 skip）"
NDK_BIN="${MUNCH_NDK_BIN:-$B/toolchain/ndk/android-ndk-r27c/toolchains/llvm/prebuilt/linux-x86_64/bin}"
if [ -x "$NDK_BIN/aarch64-linux-android35-clang" ]; then
  "$NDK_BIN/aarch64-linux-android35-clang" --target=aarch64-linux-android35 \
      -fPIC -shared -O2 -Wall -Wextra -I"$TOOLS" \
      -Wl,-z,max-page-size=16384 \
      -Wl,-z,common-page-size=16384 \
      -o "$TOOLS/libmunch_nw.so" "$TOOLS/munch_nw_bridge.c" \
      -lnativewindow -landroid -llog -lEGL -lGLESv2
  echo "  [ok] libmunch_nw.so 产出（JNI: attach/detach/renderSolid/isAttached）"
else
  echo "  [skip] Android NDK 不在持久卷，跳过 libmunch_nw.so 编译"
fi

echo "[8/9] 编译主机侧 HAP 签名工具 munch_hap_signer（x86 主机 gcc，仅 libc，不链 OpenSSL/zlib）"
SIG="$TOOLS/hap-signer"
mkdir -p "$SIG/build/test"
$HOST_GCC -O2 -Wall -Wextra -std=c11 -I"$SIG" -o "$SIG/build/munch_hap_signer" \
    "$SIG/dijun_hap_signer.c" "$SIG/cms_pkcs7.c" "$SIG/codesign_block.c" \
    "$SIG/profile_gen.c" "$SIG/sha256_p256.c" "$SIG/zip_inflate_hap.c"
# 优雅降级自测：空/最小 zip 必须走 verify_err 分支退出，不得崩溃/段错误
: > "$SIG/build/test/empty.hap"
"$SIG/build/munch_hap_signer" --in "$SIG/build/test/empty.hap" --verify-codesign-struct-only 2>"$LOG/hap-signer-deg.out" || true
grep -qE "verify_err|signer_err" "$LOG/hap-signer-deg.out" || { echo "致命：hap-signer 优雅降级未命中错误分支"; exit 1; }

# 签名成功分支离线闭环：测试链 -> 签最小 HAP -> 完整链验真 -> 篡改负向
if command -v openssl >/dev/null 2>&1; then
  echo "  [8/9] 生成离线自测 P-256 测试链（自签测试 CA，禁止上真机）并跑签名/验真闭环"
  bash "$SIG/gen-test-certs.sh" >"$LOG/hap-certs-gen.out" 2>&1 || { echo "致命：测试证书链生成失败"; exit 1; }
  TESTDIR="$SIG/build/test/unsig"
  rm -rf "$TESTDIR"; mkdir -p "$TESTDIR/libs/arm64-v8a"
  cp "$TOOLS/libmunch_viewport.z.so" "$TESTDIR/libs/arm64-v8a/"
  cat > "$TESTDIR/module.json" <<'JSON'
{
  "module": { "name": "entry", "type": "entry" },
  "bundleName": "com.munch.viewport",
  "bundleType": "app"
}
JSON
  (cd "$TESTDIR" && zip -r -q ../test-unsigned.hap .)
  "$SIG/build/munch_hap_signer" --in "$SIG/build/test/test-unsigned.hap" \
      --out "$SIG/build/test/test-signed.hap" --cert-dir "$SIG/certs" \
      --apl normal --profile-type release --bundle-name com.munch.viewport \
      >"$LOG/hap-sign-sign.out" 2>&1 || { echo "致命：最小 HAP 签名失败"; exit 1; }
  grep -q "SIGN_OK" "$LOG/hap-sign-sign.out" || { echo "致命：签名未命中 SIGN_OK"; exit 1; }
  "$SIG/build/munch_hap_signer" --in "$SIG/build/test/test-signed.hap" \
      --verify-only --cert-dir "$SIG/certs" >"$LOG/hap-sign-verify.out" 2>&1 || { echo "致命：完整验真失败"; exit 1; }
  grep -q "VERIFY_OK" "$LOG/hap-sign-verify.out" || { echo "致命：完整验真未命中 VERIFY_OK"; exit 1; }
  # 负向：翻转 native lib 一字节，codesign 哈希/merkle 必须失配并拒绝
  cp "$SIG/build/test/test-signed.hap" "$SIG/build/test/test-tampered.hap"
  python3 - "$SIG/build/test/test-tampered.hap" <<'PY'
import struct, sys
p = sys.argv[1]; b = bytearray(open(p,'rb').read())
pos = 0
while True:
    pos = b.find(b"PK\x03\x04", pos)
    if pos < 0: break
    nlen = struct.unpack("<H", b[pos+26:pos+28])[0]
    elen = struct.unpack("<H", b[pos+28:pos+30])[0]
    name = b[pos+30:pos+30+nlen]
    if name.startswith(b"libs/") and name.endswith(b".z.so"):
        b[pos+30+nlen+elen] ^= 0xFF; break
    pos += 1
open(p,'wb').write(b)
PY
  if "$SIG/build/munch_hap_signer" --in "$SIG/build/test/test-tampered.hap" \
        --verify-only --cert-dir "$SIG/certs" >"$LOG/hap-sign-tamper.out" 2>&1; then
    echo "致命：篡改 native lib 后验真竟然通过（codesign 未生效）"; exit 1
  fi
  grep -qE "verify_err" "$LOG/hap-sign-tamper.out" || { echo "致命：篡改负向未命中 verify_err"; exit 1; }
  echo "  [8/9] 签名/验真/防篡改闭环通过"
else
  echo "  [skip] openssl 不在环境，跳过测试链生成与签名闭环自测"
fi

echo "[9/9] 产物校验"
file "$TOOLS/munch_sidecar_init" "$TOOLS/probe-priv" "$TOOLS/munch_vp_selftest" "$TOOLS/munch_host_bridge" "$TOOLS/munch_viewport_napi" "$TOOLS/libmunch_nw.so" "$SIG/build/munch_hap_signer"
ls -l "$TOOLS/munch_sidecar_init" "$TOOLS/probe-priv" "$TOOLS/munch_vp_selftest" "$TOOLS/munch_host_bridge" "$TOOLS/munch_viewport_napi" "$TOOLS/libmunch_nw.so" "$SIG/build/munch_hap_signer"
# 16 KB ELF 对齐检查（仅动态共享库；静态探针/可执行不属官方 arm64-v8a 库检查范围）
if [ -x "$TOOLS/check_elf_align.py" ]; then
  python3 "$TOOLS/check_elf_align.py" "$TOOLS/libmunch_nw.so" || { echo "致命：libmunch_nw.so 未通过 16 KB ELF 对齐检查"; exit 1; }
fi
echo "OK: BSP 工具离线构建完成"
