#!/bin/bash
# 组 M1 探针 initramfs：只含静态 probe init
set -e
INIT=${1:?需要静态 arm64 init 二进制}
OUT=${2:?需要输出 cpio.gz 路径}
case "$OUT" in /tmp/*) echo '拒绝写 /tmp'; exit 1;; esac
RD=$(mktemp -d)
trap 'rm -rf "$RD"' EXIT
mkdir -p "$RD/dev" "$RD/proc" "$RD/sys"
cp "$INIT" "$RD/init"
chmod 755 "$RD/init"
(cd "$RD" && find . -depth -print | cpio -o -H newc 2>/dev/null | gzip -9 > "$OUT")
ls -la "$OUT"
