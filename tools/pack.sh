#!/bin/bash
# S5：编静态探针 probe-v6 → initramfs → boot.img(header v3)
# 任何子步骤失败都把日志尾部写进 status.txt，这样不用拿 Actions 日志也能远程定位。
# 注：initramfs 必用 tools/mk-initramfs.sh（cpio -o -H newc），手搓 cpio 会被 ABL 报
#     "Failed to load/authenticate boot image: Load Error"（2026-12-21 实证）。
set -o pipefail
ROOT=$(git rev-parse --show-toplevel)
cd "$ROOT" || exit 1
LOG=s5.log
: > "$LOG"

# probe-v6 = v5 + 时间编码通道：串口不通时用重启延时（120+code*60 秒）回报 USB 链卡在哪级
INIT_SRC=${INIT_SRC:-init/probe-v6.c}

dump_status() {
  TAIL=$(tail -c 900 "$LOG" 2>/dev/null | tr '\n' '|')
  bash tools/status.sh STEP5-pack "失败@$1 tail=$TAIL"
}

bash tools/status.sh STEP5-pack "开始(编 $INIT_SRC)"
if ! { aarch64-linux-gnu-gcc -static -O2 -w -o probe "$INIT_SRC" && file probe; } >>"$LOG" 2>&1; then
  dump_status gcc; exit 1
fi

bash tools/status.sh STEP5-pack '开始(initramfs)'
if ! bash tools/mk-initramfs.sh "$ROOT/probe" "$ROOT/rd.cpio.gz" >>"$LOG" 2>&1; then
  dump_status initramfs; exit 1
fi

bash tools/status.sh STEP5-pack '开始(boot.img)'
if ! python3 tools/mk-boot-v3.py \
      --kernel ksrc/out/arch/arm64/boot/Image \
      --ramdisk "$ROOT/rd.cpio.gz" \
      --cmdline "$CMDLINE" \
      -o boot-munch.img >>"$LOG" 2>&1; then
  dump_status bootimg; exit 1
fi

python3 tools/parse-boot.py boot-munch.img >>"$LOG" 2>&1 || true
sha256sum boot-munch.img | tee -a "$LOG"
tail -20 "$LOG"
bash tools/status.sh STEP5-pack OK
echo 'S5 完成'
