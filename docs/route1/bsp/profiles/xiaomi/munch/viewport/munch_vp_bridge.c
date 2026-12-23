/* SPDX-License-Identifier: Apache-2.0
 * munch_vp_bridge.c — 宿主视口桥核心逻辑（离线可自测，不含 DRM/IPC/线程）
 */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "munch_vp_bridge.h"

static bool format_ok(uint32_t fmt) {
    return fmt == MUNCH_DRM_FORMAT_ABGR8888 || fmt == MUNCH_DRM_FORMAT_XBGR8888;
}

void vp_bridge_init(vp_bridge_t *br, munch_vsync_shm_t *shm) {
    if (!br) return;
    memset(br, 0, sizeof(*br));
    br->shm = shm;
    for (uint32_t i = 0; i < MUNCH_VP_MAX_SLOTS; ++i) {
        br->slots[i].dmabuf_fd = -1;
        br->slots[i].fence_fd = -1;
        br->slots[i].state = VP_SLOT_FREE;
    }
}

bool vp_validate_frame(const munch_vp_wire_msg_t *msg, char *err, size_t errsz) {
    if (err && errsz) err[0] = '\0';
    if (!msg) {
        if (err && errsz) snprintf(err, errsz, "null message");
        return false;
    }
    if (msg->magic != MUNCH_VP_MAGIC) {
        if (err && errsz) snprintf(err, errsz, "bad magic 0x%08x", msg->magic);
        return false;
    }
    if (msg->width != MUNCH_DISP_WIDTH || msg->height != MUNCH_DISP_HEIGHT) {
        if (err && errsz) snprintf(err, errsz, "dims %ux%u != %ux%u",
                                   msg->width, msg->height,
                                   MUNCH_DISP_WIDTH, MUNCH_DISP_HEIGHT);
        return false;
    }
    if (msg->stride == 0 || (msg->stride % MUNCH_DISP_STRIDE_ALIGN) != 0u) {
        if (err && errsz) snprintf(err, errsz, "stride %u not 64B aligned", msg->stride);
        return false;
    }
    if (msg->stride < msg->width * 4u) {
        if (err && errsz) snprintf(err, errsz, "stride %u < width*4", msg->stride);
        return false;
    }
    if (!format_ok(msg->drm_format)) {
        if (err && errsz) snprintf(err, errsz, "format 0x%08x not whitelisted", msg->drm_format);
        return false;
    }
    if (msg->modifier != MUNCH_DRM_MOD_LINEAR) {
        if (err && errsz) snprintf(err, errsz, "modifier 0x%llx not LINEAR",
                                   (unsigned long long)msg->modifier);
        return false;
    }
    return true;
}

int vp_alloc_slot(vp_bridge_t *br) {
    if (!br) return -1;
    for (uint32_t n = 0; n < MUNCH_VP_MAX_SLOTS; ++n) {
        uint32_t i = (br->next_alloc + n) % MUNCH_VP_MAX_SLOTS;
        if (br->slots[i].state == VP_SLOT_FREE) {
            br->next_alloc = (i + 1u) % MUNCH_VP_MAX_SLOTS;
            br->slots[i].state = VP_SLOT_QUEUED;
            br->slots[i].dmabuf_fd = -1;
            return (int)i;
        }
    }
    return -1;
}

int vp_queue_frame(vp_bridge_t *br, const munch_vp_wire_msg_t *msg,
                   int dmabuf_fd, int fence_fd) {
    if (!br || !msg) return -1;
    char err[128];
    if (!vp_validate_frame(msg, err, sizeof(err))) return -1;
    if (dmabuf_fd < 0) return -1;
    if (msg->slot_id >= MUNCH_VP_MAX_SLOTS) return -1;

    vp_slot_t *slot = &br->slots[msg->slot_id];
    if (slot->state != VP_SLOT_QUEUED) return -1;

    /* 槽位仍是 QUEUED（旧帧未上屏）：丢旧帧保最新帧 */
    if (slot->state == VP_SLOT_QUEUED && slot->dmabuf_fd >= 0) {
        close(slot->dmabuf_fd);
        if (slot->fence_fd >= 0) close(slot->fence_fd);
        br->stat_dropped++;
    }
    slot->dmabuf_fd = dmabuf_fd;
    slot->fence_fd = fence_fd;
    slot->width = msg->width;
    slot->height = msg->height;
    slot->stride = msg->stride;
    slot->format = msg->drm_format;
    slot->modifier = msg->modifier;
    slot->frame_seq = msg->frame_seq;
    slot->timestamp_ns = msg->timestamp_ns;
    slot->state = VP_SLOT_QUEUED;
    br->stat_queued++;
    return 0;
}

int vp_mark_presented(vp_bridge_t *br, uint32_t slot_id) {
    if (!br || slot_id >= MUNCH_VP_MAX_SLOTS) return -1;
    vp_slot_t *slot = &br->slots[slot_id];
    if (slot->state == VP_SLOT_FREE) return -1;
    slot->state = VP_SLOT_PRESENTED;
    br->stat_presented++;
    vp_publish_vsync(br, slot->timestamp_ns);
    return 0;
}

int vp_release_slot(vp_bridge_t *br, uint32_t slot_id) {
    if (!br || slot_id >= MUNCH_VP_MAX_SLOTS) return -1;
    vp_slot_t *slot = &br->slots[slot_id];
    if (slot->state == VP_SLOT_FREE) return -1;
    if (slot->dmabuf_fd >= 0) close(slot->dmabuf_fd);
    if (slot->fence_fd >= 0) close(slot->fence_fd);
    slot->dmabuf_fd = -1;
    slot->fence_fd = -1;
    slot->state = VP_SLOT_FREE;
    slot->width = slot->height = slot->stride = 0;
    slot->frame_seq = 0;
    br->stat_released++;
    return 0;
}

bool vp_touch_decode(const munch_vp_touch_frame_t *t, int *action,
                     uint32_t *x_q16, uint32_t *y_q16, uint32_t *pressure_q16) {
    if (!t || t->magic != MUNCH_VP_TOUCH_MAGIC) return false;
    if (action) *action = (int)t->action;
    if (x_q16) *x_q16 = t->x_q16;
    if (y_q16) *y_q16 = t->y_q16;
    if (pressure_q16) *pressure_q16 = t->pressure_q16;
    return true;
}

void vp_publish_vsync(vp_bridge_t *br, uint64_t ts_ns) {
    if (!br || !br->shm) return;
    munch_vsync_shm_t *s = br->shm;
    if (atomic_load(&s->seq) == 0ull) {
        s->magic = MUNCH_VSYNC_SHM_MAGIC;
        s->version = 1u;
    }
    atomic_store(&s->period_ns, MUNCH_HOST_HW_VSYNC_NS);
    atomic_store(&s->hw_vsync_ts_ns, ts_ns);
    atomic_fetch_add(&s->host_publish_cnt, 1ull);
    /* 写奇读偶：seq 翻号 */
    atomic_fetch_add(&s->seq, 1ull);
}
