#!/usr/bin/env bash
# Recursive NEEDED closure walker for route3 OH deployment set.
# Presence set: erofs (in image, list only) + munchlib + ext + donor lib64.
# Resolve a .so: search D then X then M. If found there, readelf NEEDED.
# Prints MISSING (present in none) and PENDING (found but not resolved yet).
set -u
# 可移植：根目录可用环境变量 ROUTE3_ROOT 覆盖；其余路径相对根目录，机型相关输入按需用 env 覆盖。
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="${ROUTE3_ROOT:-$HERE/..}"
D=${ROUTE3_DONOR_LIB:-$ROOT/build/donor-fw-stage/system/lib64}
D_SUBS="$D/chipset-pub-sdk $D/chipset-sdk-sp $D/platformsdk"
X=${ROUTE3_DONOR_EXT:-$ROOT/build/dl/donor-platformsdk-ext}
M=${ROUTE3_MUNCHLIB:-$ROOT/build/route3/rd/munchlib}
ER=${ROUTE3_EROFSLIST:-$HERE/erofs-lib64-full.txt}
NDK=${ROUTE3_NDK_BIN:-$ROOT/toolchain/ndk/android-ndk-r27c/toolchains/llvm/prebuilt/linux-x86_64/bin}
READELF="${ROUTE3_READELF:-$NDK/llvm-readelf}"

declare -A SEEN
declare -A MISSING
queue=("$@")
[ ${#queue[@]} -eq 0 ] && queue=(libarkruntime.so libace_napi.z.so)

find_dir() {
  local n="$1"
  for d in "$D" $D_SUBS "$X" "$M"; do
    [ -f "$d/$n" ] && { echo "$d/$n"; return 0; }
  done
  return 1
}

while [ ${#queue[@]} -gt 0 ]; do
  cur="${queue[0]}"; queue=("${queue[@]:1}")
  [ -n "${SEEN[$cur]:-}" ] && continue
  SEEN[$cur]=1
  if grep -qx "$cur" "$ER"; then continue; fi          # in erofs image
  f=$(find_dir "$cur")
  if [ -z "$f" ]; then MISSING[$cur]=1; continue; fi
  mapfile -t needs < <("$READELF" -d "$f" 2>/dev/null | grep NEEDED | awk '{print $NF}' | tr -d '[]')
  for n in "${needs[@]}"; do
    [ -n "$n" ] && [ -z "${SEEN[$n]:-}" ] && queue+=("$n")
  done
done

echo '=== MISSING (not in erofs/munchlib/ext/donor) ==='
for m in "${!MISSING[@]}"; do echo "$m"; done | sort
echo '=== TO-ADD (resolved in donor/ext but NOT in erofs/munchlib) ==='
MTXT=$ROOT/build/route3/munchlib.txt
for n in "${!SEEN[@]}"; do
  grep -qx "$n" "$ER" && continue
  grep -qx "$n" "$MTXT" && continue
  f=$(find_dir "$n")
  [ -n "$f" ] && echo "$n"
done | sort
echo '=== total resolved+checked ==='
echo "${#SEEN[@]}"
