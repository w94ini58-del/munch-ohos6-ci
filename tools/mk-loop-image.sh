#!/bin/bash
# 把 OH 用户态树打成可挂到 super 空闲区的 erofs loop 镜像
# 用法: ./mk-loop-image.sh <stage2目录> <输出.img> [lz4hc]
# 铁律: 输出必须写持久卷，不许写 /tmp（云主机会清）
set -e
SRC=${1:?需要 stage2 用户态树目录}
OUT=${2:?需要输出镜像路径}
ALGO=${3:-lz4hc}
MKFS=/home/user/harmony-munch/tools/erofs/bin/mkfs.erofs
FSCK=/home/user/harmony-munch/tools/erofs/bin/fsck.erofs

[ -x "$MKFS" ] || { echo "缺 $MKFS（tools/erofs/bin 缺失）"; exit 1; }
case "$OUT" in /tmp/*) echo "拒绝写 /tmp"; exit 1;; esac

# munch super 空闲 2,787,160,064 B = 2.60 GiB，留 128MB 安全余量
LIMIT=$((2787160064 - 134217728))

$MKFS -z"$ALGO" -T 0 --all-root "$OUT" "$SRC"
SIZE=$(stat -c%s "$OUT")
echo "镜像 $OUT = $SIZE 字节 ($((SIZE/1024/1024)) MiB)"

if [ "$SIZE" -gt "$LIMIT" ]; then
  echo "超限：上限 $LIMIT 字节 (2.47 GiB)，需裁剪用户态或提高压缩"
  exit 1
fi
$FSCK --extract=/dev/null "$OUT" >/dev/null 2>&1 && echo 'fsck 通过' || echo 'fsck 报错，需人工看'
sha256sum "$OUT"
