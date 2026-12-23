/* SPDX-License-Identifier: Apache-2.0
 * munch_vp_bridge.h — 宿主视口桥核心逻辑（离线可自测，不含 DRM/IPC/线程）
 *
 * 职责：4 槽状态机（FREE→QUEUED→PRESENTED→RELEASED）、帧校验、round-robin 槽位分配、
 * 丢旧帧保最新策略、统计计数、VSync SHM 相位发布、触摸帧解码。
 *
 * 与真机挂钩的部分（open DRM / PRIME 导入 / pageflip / uinput 注入 / accept 线程）
 * 留在宿主桥骨架里，本模块不依赖 DRM、POSIX 线程与任何厂商库，便于 qemu/交叉编译自测。
 *
 * 协议契约见 munch_vp_proto.h；落地设计见 ROUTE1-G4-BRIDGE.md。
 */
#ifndef MUNCH_VP_BRIDGE_H
#define MUNCH_VP_BRIDGE_H

#include <stdbool.h>
#include <stdint.h>

#include "munch_vp_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VP_SLOT_FREE       = 0,
    VP_SLOT_QUEUED     = 1,
    VP_SLOT_PRESENTED  = 2,
    VP_SLOT_RELEASED   = 3,
    VP_SLOT_FAILED     = 4
} vp_slot_state_t;

typedef struct {
    vp_slot_state_t state;
    int             dmabuf_fd;
    int             fence_fd;      /* acquire fence，等待/导入后关闭；-1 无 */
    uint32_t        width;
    uint32_t        height;
    uint32_t        stride;
    uint32_t        format;
    uint64_t        modifier;
    uint64_t        frame_seq;
    uint64_t        timestamp_ns;
} vp_slot_t;

typedef struct {
    vp_slot_t slots[MUNCH_VP_MAX_SLOTS];
    uint32_t next_alloc;
    uint64_t stat_queued;
    uint64_t stat_presented;
    uint64_t stat_dropped;
    uint64_t stat_released;
    munch_vsync_shm_t *shm;   /* 可 NULL：不上发 VSync 相位时跳过 SHM */
} vp_bridge_t;

/* 宿主域挂钩表：DRM 上屏与触摸注入由真机实现填入；桥核心不直接依赖 DRM/线程。 */
struct vp_drm_ops {
    /* dmabuf → PRIME fb；成功写 *fb（fb_id 句柄）返回 0 */
    int (*import_fd)(int dmabuf_fd, uint32_t w, uint32_t h, uint32_t stride,
                     uint32_t fmt, uint64_t mod, void **fb);
    int (*pageflip)(void *fb);
    int (*wait_flip)(void);
};

struct vp_touch_ops {
    int (*inject)(int action, uint32_t x_q16, uint32_t y_q16, uint32_t pressure_q16);
};
/* 初始化；shm 可为 NULL */
void vp_bridge_init(vp_bridge_t *br, munch_vsync_shm_t *shm);

/* 帧校验：返回 true 通过；否则 err 填失败原因（err 容量 errsz） */
bool vp_validate_frame(const munch_vp_wire_msg_t *msg, char *err, size_t errsz);

/* round-robin 分配空闲槽位；无空闲返回 -1 */
int vp_alloc_slot(vp_bridge_t *br);

/* 入队：校验通过后占用 slot；槽位若仍是 QUEUED（旧帧未上屏）按丢旧帧策略替换。
 * fence_fd 为 acquire fence（-1 表示无）；返回 0 成功；-1 参数/校验失败；-2 无空闲槽位。 */
int vp_queue_frame(vp_bridge_t *br, const munch_vp_wire_msg_t *msg, int dmabuf_fd, int fence_fd);

/* 标记上屏成功（present 线程调用）：转 PRESENTED、计数、发布 VSync 相位 */
int vp_mark_presented(vp_bridge_t *br, uint32_t slot_id);

/* 释放槽位：关闭 dmabuf fd、回 FREE */
int vp_release_slot(vp_bridge_t *br, uint32_t slot_id);

/* 触摸帧解码：校验 magic，填充 action/坐标（Q16）/压力；返回 false 为非法帧 */
bool vp_touch_decode(const munch_vp_touch_frame_t *t, int *action,
                     uint32_t *x_q16, uint32_t *y_q16, uint32_t *pressure_q16);

/* 发布一次 VSync 相位（present 线程 flip 成功后） */
void vp_publish_vsync(vp_bridge_t *br, uint64_t ts_ns);

/* DRM mp 层最近失败的 errno / 子步骤（vp_drm_mp.c 提供），供 bridge 日志定位 */
int vp_mp_last_errno(void);
const char *vp_mp_last_step(void);

#ifdef __cplusplus
}
#endif

#endif /* MUNCH_VP_BRIDGE_H */
