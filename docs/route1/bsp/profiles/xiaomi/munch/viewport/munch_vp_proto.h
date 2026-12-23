/* SPDX-License-Identifier: Apache-2.0
 * munch_vp_proto.h — munch 路线1 视口桥 / sidecar 跨运行时 IPC 协议契约（离线裁剪版）
 *
 * 来源：PaeoniaOS/core 的 w45_anco_gms.h + dijun_sidecar_protocol.h，按 munch 真机实测参数
 * 与内核约束 munch 化。字段布局/魔数/长度保持与参照一致，保证后续可与参照侧互通调试。
 *
 * munch 实测事实（2026-12-22 在线采集，详见 device.yaml / HARDWARE.md）：
 *   - 面板 1080×2400，density 440（物理 xDpi 394.7 / yDpi 394.3），60/90/120Hz，默认 120
 *   - 顶部居中挖孔 80px，圆角 106px
 *   - 无 /dev/dma_heap；dma-buf 分配走 /dev/ion（已实测在，10,61，0664），其次 memfd 兜底
 *   - /dev/dri/card0、renderD128 graphics 0666；/dev/kgsl-3d0 system 0666
 *   - PID/USER 命名空间内核关闭（EINVAL），sidecar 共享宿主 PID/USER，仅 NEWNS
 *
 * 未上机项：AFBC modifier 白名单沿用参照 OS4 DPU 表，munch DPU/gralloc 实际支持的 modifier
 * 须在对接视口桥时按本机 drmModeGetFormat/gralloc 复核；离线自测主路径走 LINEAR。
 */
#ifndef MUNCH_VP_PROTO_H
#define MUNCH_VP_PROTO_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- 面板 / 显示常量（munch 真机） ---------------- */
#define MUNCH_DISP_WIDTH           1080u
#define MUNCH_DISP_HEIGHT          2400u
#define MUNCH_DISP_STRIDE_ALIGN    64u
/* 1080*4=4320，向上对齐 64 字节 → 4352 */
#define MUNCH_DISP_STRIDE_BYTES    4352u
#define MUNCH_DISP_DENSITY_DPI     440u
#define MUNCH_DISP_REFRESH_HZ       120u
/* 120Hz 帧周期 8,333,333 ns（参照 dijun 8.26ms 为 1440p 120Hz 面板值，munch 用本机周期） */
#define MUNCH_HOST_HW_VSYNC_NS     8333333ull
#define MUNCH_DP_HOLE_TOP_PX       80u
#define MUNCH_CORNER_RADIUS_PX     106u

/* ---------------- 运行目录 / socket 落点（munch） ---------------- */
#define MUNCH_VIRT_BASE_DIR        "/data/virt_service"
#define MUNCH_IPC_RUN_DIR          "/data/virt_service/ipc_run"
#define MUNCH_VIEWPORT_SOCK        "/data/virt_service/ipc_run/viewport.sock"
#define MUNCH_VIEWPORT_CONSUMER_SOCK "/data/virt_service/ipc_run/viewport_consumer.sock"
#define MUNCH_TOUCH_SOCK           "/data/virt_service/ipc_run/viewport_touch.sock"
#define MUNCH_IME_SOCK             "/data/virt_service/ipc_run/ime.sock"
#define MUNCH_VSYNC_SHM_HOST_PATH  "/data/virt_service/ipc_run/vsync_phase.shm"
#define MUNCH_SIDECAR_CGROUP       "munch-sidecar"

/* ---------------- 核心 24B sidecar 帧头（DJSC，沿用参照线格式） ---------------- */
#define MUNCH_SC_MAGIC             0x444A5343u /* "DJSC" */
#define MUNCH_SC_VERSION           0x0001u
#define MUNCH_SC_MAX_PAYLOAD       65536u
#define MUNCH_SC_MAX_FDS           16u

enum munch_sc_subsys {
    MUNCH_SUBSYS_CORE  = 0,
    MUNCH_SUBSYS_KM    = 1,
    MUNCH_SUBSYS_GK    = 2,
    MUNCH_SUBSYS_FP    = 3,
    MUNCH_SUBSYS_AUDIO = 4,
    MUNCH_SUBSYS_RIL   = 5,
    MUNCH_SUBSYS_CAM   = 6,
};

enum munch_sc_msg_type {
    MUNCH_MSG_REQ       = 1,
    MUNCH_MSG_RESP      = 2,
    MUNCH_MSG_ASYNC_EVT = 3,
    MUNCH_MSG_CANCEL    = 4,
    MUNCH_MSG_PING_PONG = 5,
};

struct munch_sc_hdr {
    uint32_t magic;        /* 0x444A5343 ("DJSC") */
    uint16_t version;      /* 0x0001 */
    uint8_t  subsys;       /* enum munch_sc_subsys */
    uint8_t  msg_type;     /* enum munch_sc_msg_type */
    uint16_t opcode;
    uint16_t fd_count;     /* 0..16 SCM_RIGHTS fd 数 */
    uint32_t req_id;
    uint32_t payload_len;  /* <= 65536 */
    int32_t  status;       /* 0 OK，负 POSIX errno */
} __attribute__((packed));

/* ---------------- 视口 4 槽 DMA-BUF + acquire_fence 零拷贝 ---------------- */
#define MUNCH_VP_MAGIC             0x41565034u /* "AVP4" */
#define MUNCH_VP_TOUCH_MAGIC       0x41544348u /* "ATCH" */
#define MUNCH_VP_MAX_SLOTS         4u
#define MUNCH_VP_FENCE_MAX_WAIT_MS 2000
#define MUNCH_VP_FLAG_HAS_DMABUF_FD  (1u << 0)
#define MUNCH_VP_FLAG_HAS_FENCE_FD   (1u << 1)
#define MUNCH_VP_FLAG_DJMD_ZEROCOPY  (1u << 2)
#define MUNCH_DRM_FORMAT_ABGR8888    0x34324241u
#define MUNCH_DRM_FORMAT_XBGR8888     0x34324258u

typedef enum {
    MUNCH_VP_MSG_HELLO            = 1,
    MUNCH_VP_MSG_ALLOC_SLOT       = 2,
    MUNCH_VP_MSG_QUEUE_FRAME      = 3,
    MUNCH_VP_MSG_RELEASE_SLOT     = 4,
    MUNCH_VP_MSG_QUERY_STATS      = 5,
    MUNCH_VP_MSG_SUBSCRIBE_VIEWER = 6,
    MUNCH_VP_MSG_FRAME_READY      = 7,
    /* 宿主桥 → 消费侧 请求-响应回包（复用 72B wire msg）：
     * msg_type=ALLOC_SLOT_RESP；slot_id=分配到的槽号；flags 低 16 位=status
     * （0 OK，负值取绝对值 POSIX errno）；frame_seq 回显请求 seq。 */
    MUNCH_VP_MSG_ALLOC_SLOT_RESP  = 8
} munch_vp_msg_type_t;

/* RESP 状态位掩码（flags 低 16 位） */
#define MUNCH_VP_RESP_STATUS_MASK  0xFFFFu

typedef struct {
    uint32_t magic;
    uint16_t msg_type;
    uint16_t slot_id;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t drm_format;
    uint64_t modifier;
    uint64_t frame_seq;
    uint64_t timestamp_ns;
    int32_t  crop[4];
    uint32_t transform;
    uint32_t flags;
} __attribute__((packed)) munch_vp_wire_msg_t;

typedef enum {
    MUNCH_TOUCH_DOWN         = 0,
    MUNCH_TOUCH_UP           = 1,
    MUNCH_TOUCH_MOVE         = 2,
    MUNCH_TOUCH_CANCEL       = 3,
    MUNCH_TOUCH_POINTER_DOWN = 5,
    MUNCH_TOUCH_POINTER_UP   = 6
} munch_touch_action_t;

typedef struct {
    uint32_t magic;
    uint8_t  action;
    uint8_t  pointer_id;
    uint8_t  pointer_count;
    uint8_t  reserved;
    uint32_t x_q16;
    uint32_t y_q16;
    uint32_t pressure_q16;
    uint32_t flags;
    uint64_t timestamp_ns;
} __attribute__((packed)) munch_vp_touch_frame_t;

/* ---------------- 56B OHOS BufferHandle + 'DJMD' modifier ---------------- */
#define MUNCH_BH_RESERVE_MOD_MAGIC_DJMD 0x444A4D44u /* "DJMD" */
#define MUNCH_DRM_MOD_LINEAR             0ULL

typedef struct {
    int32_t  fd;
    int32_t  width;
    int32_t  stride;
    int32_t  height;
    int32_t  size;
    int32_t  format;
    uint64_t usage;
    void    *virAddr;
    uint64_t phyAddr;
    uint32_t reserveFds;
    uint32_t reserveInts;
    int32_t  reserve[];
} munch_ohos_buffer_handle_56b_t;

typedef union {
    munch_ohos_buffer_handle_56b_t hdr;
    struct {
        uint8_t pad_hdr[56];
        int32_t reserve_storage[8];
    };
} munch_ohos_bh_with_djmd_t;

/* ---------------- 锁-free 120Hz 宿主硬件 VSync 相位 SHM ---------------- */
#define MUNCH_VSYNC_SHM_MAGIC      0x41565359u /* "AVSY" */

typedef struct {
    uint32_t         magic;
    uint32_t         version;
    _Atomic uint64_t seq;              /* 写奇读偶 */
    _Atomic uint64_t hw_vsync_ts_ns;
    _Atomic uint64_t period_ns;
    _Atomic uint64_t host_publish_cnt;
    uint64_t         reserved[2];
} __attribute__((aligned(64))) munch_vsync_shm_t;

/* ---------------- 紧凑性静态断言 ---------------- */
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(struct munch_sc_hdr) == 24, "sc hdr must be 24B");
_Static_assert(sizeof(munch_vp_wire_msg_t) == 72, "vp wire msg must be 72B");
_Static_assert(sizeof(munch_vp_touch_frame_t) == 32, "touch frame must be 32B");
_Static_assert(sizeof(munch_ohos_buffer_handle_56b_t) == 56, "buffer handle must be 56B");
_Static_assert(sizeof(munch_vsync_shm_t) == 64, "vsync shm must be 64B");
_Static_assert(offsetof(munch_ohos_buffer_handle_56b_t, virAddr) == 0x20, "virAddr @0x20");
_Static_assert(offsetof(munch_ohos_buffer_handle_56b_t, phyAddr) == 0x28, "phyAddr @0x28");
_Static_assert(offsetof(munch_ohos_buffer_handle_56b_t, reserveFds) == 0x30, "reserveFds @0x30");
_Static_assert(offsetof(munch_ohos_buffer_handle_56b_t, reserveInts) == 0x34, "reserveInts @0x34");
#endif

#ifdef __cplusplus
}
#endif

#endif /* MUNCH_VP_PROTO_H */
