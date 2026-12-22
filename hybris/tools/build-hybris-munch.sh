#!/bin/bash
# munch（K40S / SM8250-AC / Adreno 650）hybris-bridge 一键构建
#
# 作用：把 PaeoniaOS/core 的 hybris-bridge 在本机交叉编译成 libdijun_hybris.so，
#      符号表用设备真实的 libGLESv2_adreno.so 生成，全程离线、可重复。
#
# 用法：
#   bash build-hybris-munch.sh              # 增量构建
#   bash build-hybris-munch.sh --clean      # 清空重编
#
# 关键约定（血泪版）：
#   - 只用持久卷工具链（toolchain/setup-env.sh 自包含，不依赖 /usr 的 apt 包）
#   - 不用 /tmp 存任何产物
#   - gles 双实现二选一：lazy_loader（默认）与 dual_router 互斥，同时链必然重复定义
#   - 符号数不是 358（那是 dijun/华为 GLES），必须由设备库现算
set -euo pipefail

B=/home/user/harmony-munch
HB=$B/paeonia-core/hybris-bridge
H=$B/build/hybris
DEV=$H/devlibs
# devlibs 按 Android 根目录镜像布局（system/lib64、vendor/lib64、vendor/lib64/egl、vendor/lib64/hw）
DEV_GLES=$DEV/vendor/lib64/egl/libGLESv2_adreno.so
GCC=aarch64-linux-gnu-gcc

bash "$B/toolchain/setup-env.sh" >/dev/null

[ -d "$HB" ] || { echo "致命：缺 PaeoniaOS 检出 $HB"; exit 1; }
[ -f "$DEV_GLES" ] || { echo "致命：缺设备库 $DEV_GLES（adb pull /vendor/lib64/egl/）"; exit 1; }

if [ "${1:-}" = "--clean" ]; then
  echo "[1/5] 清理"
  rm -f "$H"/*.o "$H"/libdijun_hybris.so "$H"/dijun_gles_syms.inc "$H"/dijun_gles_dual_entry_aarch64.S
else
  echo "[1/5] 增量（保留已有 .o）"
fi
cd "$H"
mkdir -p include src

# ---- 符号表：由设备真实库现算 ----
echo "[2/5] 由设备库生成 GLES 符号表"
python3 gen_gles_syms_munch.py --gles "$DEV_GLES" \
  --out-inc dijun_gles_syms.inc --out-asm dijun_gles_dual_entry_aarch64.S
SYM_N=$(sed -n 's/^#define DIJUN_GLES_GENERATED_SYM_COUNT \([0-9]*\)U/\1/p' dijun_gles_syms.inc)
echo "      符号数 $SYM_N"

# ---- overlay 头：把硬编码的 dijun 常量改成实测值 ----
mkdir -p include
cp -f "$HB"/include/*.h include/ 2>/dev/null || true
sed -i "s/#define DIJUN_GLES_DUAL_SYM_COUNT [0-9]*U/#define DIJUN_GLES_DUAL_SYM_COUNT ${SYM_N}U/" include/dijun_gpu_router.h
# lazy_loader 与 dual_router 互斥：让被选中的那一份随本构建一起编
cp -f "$HB/src/router/dijun_gles_lazy_loader.c" src/ 2>/dev/null || true
sed -i "s/#define DIJUN_GLES_DUAL_SYM_COUNT [0-9]*U/#define DIJUN_GLES_DUAL_SYM_COUNT ${SYM_N}U/" src/dijun_gles_lazy_loader.c 2>/dev/null || true

# ---- 跳板池 ----
python3 "$HB/tools/gen_trampoline_pools.py" --out tramp_pools.S --bionic-slots 4096 --host-slots 1024

# ---- 编译 ----
echo "[3/5] 编译"
CF="-c -O2 -fPIC -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -I$H/include -I$H"
SRC=(
  "$HB/src/loader/dijun_tcb.c"
  "$HB/src/loader/dijun_tcb_trampoline_aarch64.S"
  "$HB/src/loader/dijun_tlsdesc_aarch64.S"
  "$HB/src/router/dijun_gpu_router.c"
  "$HB/src/router/dijun_egl_dual_impl.c"
  "$HB/src/router/dijun_vk_dual_icd.c"
  "$HB/src/router/dijun_mali_trace.c"
  "$HB/src/bridge/dijun_ohos_wsi_bridge.c"
  "$HB/src/bridge/dijun_bionic_libc_bridge.c"
  "$HB/src/bridge/dijun_aimapper_v5.c"
  "$H/src/dijun_gles_lazy_loader.c"
  "$H/dijun_gles_dual_entry_aarch64.S"
  "$H/tramp_pools.S"
  "$H/munch_adreno_noop.c"
  "$H/munch_musl_compat.c"
)
fail=0
for s in "${SRC[@]}"; do
  o="$H/$(basename "$s")"; o="${o%.c}"; o="${o%.S}"; o="$o.o"
  if ! $GCC $CF "$s" -o "$o" 2>"$H/cc-$(basename "$s").log"; then
    echo "      失败 $(basename "$s") → $H/cc-$(basename "$s").log"; fail=$((fail+1))
  fi
done
# loader 必须带 _GNU_SOURCE（源文件自己没定义，否则 RTLD_DEFAULT 未声明）
$GCC $CF -D_GNU_SOURCE "$HB/src/loader/dijun_bionic_loader.c" -o "$H/dijun_bionic_loader.o" 2>"$H/cc-loader.log" \
  || { echo "      失败 dijun_bionic_loader.c → $H/cc-loader.log"; fail=$((fail+1)); }
[ "$fail" -eq 0 ] || { echo "致命：$fail 个源文件编译失败"; exit 1; }

# ---- 链接 ----
echo "[4/5] 链接"
rm -f libdijun_hybris.so
$GCC -shared -Wl,-soname,libdijun_hybris.so -o libdijun_hybris.so "$H"/*.o -ldl -lpthread
ls -l libdijun_hybris.so | awk '{print "      "$5" 字节  定义 "$0}'

# ---- 校验：未定义符号必须能在设备库或 musl 侧找到解释 ----
echo "[5/5] 校验"
python3 - <<'PY'
import subprocess
from pathlib import Path
H=Path("/home/user/harmony-munch/build/hybris"); DEV=H/"devlibs"
def defs(p):
    o=subprocess.run(["nm","-D","--defined-only",str(p)],capture_output=True,text=True).stdout
    return {ln.split()[-1].split("@")[0] for ln in o.splitlines() if ln.strip()}
def und(p):
    o=subprocess.run(["nm","-D","--undefined-only",str(p)],capture_output=True,text=True).stdout
    return {ln.split()[-1].split("@")[0] for ln in o.splitlines() if ln.strip()}
pool=set()
for p in DEV.rglob("*.so"): pool|=defs(p)
u=und(H/"libdijun_hybris.so")
MUSL={"__errno_location","__getauxval","sigsetjmp","__sigsetjmp","dlopen","dlsym","dlclose","pthread_create"}
ok=[s for s in u if s in pool or s in MUSL]
bad=sorted(s for s in u if s not in pool and s not in MUSL and not s.startswith(("_ITM","__gmon")))
print(f"      未定义 {len(u)}  设备/musl 可解释 {len(ok)}  待补 {len(bad)}")
for s in bad: print("      待补:", s)
PY
echo "完成：$H/libdijun_hybris.so"
