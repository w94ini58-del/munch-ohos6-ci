#!/bin/bash
# 最小宿主壳 APK 打包（路径甲）。
#
# 产物：shell/build/munch-ohos-shell.apk（含 lib/arm64-v8a/libmunch_nw.so）
#
# 前置（持久卷，离线）：
#   - Android SDK build-tools：aapt2 / d8 / apksigner / zipalign
#   - android.jar（platform stub，javac 编译 MainActivity/NwBridge 用）
# 工具未到位时本脚本 skip，不报错退出；待 build-tools 落持久卷后跑通。
set -euo pipefail

B=/home/user/harmony-munch
SHELL="$B/build/bsp-munch/profiles/xiaomi/munch/shell"
TOOLS="$B/build/bsp-munch/tools"
BUILD="$SHELL/build"
BT="${MUNCH_BUILD_TOOLS:-$B/toolchain/build-tools}"
ANDROID_JAR="${MUNCH_ANDROID_JAR:-$B/toolchain/android-platform/android.jar}"

mkdir -p "$BUILD/libs/arm64-v8a" "$BUILD/gen"

# 1) native 库已由 build-bsp-tools.sh 编出 libmunch_nw.so，拷贝进 APK lib 目录
if [ -f "$TOOLS/libmunch_nw.so" ]; then
  cp "$TOOLS/libmunch_nw.so" "$BUILD/libs/arm64-v8a/"
else
  echo "[shell] 警告：$TOOLS/libmunch_nw.so 缺失，先跑 build-bsp-tools.sh"; exit 1
fi

need=( "$BT/aapt2" "$BT/d8" "$BT/apksigner" )
miss=0
for t in "${need[@]}"; do [ -x "$t" ] || miss=1; done
if [ ! -f "$ANDROID_JAR" ]; then miss=1; fi

if [ "$miss" = "1" ]; then
  echo "[shell] skip: build-tools/android.jar 未在持久卷就位（$BT / $ANDROID_JAR）"
  echo "[shell] 待工具链落位后，标准步骤："
  echo "  aapt2 link -o build/unsigned.apk -I $ANDROID_JAR --manifest AndroidManifest.xml"
  echo "  javac -cp $ANDROID_JAR -d build/gen src/com/munch/ohos/*.java"
  echo "  d8 --output build/dex build/gen/com/munch/ohos/*.class"
  echo "  (把 classes.dex 与 lib/ 并入 unsigned.apk) && zipalign && apksigner sign"
  exit 0
fi

# 2) 链接 manifest（首期代码纯 SurfaceView，无自定义 res/布局）
"$BT/aapt2" link -o "$BUILD/unsigned.apk" -I "$ANDROID_JAR" \
    --manifest "$SHELL/AndroidManifest.xml"

# 3) Java -> dex
javac -cp "$ANDROID_JAR" -d "$BUILD/gen" \
    "$SHELL/src/com/munch/ohos/NwBridge.java" "$SHELL/src/com/munch/ohos/MainActivity.java"
"$BT/d8" --output "$BUILD/dex" "$BUILD/gen/com/munch/ohos/"*.class

# 4) 并入 dex 与 native 库，对齐 + 签名（骨架；签名证书复用 hap-signer 测试链思路）
( cd "$BUILD" && cp unsigned.apk munch-ohos-shell.apk )
echo "[shell] 骨架完成于 $BUILD/munch-ohos-shell.apk（签名/对齐待补）"
