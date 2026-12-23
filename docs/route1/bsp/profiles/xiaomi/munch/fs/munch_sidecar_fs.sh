#!/bin/sh
# SPDX-License-Identifier: MIT
# munch R1 sidecar 镜像（EROFS）挂载 / 暂存吸收 / FUSE 直通探测控制器。
#
# 对照参照：dijun_ext_erofs_mount.sh（6.18 + BACKED_BY_FILE + FUSE passthrough）。
# munch 差异（真机实测，见 HARDWARE.md §2）：
#   - 内核 4.19.325，无 EROFS_BACKED_BY_FILE 保障：优先直挂文件，失败回退 loop 只读挂载。
#   - FUSE passthrough 节点缺失：探测结果记为不可用，回退 MS_BIND 直通 / 普通 fuse。
#   - 尚无内置 micro-EROFS（/vendor/etc/sidecar 为空目录）；大根盘 erofs 暂存于 /data/munch-ext/。
#   - 严格 POSIX /bin/sh + Toybox；支持 --dry-run 与 --self-test <mock_dir>。
#
# 用法：
#   munch_sidecar_fs.sh --dry-run --absorb-stage [--stage-dir D] [--dest-dir D]
#   munch_sidecar_fs.sh --dry-run --resolve <name_or_path>
#   munch_sidecar_fs.sh --dry-run --mount <img_or_name> <mnt_point>
#   munch_sidecar_fs.sh --dry-run --probe-fuse-passthrough [--write-conf]
#   munch_sidecar_fs.sh --self-test <mock_dir>

set -eu

SYSROOT="${MUNCH_SYSROOT:-/}"
MOUNT_BIN="${MUNCH_MOUNT_BIN:-mount}"
LOSETUP_BIN="${MUNCH_LOSETUP_BIN:-losetup}"
EXT_DIR="/data/munch-ext"
STAGE_DIR="/data/local/tmp/ext_stage"
BUILTIN_DIR="/vendor/etc/sidecar"
CONF_DIR="/data/virt_service/ipc_run"
CONF_FILE="fuse_passthrough.conf"
DRY_RUN=0

if [ "${FORCE_DRY_RUN:-0}" = "1" ]; then
    DRY_RUN=1
fi

usage() {
    cat <<'EOF'
Usage:
  munch_sidecar_fs.sh --absorb-stage [--stage-dir D] [--dest-dir D]
  munch_sidecar_fs.sh --resolve <name_or_path>
  munch_sidecar_fs.sh --mount <img_or_name> <mnt_point>
  munch_sidecar_fs.sh --probe-fuse-passthrough [--write-conf]
  munch_sidecar_fs.sh --bind-dev <sidecar_root>/dev
  munch_sidecar_fs.sh --self-test <mock_dir>
  全局：--dry-run
EOF
}

join_root() {
    rel="$1"
    if [ "$SYSROOT" = "/" ]; then
        printf '%s\n' "$rel"
    else
        printf '%s%s\n' "${SYSROOT%/}" "$rel"
    fi
}

validate_ext_image_path() {
    img="$1"
    case "$img" in
        *..*)
            echo "ERROR: path traversal rejected: $img" >&2
            return 1
            ;;
        *.erofs)
            return 0
            ;;
        *)
            echo "ERROR: container image must end with .erofs: $img" >&2
            return 1
            ;;
    esac
}

# munch 目前没有内置 micro-EROFS 清单；保留目录优先解析：内置存在则用内置，否则外部 ext。
is_builtin_micro_erofs() {
    case "${1##*/}" in
        npu_runtime.erofs|uwb_fw.erofs|hyper_fusion.erofs|anco_engine_r5.erofs)
            return 0
            ;;
        *)
            return 1
            ;;
    esac
}

resolve_container_image_path() {
    _in="$1"
    validate_ext_image_path "$_in"
    _bn="${_in##*/}"

    if is_builtin_micro_erofs "$_bn"; then
        _builtin=$(join_root "$BUILTIN_DIR/${_bn}")
        if [ -f "$_builtin" ]; then
            printf '%s\n' "$_builtin"
            return 0
        fi
    fi
    case "$_in" in
        /*)
            if [ -f "$_in" ]; then
                printf '%s\n' "$_in"
                return 0
            fi
            join_root "$EXT_DIR/${_bn}"
            ;;
        *)
            join_root "$EXT_DIR/${_bn}"
            ;;
    esac
}

mount_container() {
    img_in="$1"
    mnt="$2"
    img=$(resolve_container_image_path "$img_in")

    if [ "$DRY_RUN" -eq 1 ]; then
        printf 'DRY_MOUNT_EROFS img=%s mnt=%s opts=ro,nodev\n' "$img" "$mnt"
        return 0
    fi

    if [ ! -f "$img" ]; then
        echo "ERROR: container image missing: $img" >&2
        return 1
    fi
    mkdir -p "$mnt"

    # 路径一：直挂文件（6.18 BACKED_BY_FILE；4.19 上失败会落到回退路径）
    if "$MOUNT_BIN" -t erofs -o ro,nodev "$img" "$mnt" 2>/dev/null; then
        printf 'EROFS_MOUNT_OK mode=file_direct img=%s mnt=%s\n' "$img" "$mnt"
        return 0
    fi

    # 路径二：loop 只读回退（4.19 主路径）
    if command -v "$LOSETUP_BIN" >/dev/null 2>&1; then
        ldev=$("$LOSETUP_BIN" -f --show -r "$img")
        if "$MOUNT_BIN" -t erofs -o ro,nodev "$ldev" "$mnt"; then
            printf 'EROFS_MOUNT_OK mode=loop_fallback loop_used=1 dev=%s img=%s mnt=%s\n' \
                "$ldev" "$img" "$mnt"
            return 0
        fi
        "$LOSETUP_BIN" -d "$ldev" 2>/dev/null || true
    fi
    echo "ERROR: failed to mount EROFS container: $img" >&2
    return 1
}

absorb_staged_ext_containers() {
    _stage_in="$1"
    _dest_in="$2"
    if [ -n "$_stage_in" ]; then
        _sdir="$_stage_in"
    else
        _sdir=$(join_root "$STAGE_DIR")
    fi
    if [ -n "$_dest_in" ]; then
        _ddir="$_dest_in"
    else
        _ddir=$(join_root "$EXT_DIR")
    fi

    if [ ! -d "$_sdir" ]; then
        printf 'EXT_STAGE_NOOP reason=no_stage_dir dest=%s\n' "$_ddir"
        return 0
    fi

    _has_erofs=0
    for _cand in "$_sdir"/*.erofs; do
        if [ -f "$_cand" ] && [ ! -L "$_cand" ]; then
            _has_erofs=1
            break
        fi
    done

    if [ "$_has_erofs" -eq 0 ]; then
        if [ "$DRY_RUN" -eq 0 ]; then
            for _rem in "$_sdir"/* "$_sdir"/.[!.]* "$_sdir"/..?*; do
                [ -f "$_rem" ] || [ -L "$_rem" ] || continue
                rm -f "$_rem" 2>/dev/null || true
            done
            rmdir "$_sdir" 2>/dev/null || true
        fi
        printf 'EXT_STAGE_NOOP reason=no_erofs_in_stage dest=%s\n' "$_ddir"
        return 0
    fi

    if [ "$DRY_RUN" -eq 1 ]; then
        _dcnt=0
        for _cand in "$_sdir"/*.erofs; do
            [ -f "$_cand" ] || continue
            validate_ext_image_path "$_cand"
            _dcnt=$((_dcnt + 1))
        done
        printf 'DRY_EXT_STAGE_ABSORB count=%s stage=%s dest=%s\n' "$_dcnt" "$_sdir" "$_ddir"
        return 0
    fi

    mkdir -p "$_ddir"
    chown 0:0 "$_ddir" 2>/dev/null || true
    chmod 0755 "$_ddir"

    _moved=0
    for _cand in "$_sdir"/*.erofs; do
        [ -f "$_cand" ] || [ -L "$_cand" ] || continue
        validate_ext_image_path "$_cand"
        _bn="${_cand##*/}"
        # 内置优先：若该镜像已存在于内置目录，外部暂存副本丢弃，不复制进 ext。
        if is_builtin_micro_erofs "$_bn" && [ -f "$(join_root "$BUILTIN_DIR/${_bn}")" ]; then
            rm -f "$_cand" 2>/dev/null || true
            continue
        fi
        _dst="${_ddir}/${_bn}"
        mv -f "$_cand" "$_dst"
        chown 0:0 "$_dst" 2>/dev/null || true
        chmod 0644 "$_dst"
        _moved=$((_moved + 1))
    done

    for _existing in "$_ddir"/*.erofs; do
        [ -f "$_existing" ] || [ -L "$_existing" ] || continue
        chown 0:0 "$_existing" 2>/dev/null || true
        chmod 0644 "$_existing" 2>/dev/null || true
    done
    chown 0:0 "$_ddir" 2>/dev/null || true
    chmod 0755 "$_ddir"

    for _rem in "$_sdir"/* "$_sdir"/.[!.]* "$_sdir"/..?*; do
        [ -f "$_rem" ] || [ -L "$_rem" ] || continue
        rm -f "$_rem" 2>/dev/null || true
    done
    rmdir "$_sdir" 2>/dev/null || true

    printf 'EXT_STAGE_ABSORBED count=%s dest=%s\n' "$_moved" "$_ddir"
    return 0
}

bind_dev_nodes() {
    # $1 = sidecar 根盘的 /dev 目录（SYSROOT 下）。
    # 只桥接 tier=sidecar_core 节点；host_bridge 节点由宿主视口桥持有，不进 sidecar 根盘；
    # sidecar_periph（TEE/指纹/NFC/传感器/ADSP/IPA/相机）首期后置，见 sidecar-devices.json。
    rootdev="$1"
    hostroot="${MUNCH_DEV_HOST:-/}"
    core_nodes="dev/fuse dev/binderfs/binder dev/binderfs/hwbinder dev/binderfs/vndbinder"
    for rel in $core_nodes; do
        n="$hostroot/$rel"
        base=${rel##*/}
        if [ ! -e "$n" ]; then
            echo "BIND_NODE_MISSING $n"
            continue
        fi
        dst="$rootdev/$base"
        if [ "$DRY_RUN" = 1 ]; then
            echo "MS_BIND $n -> $dst"
        else
            mkdir -p "$(dirname "$dst")"
            "$MOUNT_BIN" --bind "$n" "$dst"
        fi
    done
}

probe_fuse_passthrough() {
    write_conf="$1"
    p_dev=$(join_root "/dev/fuse")
    p_fs=$(join_root "/proc/filesystems")
    p_param=$(join_root "/sys/module/fuse/parameters/passthrough")
    p_stack=$(join_root "/sys/fs/fuse/max_stack_depth")
    p_conf=$(join_root "$CONF_DIR/$CONF_FILE")

    dev_ok=0; fs_ok=0; pt_ok=0; depth=0
    [ -e "$p_dev" ] && dev_ok=1
    if [ -r "$p_fs" ] && grep -qaE '(^|[[:space:]])fuse$' "$p_fs"; then
        fs_ok=1
    fi
    if [ -r "$p_param" ]; then
        pv=$(head -n 1 "$p_param" 2>/dev/null || true)
        case "$pv" in Y*|y*|1*) pt_ok=1 ;; esac
    fi
    if [ -r "$p_stack" ]; then
        depth=$(head -n 1 "$p_stack" 2>/dev/null || echo 0)
        case "$depth" in ''|*[!0-9]*) depth=0 ;; esac
        [ "$depth" -gt 2 ] && depth=2
    fi

    avail=0; enable_str="false"
    # munch 实测：参数/栈深节点缺失，即使 /dev/fuse 与 fuse fs 在，也按不可用处理。
    if [ "$dev_ok" -eq 1 ] && [ "$fs_ok" -eq 1 ] && [ "$pt_ok" -eq 1 ] && [ "$depth" -gt 0 ]; then
        avail=1; enable_str="true"
    fi

    if [ "$write_conf" -eq 1 ]; then
        if [ "$DRY_RUN" -eq 1 ]; then
            printf 'DRY_WRITE_FUSE_CONF path=%s enable=%s available=%s max_stack_depth=%s\n' \
                "$p_conf" "$enable_str" "$avail" "$depth"
        else
            mkdir -p "$(dirname "$p_conf")"
            tmp_c="${p_conf}.tmp.$$"
            cat > "$tmp_c" <<EOF
persist.sys.fuse.passthrough.enable=$enable_str
fuse_passthrough_available=$avail
fuse_max_stack_depth=$depth
fallback_mode=ms_bind_or_std_fuse
EOF
            chmod 0644 "$tmp_c"
            mv "$tmp_c" "$p_conf"
        fi
    fi

    printf 'FUSE_PASSTHROUGH_PROBE dev=%s fs=%s param=%s max_stack_depth=%s available=%s\n' \
        "$dev_ok" "$fs_ok" "$pt_ok" "$depth" "$avail"
}

run_selftest() {
    mdir="$1"
    mkdir -p "$mdir/dev" "$mdir/proc" "$mdir/sys/module/fuse/parameters" \
             "$mdir/sys/fs/fuse" "$mdir$BUILTIN_DIR" \
             "$mdir/data/local/tmp/ext_stage" "$mdir/data/munch-ext" "$mdir/mnt/cont" "$mdir/bin"
    : > "$mdir/dev/fuse"
    printf 'nodev\tfuse\n\terofs\n\tf2fs\n' > "$mdir/proc/filesystems"
    # 不提供 passthrough 参数与栈深节点 → 探测必须判 available=0。

    for _c_stage in anco_os4_gms_rootfs.erofs uwb_fw.erofs; do
        printf 'EROFS_STAGE_%s\n' "$_c_stage" > "$mdir/data/local/tmp/ext_stage/$_c_stage"
    done

    mock_mnt="$mdir/bin/mock_mount"
    mock_log="$mdir/mock_mount.log"
    cat > "$mock_mnt" <<'MOCK'
#!/bin/sh
printf '%s\n' "$*" > "$MUNCH_MOCK_MOUNT_LOG"
exit 0
MOCK
    chmod 0755 "$mock_mnt"

    SYSROOT="$mdir"
    MOUNT_BIN="$mock_mnt"
    MUNCH_MOCK_MOUNT_LOG="$mock_log"
    export MUNCH_MOCK_MOUNT_LOG
    DRY_RUN=0

    # 两个暂存镜像都应进入 /data/munch-ext（内置目录为空，无丢弃）。
    out_abs=$(absorb_staged_ext_containers "" "")
    case "$out_abs" in
        *"EXT_STAGE_ABSORBED count=2"*) ;;
        *) echo "ERROR: expected count=2, got: $out_abs" >&2; return 1 ;;
    esac
    [ -d "$mdir/data/local/tmp/ext_stage" ] && { echo "ERROR: stage dir not removed" >&2; return 1; }
    [ -f "$mdir/data/munch-ext/anco_os4_gms_rootfs.erofs" ] || { echo "ERROR: missing rootfs erofs" >&2; return 1; }

    # 二次吸收：暂存目录已不存在 → 幂等 NOOP。
    out_abs2=$(absorb_staged_ext_containers "" "")
    case "$out_abs2" in *"EXT_STAGE_NOOP"*) ;; *) echo "ERROR: expected NOOP, got: $out_abs2" >&2; return 1 ;; esac

    # 解析：外部 ext 路径回退到 /data/munch-ext。
    out_r=$(resolve_container_image_path "anco_os4_gms_rootfs.erofs")
    case "$out_r" in
        *"$mdir/data/munch-ext/anco_os4_gms_rootfs.erofs"*) ;;
        *) echo "ERROR: resolve wrong path: $out_r" >&2; return 1 ;;
    esac

    # 挂载：mock 记录挂载参数。
    out_m=$(mount_container "$mdir/data/munch-ext/uwb_fw.erofs" "$mdir/mnt/cont")
    case "$out_m" in *"EROFS_MOUNT_OK"*) ;; *) echo "ERROR: mount fail: $out_m" >&2; return 1 ;; esac
    grep -q -- "-t erofs -o ro,nodev" "$mock_log" || { echo "ERROR: bad mount args: $(cat "$mock_log")" >&2; return 1; }

    # FUSE 探测：节点缺失 → available=0，conf 写回退模式。
    out_f=$(probe_fuse_passthrough 1)
    case "$out_f" in *"available=0"*) ;; *) echo "ERROR: expected available=0, got: $out_f" >&2; return 1 ;; esac
    conf_p="$mdir/data/virt_service/ipc_run/$CONF_FILE"
    grep -q "^fuse_passthrough_available=0$" "$conf_p"
    grep -q "^fallback_mode=ms_bind_or_std_fuse$" "$conf_p"

    # 路径穿越拒绝。
    if validate_ext_image_path "/data/munch-ext/../evil.erofs" >/dev/null 2>&1; then
        echo "ERROR: traversal not rejected" >&2; return 1
    fi

    # 设备节点桥接（dry-run）：mock 主机节点存在时应列出 MS_BIND。
    mkdir -p "$mdir/dev/binderfs"
    touch "$mdir/dev/fuse" "$mdir/dev/binderfs/binder"
    DRY_RUN=1
    out_b=$(MUNCH_DEV_HOST="$mdir" bind_dev_nodes "$mdir/dev")
    case "$out_b" in
        *"MS_BIND $mdir/dev/fuse"*) ;;
        *) echo "ERROR: bind fuse missing: $out_b" >&2; return 1 ;;
    esac
    case "$out_b" in
        *"MS_BIND $mdir/dev/binderfs/binder"*) ;;
        *) echo "ERROR: bind binder missing: $out_b" >&2; return 1 ;;
    esac
    DRY_RUN=0

    # 清理。
    rm -f "$mdir/data/munch-ext/uwb_fw.erofs" "$mdir/data/munch-ext/anco_os4_gms_rootfs.erofs" \
          "$mock_mnt" "$mock_log" "$conf_p" "$mdir/dev/fuse" "$mdir/proc/filesystems"
    find "$mdir" -depth -type d -empty -delete 2>/dev/null || true

    printf 'MUNCH_SIDECAR_FS_SELFTEST_PASS\n'
}

ACTION=""; IMG_ARG=""; MNT_ARG=""; STAGE_ARG=""; DEST_ARG=""; WRITE_CONF=0; ST_DIR=""

while [ $# -gt 0 ]; do
    case "$1" in
        --dry-run) DRY_RUN=1; shift ;;
        --absorb-stage) ACTION="absorb"; shift ;;
        --stage-dir) [ $# -ge 2 ] || { usage >&2; exit 2; }; STAGE_ARG="$2"; shift 2 ;;
        --dest-dir)  [ $# -ge 2 ] || { usage >&2; exit 2; }; DEST_ARG="$2"; shift 2 ;;
        --resolve) [ $# -ge 2 ] || { usage >&2; exit 2; }; ACTION="resolve"; IMG_ARG="$2"; shift 2 ;;
        --mount) [ $# -ge 3 ] || { usage >&2; exit 2; }; ACTION="mount"; IMG_ARG="$2"; MNT_ARG="$3"; shift 3 ;;
        --probe-fuse-passthrough) ACTION="probe"; shift ;;
        --bind-dev) [ $# -ge 2 ] || { usage >&2; exit 2; }; ACTION="binddev"; DEV_ARG="$2"; shift 2 ;;
        --write-conf) WRITE_CONF=1; shift ;;
        --self-test) [ $# -ge 2 ] || { usage >&2; exit 2; }; ACTION="selftest"; ST_DIR="$2"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

case "$ACTION" in
    absorb)  absorb_staged_ext_containers "$STAGE_ARG" "$DEST_ARG" ;;
    resolve) resolve_container_image_path "$IMG_ARG" ;;
    mount)   mount_container "$IMG_ARG" "$MNT_ARG" ;;
    probe)   probe_fuse_passthrough "$WRITE_CONF" ;;
    binddev) bind_dev_nodes "$DEV_ARG" ;;
    selftest) run_selftest "$ST_DIR" ;;
    *) usage >&2; exit 2 ;;
esac
