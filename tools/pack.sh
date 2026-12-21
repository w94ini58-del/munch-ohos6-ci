#!/bin/bash
# S5：编静态探针 probe-v9 → initramfs → 主线 DT → boot.img(v2+dtb 或 v3)
set -o pipefail
ROOT=$(git rev-parse --show-toplevel)
cd "$ROOT" || exit 1
LOG=s5.log
: > "$LOG"

INIT_SRC=${INIT_SRC:-init/probe-v9.c}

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

bash tools/status.sh STEP5-pack '开始(主线DT)'
DTS=ksrc/arch/arm64/boot/dts/qcom/zz-munch-usb.dts
DTB=ksrc/out/arch/arm64/boot/dts/qcom/zz-munch-usb.dtb
if [ ! -f "$DTB" ]; then
  # Plan D：主线 sm8250-mtp 派生 DT（rpmh-regulator 每 PMIC 一节点 / usb_1=qcom,sm8250-dwc3）
  {
    echo '#include "sm8250-mtp.dts"'
    echo
    echo '&usb_1_dwc3 {'
    printf '\t/delete-property/ dr_mode;\n'
    printf '\tdr_mode = "peripheral";\n'
    echo '};'
    echo
    echo '&usb_2_dwc3 {'
    printf '\t/delete-property/ dr_mode;\n'
    printf '\tdr_mode = "peripheral";\n'
    echo '};'
  } > "$DTS"
  if ! make -C ksrc ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- O=out qcom/zz-munch-usb.dtb >>"$LOG" 2>&1; then
    dump_status dtb; exit 1
  fi
fi
ls -l "$DTB" 2>/dev/null || { dump_status dtb-missing; exit 1; }

bash tools/status.sh STEP5-pack '开始(boot.img)'

if [ -f "$DTB" ]; then
  # Plan D：有主线 DT 就打 boot header v2（带 dtb 段），内核改用主线 sm8250 描述
  echo "[pack] 用 v2 + dtb: $DTB" >>"$LOG"
  if ! python3 tools/mk-boot-v2.py \
        --kernel ksrc/out/arch/arm64/boot/Image \
        --ramdisk "$ROOT/rd.cpio.gz" \
        --dtb "$DTB" \
        --cmdline "$CMDLINE" \
        -o boot-munch.img >>"$LOG" 2>&1; then
    dump_status bootimg; exit 1
  fi
else
  if ! python3 tools/mk-boot-v3.py \
        --kernel ksrc/out/arch/arm64/boot/Image \
        --ramdisk "$ROOT/rd.cpio.gz" \
        --cmdline "$CMDLINE" \
        -o boot-munch.img >>"$LOG" 2>&1; then
    dump_status bootimg; exit 1
  fi
fi

python3 tools/parse-boot.py boot-munch.img >>"$LOG" 2>&1 || true
sha256sum boot-munch.img | tee -a "$LOG"
tail -20 "$LOG"
bash tools/status.sh STEP5-pack OK
echo 'S5 完成'
