#!/bin/sh
# SPDX-License-Identifier: MIT
# munch R1 sidecar donor OH rootfs（EROFS）打包控制器。
#
# 把 donor 抽取闭包集（audit-vyg/merged，绝对 symlink 回链 system-lib64/extra-lib64）
# 解引用组装成 sidecar rootfs 目录树，再用 mkfs.erofs 出只读镜像。
#
# 边界（与 fs/munch_sidecar_fs.sh 分工）：
#   - 本脚本只打 OH 运行时库层（system/lib64/ 扁平布局，首期）；
#     bionic libc / linkerconfig / apex 由 sidecar 挂载命名空间 bind 宿主提供，不在本镜像。
#   - donor 子目录分层（platformsdk/、chipset-sdk-sp/ 等）INDEX 未记录，首期扁平放同一
#     lib64/，LD_LIBRARY_PATH 覆盖；真机 linkerconfig 核对后再还原分层。
#   - 严格 POSIX /bin/sh；支持 --dry-run（只组装校验，不调 mkfs）与 --self-test <dir>。
#   - 产物/源/暂存全落持久卷 /home/user/harmony-munch，禁 /tmp（周期清空）。
#
# 用法：
#   munch_donor_rootfs_pack.sh --assemble [--dry-run]
#   munch_donor_rootfs_pack.sh --pack [--dry-run]
#   munch_donor_rootfs_pack.sh --self-test <mock_dir>

set -eu

B=/home/user/harmony-munch
EROLS="$B/toolchain/erofs-new"

MERGED="${MUNCH_DONOR_MERGED:-$B/donor-hmos/audit-vyg/merged}"
STAGE="${MUNCH_DONOR_STAGE:-$B/build/donor-rootfs-stage}"
IMG="${MUNCH_DONOR_IMG:-$B/build/dl/ohos-donor-rootfs.erofs}"
MKFS="${MUNCH_MKFS_EROFS:-$EROLS/usr/bin/mkfs.erofs}"
EROFS_LIB="${MUNCH_EROFS_LIB:-$EROLS/lib}"
VOLABEL="${MUNCH_DONOR_LABEL:-ohos_donor}"
COMPRESSOR="${MUNCH_DONOR_COMPRESSOR:-lz4}"

ACTION=assemble
DRY_RUN=0
SKIP_ELF_CHECK="${MUNCH_SKIP_ELF_CHECK:-0}"

usage() {
    cat <<'EOF'
Usage:
  munch_donor_rootfs_pack.sh --assemble [--dry-run]
  munch_donor_rootfs_pack.sh --pack [--dry-run]
  munch_donor_rootfs_pack.sh --self-test <mock_dir>
  全局 env：MUNCH_DONOR_MERGED / MUNCH_DONOR_STAGE / MUNCH_DONOR_IMG /
            MUNCH_MKFS_EROFS / MUNCH_EROFS_LIB / MUNCH_DONOR_COMPRESSOR
EOF
}

# 校验产物为 ELF64 AArch64；self-test mock 假库由 MUNCH_SKIP_ELF_CHECK=1 跳过。
check_elf_aarch64() {
    f="$1"
    [ "$SKIP_ELF_CHECK" = "1" ] && return 0
    # 魔数 0x7f 'E' 'L' 'F'
    magic=$(od -An -tx1 -N4 "$f" | tr -d ' \n')
    [ "$magic" = "7f454c46" ] || { echo "ERROR: not ELF: $(basename "$f")" >&2; return 1; }
    # EI_CLASS @ offset 4：2 = ELF64
    cls=$(od -An -tx1 -j4 -N1 "$f" | tr -d ' \n')
    [ "$cls" = "02" ] || { echo "ERROR: not ELF64: $(basename "$f")" >&2; return 1; }
    # e_machine @ offset 18：EM_AARCH64 = 0xb7（小端 18..19 = b7 00）
    mach=$(od -An -tx1 -j18 -N2 "$f" | tr -d ' \n')
    [ "$mach" = "b700" ] || { echo "ERROR: not AArch64 ($mach): $(basename "$f")" >&2; return 1; }
    return 0
}

# 组装 staging/system/lib64/，解引用 symlink；排除索引/备忘文本。
assemble() {
    libdir="$STAGE/system/lib64"
    rm -rf "$STAGE"
    mkdir -p "$libdir"

    [ -d "$MERGED" ] || { echo "ERROR: donor merged dir missing: $MERGED" >&2; return 1; }

    n_so=0
    n_txt=0
    n_bad=0
    for entry in "$MERGED"/*; do
        [ -e "$entry" ] || continue
        base=$(basename "$entry")
        case "$base" in
            *.txt|*.INDEX.txt|*.md) n_txt=$((n_txt+1)); continue ;;
        esac
        # cp -L 解引用绝对 symlink 取实体文件
        if ! cp -L "$entry" "$libdir/$base"; then
            echo "ERROR: copy failed: $base" >&2
            n_bad=$((n_bad+1)); continue
        fi
        check_elf_aarch64 "$libdir/$base" || { n_bad=$((n_bad+1)); continue; }
        n_so=$((n_so+1))
    done

    echo "ASSEMBLE stage=$libdir libs=$n_so skipped_text=$n_txt bad=$n_bad"
    [ "$n_bad" -eq 0 ] || { echo "ERROR: $n_bad bad entries" >&2; return 1; }
    [ "$n_so" -gt 0 ] || { echo "ERROR: no OH libs assembled" >&2; return 1; }
    return 0
}

pack() {
    assemble
    mkdir -p "$(dirname "$IMG")"
    if [ "$DRY_RUN" = "1" ]; then
        echo "PACK dry-run: would run: LD_LIBRARY_PATH=$EROFS_LIB $MKFS -z $COMPRESSOR --all-root -L $VOLABEL $IMG $STAGE"
        return 0
    fi
    LD_LIBRARY_PATH="$EROFS_LIB" "$MKFS" -z "$COMPRESSOR" --all-root \
        -L "$VOLABEL" "$IMG" "$STAGE"
    echo "PACK OK: $IMG ($(wc -c <"$IMG") bytes)"
}

selftest() {
    mdir="$1"
    rm -rf "$mdir"
    mkdir -p "$mdir/merged" "$mdir/system-lib64" "$mdir/extra-lib64"

    # 两个假库（实体）+ 一个备忘 txt；merged 用绝对 symlink 回链，复刻真实结构。
    printf 'fake-so-1' > "$mdir/system-lib64/libmock_a.z.so"
    printf 'fake-so-2' > "$mdir/extra-lib64/libmock_b.z.so"
    printf 'missing note' > "$mdir/extra-lib64/EXTRACT-MISS.txt"
    ln -s "$mdir/system-lib64/libmock_a.z.so" "$mdir/merged/libmock_a.z.so"
    ln -s "$mdir/extra-lib64/libmock_b.z.so" "$mdir/merged/libmock_b.z.so"
    ln -s "$mdir/extra-lib64/EXTRACT-MISS.txt" "$mdir/merged/EXTRACT-MISS.txt"

    # mock mkfs.erofs：记录收到的镜像路径与源目录，不真打包。
    mock_mkfs="$mdir/mock_mkfs"
    mock_log="$mdir/mock_mkfs.log"
    cat > "$mock_mkfs" <<MOCK
#!/bin/sh
echo "\$@" >> "$mock_log"
MOCK
    chmod 0755 "$mock_mkfs"

    MUNCH_DONOR_MERGED="$mdir/merged" \
    MUNCH_DONOR_STAGE="$mdir/stage" \
    MUNCH_DONOR_IMG="$mdir/out/rootfs.erofs" \
    MUNCH_MKFS_EROFS="$mock_mkfs" \
    MUNCH_SKIP_ELF_CHECK=1 \
    DRY_RUN=0 \
    sh "$0" --pack > "$mdir/pack.out" 2>&1 || { cat "$mdir/pack.out" >&2; echo "ERROR: pack in selftest failed" >&2; exit 1; }

    # 断言：两个库进 staging，txt 被排除。
    [ -f "$mdir/stage/system/lib64/libmock_a.z.so" ] || { echo "ERROR: mock_a missing" >&2; exit 1; }
    [ -f "$mdir/stage/system/lib64/libmock_b.z.so" ] || { echo "ERROR: mock_b missing" >&2; exit 1; }
    [ ! -e "$mdir/stage/system/lib64/EXTRACT-MISS.txt" ] || { echo "ERROR: txt leaked into rootfs" >&2; exit 1; }
    # 断言：mock mkfs 收到镜像路径 + 源目录 staging。
    grep -q "rootfs.erofs" "$mock_log" || { echo "ERROR: mkfs did not receive image path" >&2; exit 1; }
    grep -q "stage" "$mock_log" || { echo "ERROR: mkfs did not receive source dir" >&2; exit 1; }

    rm -rf "$mdir/merged" "$mdir/system-lib64" "$mdir/extra-lib64" "$mdir/stage" \
        "$mdir/out" "$mock_mkfs" "$mock_log" "$mdir/pack.out"
    printf 'MUNCH_DONOR_ROOTFS_PACK_SELFTEST_PASS\n'
}

while [ $# -gt 0 ]; do
    case "$1" in
        --assemble) ACTION=assemble; shift ;;
        --pack) ACTION=pack; shift ;;
        --self-test) [ $# -ge 2 ] || { usage >&2; exit 2; }; selftest "$2"; exit 0 ;;
        --dry-run) DRY_RUN=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "ERROR: unknown arg: $1" >&2; usage >&2; exit 2 ;;
    esac
done

case "$ACTION" in
    assemble) assemble ;;
    pack) pack ;;
esac
