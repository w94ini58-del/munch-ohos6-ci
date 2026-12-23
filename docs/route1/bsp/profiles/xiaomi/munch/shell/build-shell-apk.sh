#!/bin/bash
# 最小宿主壳 APK 打包（路径甲，完整离线链：aapt2 + javac + d8 + zip + zipalign + apksigner）。
#
# 产物：shell/build/munch-ohos-shell.apk（含 classes.dex + lib/arm64-v8a/libmunch_nw.so）
#
# 前置（持久卷，离线，由 setup-env.sh 登记）：
#   - JDK17（javac/keytool）、android.jar、build-tools(aapt2/d8/zipalign/apksigner)
#   - libmunch_nw.so 由 build-bsp-tools.sh [7b/9] 编出
# 工具未到位时 skip 不报错退出。
set -euo pipefail

B=/home/user/harmony-munch
SHELL="$B/build/bsp-munch/profiles/xiaomi/munch/shell"
TOOLS="$B/build/bsp-munch/tools"
BUILD="$SHELL/build"
BT="${MUNCH_BUILD_TOOLS:-$B/toolchain/build-tools/android-14}"
ANDROID_JAR="${MUNCH_ANDROID_JAR:-$B/toolchain/android-platform/android.jar}"
KEYSTORE="${MUNCH_DEBUG_KS:-$B/toolchain/debug.keystore}"

need=( "$BT/aapt2" "$BT/d8" "$BT/zipalign" "$BT/apksigner" )
miss=0
for t in "${need[@]}"; do [ -x "$t" ] || miss=1; done
[ -f "$ANDROID_JAR" ] || miss=1
command -v javac >/dev/null 2>&1 || miss=1

if [ "$miss" = "1" ]; then
  echo "[shell] skip: 打包链未就位（BT=$BT JAR=$ANDROID_JAR javac=$(command -v javac || echo no)）"
  exit 0
fi

# 清理上一轮产物
rm -rf "$BUILD"/*
mkdir -p "$BUILD/lib/arm64-v8a" "$BUILD/gen" "$BUILD/dex"

# 1) native 库入包（APK 内路径 lib/arm64-v8a/）
if [ -f "$TOOLS/libmunch_nw.so" ]; then
  cp "$TOOLS/libmunch_nw.so" "$BUILD/lib/arm64-v8a/"
else
  echo "[shell] 错误：$TOOLS/libmunch_nw.so 缺失，先跑 build-bsp-tools.sh"; exit 1
fi

# 2) aapt2 link（manifest + 生成 resources）
"$BT/aapt2" link -o "$BUILD/unsigned.apk" -I "$ANDROID_JAR" \
    --manifest "$SHELL/AndroidManifest.xml"

# 3) Java -> .class
javac -source 17 -target 17 -cp "$ANDROID_JAR" -d "$BUILD/gen" \
    "$SHELL/src/com/munch/ohos/NwBridge.java" "$SHELL/src/com/munch/ohos/MainActivity.java"

# 4) .class -> classes.dex（d8 输出须为已存在目录；--lib 提供 android.jar 供 desugar）
"$BT/d8" --lib "$ANDROID_JAR" --output "$BUILD/dex" $(find "$BUILD/gen" -name '*.class')

# 5) 组装：base.apk 并入 classes.dex 与 native 库
cp "$BUILD/unsigned.apk" "$BUILD/base.apk"
( cd "$BUILD/dex" && zip -u -q "$BUILD/base.apk" classes.dex )
( cd "$BUILD" && zip -u -q -r base.apk lib/ )

# 6) zipalign：普通条目 4 字节对齐；-p 让未压缩 .so 按页对齐（老 build-tools 仅 -p）。
#    16K 页 ZIP 对齐（zipalign -P 16）需 build-tools 35.0.0+；当前 4K 宿主内核
#    extractNativeLibs 默认 true（解压加载），ZIP 对齐不阻断，上 16K 页内核前一并升级处理。
"$BT/zipalign" -f -p 4 "$BUILD/base.apk" "$BUILD/aligned.apk"

# 7) 签名：首次生成自签 debug keystore（仅调试上屏用，禁止发布）
if [ ! -f "$KEYSTORE" ]; then
  keytool -genkeypair -v -keystore "$KEYSTORE" -alias androiddebugkey \
      -keyalg RSA -keysize 2048 -validity 10000 \
      -storepass android -keypass android \
      -dname "CN=Android Debug,O=Android,C=US" || { echo "[shell] keystore 生成失败"; exit 1; }
fi
"$BT/apksigner" sign --ks "$KEYSTORE" --ks-pass pass:android --key-pass pass:android \
    --out "$BUILD/munch-ohos-shell.apk" "$BUILD/aligned.apk"

echo "[shell] OK: $BUILD/munch-ohos-shell.apk"
ls -l "$BUILD/munch-ohos-shell.apk"
"$BT/apksigner" verify "$BUILD/munch-ohos-shell.apk" && echo "[shell] 签名验真通过"
