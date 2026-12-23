/* SPDX-License-Identifier: Apache-2.0
 * munch_viewport_napi.c — sidecar/HAP 消费侧 napi 原生模块骨架（G5）
 *
 * 两路径编译：
 *   - host-test（默认，MUNCH_HOST_VIEW_TEST）：纯 POSIX，不引用任何 OH NDK 头/库；
 *     用于离线闸门在 socketpair 上端到端校验协议消费（hello/alloc/queue/release/touch）。
 *   - __OHOS__（真机/sidecar 内）：接通 OHNativeWindow / XComponent / BufferHandle，
 *     阻塞于 OH NDK 头文件与 donor 运行时库（见 ROUTE1-G5-OHNATIVE.md）。
 *
 * 参照：paeonia-core/android-container/runtime/src/viewport_hap/native/
 *       dijun_anco_viewport_napi.c
 * 协议契约：profiles/xiaomi/munch/viewport/munch_vp_proto.h
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "munch_vp_proto.h"
#include "munch_vp_bridge.h"

static int mv_send_touch(int fd, const munch_vp_touch_frame_t *t);
static int mv_connect_unix(const char *path, int sock_type);
static int mv_recv_pkt(int fd, munch_vp_wire_msg_t *out_msg, int *dmabuf_fd, int *fence_fd);
static int mv_ctrl_send(int fd, uint16_t msg_type, uint32_t slot_id, uint64_t seq);
static int mv_ctrl_alloc_slot(int fd, uint64_t req_seq, int *out_slot, int *out_status);
static int mv_shm_attach(const char *path, munch_vsync_shm_t **out);
static void mv_shm_detach(munch_vsync_shm_t *s);

/* ------------------------------------------------------------------ */
/* OH 运行时接口（仅真机路径声明；host-test 路径整体排除）              */
/* ------------------------------------------------------------------ */
#if defined(__OHOS__) && !defined(MUNCH_HOST_VIEW_TEST)

#include <ace/xcomponent/native_interface_xcomponent.h>
#include <napi/native_api.h>
#include <native_buffer/native_buffer.h>
#include <native_window/external_window.h>
#include <poll.h>
#include <pthread.h>

struct munch_view_ctx {
    OHNativeWindow       *window;
    OH_NativeXComponent  *xcomp;
    OH_NativeXComponent_Callback  xc_cb;
    OH_NativeXComponent_MouseEvent_Callback mouse_cb;
    vp_bridge_t         *bridge;
    munch_vsync_shm_t   *shm;
    int                   consumer_fd;
    int                   touch_fd;
    int                   control_fd;
    int                   control_slot;   /* -1 未分配 */
    uint32_t              next_seq;
    pthread_t             worker;
    int                   worker_started;
};

static struct munch_view_ctx *g_view = NULL;

static struct munch_view_ctx *mv_view_acquire(void) {
    if (!g_view) {
        g_view = calloc(1, sizeof(*g_view));
        if (g_view) {
            g_view->consumer_fd = -1; g_view->touch_fd = -1;
            g_view->control_fd = -1; g_view->control_slot = -1;
        }
    }
    return g_view;
}

static uint8_t mv_map_touch_action(OH_NativeXComponent_TouchEventType t) {
    switch (t) {
        case OH_NATIVEXCOMPONENT_DOWN:  return MUNCH_TOUCH_DOWN;
        case OH_NATIVEXCOMPONENT_UP:   return MUNCH_TOUCH_UP;
        case OH_NATIVEXCOMPONENT_MOVE: return MUNCH_TOUCH_MOVE;
        default:                        return MUNCH_TOUCH_CANCEL;
    }
}

static void xc_on_surface_created(OH_NativeXComponent *xc, void *window) {
    struct munch_view_ctx *c = mv_view_acquire();
    if (c) { c->xcomp = xc; c->window = (OHNativeWindow *)window; }
}

static void xc_on_surface_changed(OH_NativeXComponent *xc, void *window) {
    struct munch_view_ctx *c = g_view;
    if (c) { c->xcomp = xc; c->window = (OHNativeWindow *)window; }
}

static void xc_on_surface_destroyed(OH_NativeXComponent *xc, void *window) {
    (void)xc; (void)window;
    if (g_view) g_view->window = NULL;
}

static void xc_on_touch_event(OH_NativeXComponent *xc, void *window) {
    struct munch_view_ctx *c = g_view;
    if (!c || c->touch_fd < 0) return;
    OH_NativeXComponent_TouchEvent te;
    memset(&te, 0, sizeof(te));
    if (OH_NativeXComponent_GetTouchEvent(xc, window, &te) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
        return;
    }
    uint32_t n = te.numPoints > 10u ? 10u : te.numPoints;
    for (uint32_t i = 0; i < n; ++i) {
        const OH_NativeXComponent_TouchPoint *p = &te.touchPoints[i];
        munch_vp_touch_frame_t f;
        memset(&f, 0, sizeof(f));
        f.magic          = MUNCH_VP_TOUCH_MAGIC;
        f.action         = mv_map_touch_action(p->type);
        f.pointer_id     = (uint8_t)(p->id & 0xff);
        f.pointer_count  = (uint8_t)n;
        f.x_q16          = (uint32_t)(p->x * 65536.0f);
        f.y_q16          = (uint32_t)(p->y * 65536.0f);
        f.pressure_q16   = (uint32_t)(p->force * 65536.0f);
        (void)mv_send_touch(c->touch_fd, &f);
    }
}

static void xc_on_mouse_event(OH_NativeXComponent *xc, void *window) {
    (void)xc; (void)window; /* TODO(G5): 鼠标事件映射为单点触摸回灌 */
}

static void xc_on_hover_event(OH_NativeXComponent *xc, bool is_hover) {
    (void)xc; (void)is_hover;
}

/* 帧泵：把桥核心队列取出的帧（dmabuf/fence 经 SCM_RIGHTS 到达）挂进 OHNativeWindow。
 * 注：dijun 56B 'DJMD' reserve 打包是其 RenderService 私有协议；munch R1 首期只做
 * fd 附着 + 几何/格式透传，BH reserve 布局待 donor RenderService 核对后补。 */
static int mv_ohos_present(struct munch_view_ctx *c, const munch_vp_wire_msg_t *msg,
                           int dmabuf_fd, int fence_fd) {
    if (!c || !c->window) {
        if (dmabuf_fd >= 0) close(dmabuf_fd);
        if (fence_fd >= 0)  close(fence_fd);
        return -EINVAL;
    }
    OHNativeWindow *win = c->window;
    OH_NativeWindow_NativeObjectReference(win);

    OHNativeWindowBuffer *nw = NULL;
    int rel_fence = -1;
    int rc = OH_NativeWindow_NativeWindowRequestBuffer(win, &nw, &rel_fence);
    if (rel_fence >= 0) {
        struct pollfd p = { .fd = rel_fence, .events = POLLIN, .revents = 0 };
        (void)poll(&p, 1, 50);
        close(rel_fence);
    }
    if (rc != 0 || !nw) {
        OH_NativeWindow_NativeObjectUnreference(win);
        if (dmabuf_fd >= 0) close(dmabuf_fd);
        if (fence_fd >= 0)  close(fence_fd);
        return -EIO;
    }

    BufferHandle *bh = OH_NativeWindow_GetBufferHandleFromNative(nw);
    if (bh && dmabuf_fd >= 0) {
        if (bh->fd >= 0) dup2(dmabuf_fd, bh->fd); else bh->fd = dmabuf_fd;
        dmabuf_fd = -1;
    }
    struct Rect rect = { .x = 0, .y = 0, .w = msg->width, .h = msg->height };
    Region reg = { .rects = &rect, .rectNumber = 1 };
    if (OH_NativeWindow_NativeWindowFlushBuffer(win, nw, fence_fd, reg) != 0) {
        OH_NativeWindow_NativeWindowAbortBuffer(win, nw);
    }
    fence_fd = -1; /* FlushBuffer 接管 fence 所有权 */
    OH_NativeWindow_NativeObjectUnreference(win);

    if (dmabuf_fd >= 0) close(dmabuf_fd);
    if (fence_fd >= 0)  close(fence_fd);
    return 0;
}

/* 消费侧 worker：阻塞读 consumer socket，逐帧送进 NativeWindow 帧泵。
 * disconnect 关闭 consumer_fd 后 recv_pkt 返回非 0，线程自然退出。 */
static void *mv_ohos_worker(void *arg) {
    struct munch_view_ctx *c = arg;
    while (c && c->consumer_fd >= 0) {
        munch_vp_wire_msg_t msg;
        int dma = -1, fence = -1;
        if (mv_recv_pkt(c->consumer_fd, &msg, &dma, &fence) != 0) break;
        (void)mv_ohos_present(c, &msg, dma, fence);
    }
    return NULL;
}

/* connectViewport(consumer_sock, touch_sock[, control_sock])：
 *   consumer_sock — viewport_consumer.sock 帧广播通道（SOCK_SEQPACKET，传帧头 + SCM_RIGHTS fd）
 *   touch_sock    — viewport_touch.sock 触摸回灌通道（SOCK_SEQPACKET）
 *   control_sock  — viewport.sock 控制口（可选）：HELLO 报到 → ALLOC_SLOT → 收 RESP 取 slot_id */
static napi_value mv_napi_connect(napi_env env, napi_callback_info info) {
    struct munch_view_ctx *c = mv_view_acquire();
    size_t argc = 3;
    napi_value args[3];
    (void)napi_get_cb_info(env, info, &argc, args, NULL, NULL);
    char vp_s[256] = {0}, tc_s[256] = {0}, ctrl_s[256] = {0};
    size_t ln = 0;
    if (argc >= 1) (void)napi_get_value_string_utf8(env, args[0], vp_s, sizeof(vp_s), &ln);
    if (argc >= 2) (void)napi_get_value_string_utf8(env, args[1], tc_s, sizeof(tc_s), &ln);
    if (argc >= 3) (void)napi_get_value_string_utf8(env, args[2], ctrl_s, sizeof(ctrl_s), &ln);
    if (vp_s[0]) {
        if (c->consumer_fd >= 0) close(c->consumer_fd);
        c->consumer_fd = mv_connect_unix(vp_s, SOCK_SEQPACKET);
    }
    if (tc_s[0]) {
        if (c->touch_fd >= 0) close(c->touch_fd);
        c->touch_fd = mv_connect_unix(tc_s, SOCK_SEQPACKET);
    }
    /* 控制口：HELLO 报到 → ALLOC_SLOT，收 ALLOC_SLOT_RESP 取已分配槽号；
     * 握手失败不阻断 consumer/touch 帧泵，control_fd 复位待重试。 */
    if (ctrl_s[0]) {
        if (c->control_fd >= 0) close(c->control_fd);
        c->control_fd = mv_connect_unix(ctrl_s, SOCK_SEQPACKET);
        c->control_slot = -1;
        if (c->control_fd >= 0) {
            uint64_t hello_seq = ++c->next_seq;
            if (mv_ctrl_send(c->control_fd, MUNCH_VP_MSG_HELLO, 0, hello_seq) != 0) {
                close(c->control_fd); c->control_fd = -1;
            } else {
                int st = -1;
                if (mv_ctrl_alloc_slot(c->control_fd, ++c->next_seq,
                                       &c->control_slot, &st) != 0) {
                    c->control_slot = -1;   /* 分配失败：保留控制口，槽位待后续重试 */
                }
            }
        }
    }
    /* 挂载宿主 VSync 相位 SHM（只读）；失败不阻塞帧泵，shm 保持 NULL */
    if (!c->shm) (void)mv_shm_attach(MUNCH_VSYNC_SHM_HOST_PATH, &c->shm);
    if (!c->worker_started && c->consumer_fd >= 0) {
        if (pthread_create(&c->worker, NULL, mv_ohos_worker, c) == 0) {
            pthread_detach(c->worker);
            c->worker_started = 1;
        }
    }
    napi_value v = NULL;
    napi_get_boolean(env, c->consumer_fd >= 0 || c->touch_fd >= 0 || c->control_fd >= 0, &v);
    return v;
}

static napi_value mv_napi_disconnect(napi_env env, napi_callback_info info) {
    (void)env; (void)info;
    if (g_view) {
        if (g_view->control_fd >= 0) {
            if (g_view->control_slot >= 0) {
                (void)mv_ctrl_send(g_view->control_fd, MUNCH_VP_MSG_RELEASE_SLOT,
                                   (uint32_t)g_view->control_slot, g_view->next_seq);
            }
            close(g_view->control_fd);
            g_view->control_fd = -1;
            g_view->control_slot = -1;
        }
        if (g_view->consumer_fd >= 0) close(g_view->consumer_fd);
        if (g_view->touch_fd >= 0) close(g_view->touch_fd);
        g_view->consumer_fd = -1;
        g_view->touch_fd = -1;
        if (g_view->shm) { mv_shm_detach(g_view->shm); g_view->shm = NULL; }
        g_view->window = NULL;
    }
    napi_value v = NULL;
    napi_get_boolean(env, true, &v);
    return v;
}

static napi_value mv_napi_status(napi_env env, napi_callback_info info) {
    (void)env; (void)info;
    napi_value v = NULL;
    napi_create_string_utf8(env, "{\"ok\":true}", NAPI_AUTO_LENGTH, &v);
    return v;
}

static napi_value mv_init_module(napi_env env, napi_value exports) {
    napi_property_descriptor props[] = {
        { "connectViewport",    NULL, mv_napi_connect,    NULL, NULL, NULL, napi_default, NULL },
        { "disconnectViewport", NULL, mv_napi_disconnect, NULL, NULL, NULL, napi_default, NULL },
        { "getViewportStatusJson", NULL, mv_napi_status, NULL, NULL, NULL, napi_default, NULL },
    };
    (void)napi_define_properties(env, exports, sizeof(props) / sizeof(props[0]), props);

    napi_value xc_val = NULL;
    if (napi_get_named_property(env, exports, OH_NATIVE_XCOMPONENT_OBJ, &xc_val) == napi_ok && xc_val) {
        OH_NativeXComponent *xc = NULL;
        if (napi_unwrap(env, xc_val, (void **)&xc) == napi_ok && xc) {
            struct munch_view_ctx *c = mv_view_acquire();
            c->xcomp = xc;
            c->xc_cb.OnSurfaceCreated   = xc_on_surface_created;
            c->xc_cb.OnSurfaceChanged   = xc_on_surface_changed;
            c->xc_cb.OnSurfaceDestroyed = xc_on_surface_destroyed;
            c->xc_cb.DispatchTouchEvent = xc_on_touch_event;
            (void)OH_NativeXComponent_RegisterCallback(xc, &c->xc_cb);
            c->mouse_cb.DispatchMouseEvent = xc_on_mouse_event;
            c->mouse_cb.DispatchHoverEvent = xc_on_hover_event;
            (void)OH_NativeXComponent_RegisterMouseEventCallback(xc, &c->mouse_cb);
        }
    }
    return exports;
}

static napi_module g_munch_view_mod = {
    .nm_version = 1,
    .nm_flags = 0,
    .nm_filename = NULL,
    .nm_register_func = mv_init_module,
    .nm_modname = "munch_viewport",
    .nm_priv = NULL,
    .reserved = { 0 },
};

__attribute__((constructor))
static void mv_register_module(void) {
    napi_module_register(&g_munch_view_mod);
}

#else /* host-test 路径 */

struct munch_view_ctx {
    vp_bridge_t         *bridge;
    int                  consumer_fd;
    int                  touch_fd;
    int                  control_fd;
    int                  control_slot;
    uint32_t             next_seq;
    uint64_t             frames_rx;
    uint64_t             frames_valid;
    uint64_t             touch_rx;
};

#endif

/* ------------------------------------------------------------------ */
/* POSIX 协议层（两路径共用）                                          */
/* ------------------------------------------------------------------ */

static int mv_str_copy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return -EINVAL;
    size_t i = 0;
    if (src) {
        while (i + 1 < cap && src[i] != '\0') { dst[i] = src[i]; ++i; }
    }
    dst[i] = '\0';
    return 0;
}

static int mv_connect_unix(const char *path, int sock_type) {
    if (!path || path[0] == '\0' || strlen(path) >= sizeof(((struct sockaddr_un *)0)->sun_path)) {
        return -EINVAL;
    }
    int fd = socket(AF_UNIX, sock_type | SOCK_CLOEXEC, 0);
    if (fd < 0) return -errno;
    struct timeval tv = { .tv_sec = 0, .tv_usec = 350000 };
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    mv_str_copy(addr.sun_path, sizeof(addr.sun_path), path);
    if (connect(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0) {
        int e = -errno;
        close(fd);
        return e;
    }
    return fd;
}

/* 收一帧：wire msg + SCM_RIGHTS（dmabuf/fence，最多 2 个 fd）。
 * 成功返回 0；超时/断连返回 -EIO；长度不符返回 -EPROTO。 */
static int mv_recv_pkt(int fd, munch_vp_wire_msg_t *out_msg,
                       int *out_dmabuf_fd, int *out_fence_fd) {
    if (out_dmabuf_fd) *out_dmabuf_fd = -1;
    if (out_fence_fd)  *out_fence_fd  = -1;

    struct iovec iov = { .iov_base = out_msg, .iov_len = sizeof(*out_msg) };
    union {
        char buf[CMSG_SPACE(sizeof(int) * 2)];
        struct cmsghdr align;
    } cmsg_u;
    memset(&cmsg_u, 0, sizeof(cmsg_u));

    struct msghdr mh;
    memset(&mh, 0, sizeof(mh));
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = cmsg_u.buf;
    mh.msg_controllen = sizeof(cmsg_u.buf);

    ssize_t got = recvmsg(fd, &mh, MSG_CMSG_CLOEXEC);
    if (got != (ssize_t)sizeof(*out_msg)) {
        return (got <= 0) ? -EIO : -EPROTO;
    }

    int rx[2] = {-1, -1};
    size_t n_rx = 0;
    for (struct cmsghdr *cm = CMSG_FIRSTHDR(&mh); cm != NULL; cm = CMSG_NXTHDR(&mh, cm)) {
        if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS) {
            size_t nf = (cm->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            int tmp[4] = {-1, -1, -1, -1};
            if (nf > 4) nf = 4;
            memcpy(tmp, CMSG_DATA(cm), nf * sizeof(int));
            for (size_t i = 0; i < nf; ++i) {
                if (n_rx < 2) rx[n_rx++] = tmp[i];
                else if (tmp[i] >= 0) close(tmp[i]);
            }
        }
    }

    size_t idx = 0;
    if ((out_msg->flags & MUNCH_VP_FLAG_HAS_DMABUF_FD) != 0u && idx < n_rx) {
        if (out_dmabuf_fd) *out_dmabuf_fd = rx[idx++];
        else close(rx[idx++]);
    } else if (idx == 0 && n_rx > 0 &&
               (out_msg->flags & (MUNCH_VP_FLAG_HAS_DMABUF_FD | MUNCH_VP_FLAG_HAS_FENCE_FD)) == 0u) {
        if (out_dmabuf_fd) *out_dmabuf_fd = rx[idx++];
        else close(rx[idx++]);
    }
    if ((out_msg->flags & MUNCH_VP_FLAG_HAS_FENCE_FD) != 0u && idx < n_rx) {
        if (out_fence_fd) *out_fence_fd = rx[idx++];
        else close(rx[idx++]);
    }
    while (idx < n_rx) {
        if (rx[idx] >= 0) close(rx[idx]);
        idx++;
    }
    return 0;
}

/* 回灌一帧触摸事件到宿主桥（OH→宿主方向）。 */
static int mv_send_touch(int fd, const munch_vp_touch_frame_t *t) {
    struct iovec iov = { .iov_base = (void *)t, .iov_len = sizeof(*t) };
    struct msghdr mh;
    memset(&mh, 0, sizeof(mh));
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    return sendmsg(fd, &mh, MSG_NOSIGNAL) == (ssize_t)sizeof(*t) ? 0 : -EIO;
}

/* 控制口发送一条控制消息（HELLO/ALLOC_SLOT/RELEASE_SLOT/QUERY_STATS），无 SCM_RIGHTS。
 * 72B wire msg；契约面板常量预填，seq 用于请求-响应配对回显。 */
static int mv_ctrl_send(int fd, uint16_t msg_type, uint32_t slot_id, uint64_t seq) {
    if (fd < 0) return -EINVAL;
    munch_vp_wire_msg_t m;
    memset(&m, 0, sizeof(m));
    m.magic       = MUNCH_VP_MAGIC;
    m.msg_type    = msg_type;
    m.slot_id     = slot_id;
    m.width       = MUNCH_DISP_WIDTH;
    m.height      = MUNCH_DISP_HEIGHT;
    m.stride      = MUNCH_DISP_STRIDE_BYTES;
    m.drm_format  = MUNCH_DRM_FORMAT_ABGR8888;
    m.modifier    = MUNCH_DRM_MOD_LINEAR;
    m.frame_seq   = seq;
    m.flags       = 0;

    struct iovec iov = { .iov_base = &m, .iov_len = sizeof(m) };
    struct msghdr mh;
    memset(&mh, 0, sizeof(mh));
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    return sendmsg(fd, &mh, MSG_NOSIGNAL) == (ssize_t)sizeof(m) ? 0 : -EIO;
}

/* 控制口分配槽位：发 ALLOC_SLOT → 收 ALLOC_SLOT_RESP。
 * 校验 magic/类型/frame_seq 回显；*out_slot=槽号，*out_status=flags 低 16 位（0 OK，
 * 非 0 为 POSIX errno 绝对值）。返回 0 分配成功；-EIO 收发失败；-EPROTO 协议错配；
 * -2 桥侧无空闲槽位（*out_status 保留桥侧状态码）。 */
static int mv_ctrl_alloc_slot(int fd, uint64_t req_seq, int *out_slot, int *out_status) {
    if (fd < 0) return -EINVAL;
    if (out_slot)   *out_slot   = -1;
    if (out_status) *out_status = -1;

    if (mv_ctrl_send(fd, MUNCH_VP_MSG_ALLOC_SLOT, 0, req_seq) != 0) return -EIO;

    munch_vp_wire_msg_t rx;
    int dma = -1, fence = -1;
    if (mv_recv_pkt(fd, &rx, &dma, &fence) != 0) return -EIO;
    if (rx.magic != MUNCH_VP_MAGIC || rx.msg_type != MUNCH_VP_MSG_ALLOC_SLOT_RESP) return -EPROTO;
    if (rx.frame_seq != req_seq) return -EPROTO;

    uint32_t status = rx.flags & MUNCH_VP_RESP_STATUS_MASK;
    if (out_slot)   *out_slot   = (int)rx.slot_id;
    if (out_status) *out_status = (int)status;
    return status == 0u ? 0 : -2;
}

/* 挂载宿主 VSync 相位 SHM（只读，MAP_SHARED）；校验 magic。
 * 成功返回 0 并在 *out 返回映射区；失败 *out=NULL。两路径共用。 */
static int mv_shm_attach(const char *path, munch_vsync_shm_t **out) {
    if (!out) return -EINVAL;
    *out = NULL;
    if (!path || path[0] == '\0') return -EINVAL;

    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;

    void *p = mmap(NULL, sizeof(munch_vsync_shm_t), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return -errno;

    const munch_vsync_shm_t *s = p;
    if (s->magic != MUNCH_VSYNC_SHM_MAGIC) {
        munmap(p, sizeof(munch_vsync_shm_t));
        return -EBADF;
    }
    *out = p;
    return 0;
}

static void mv_shm_detach(munch_vsync_shm_t *s) {
    if (s) munmap(s, sizeof(munch_vsync_shm_t));
}

/* ------------------------------------------------------------------ */
/* host-test 端到端自测                                                */
/* ------------------------------------------------------------------ */
#ifdef MUNCH_HOST_VIEW_TEST

static int g_checks = 0;
static int g_fails  = 0;

#define CHECK(cond, label) do { \
    ++g_checks; \
    if (cond) { printf("  [ok] %s\n", label); } \
    else { ++g_fails; printf("  [FAIL] %s\n", label); } \
} while (0)

static int selftest(void) {
    vp_bridge_t bridge;
    vp_bridge_init(&bridge, NULL);

    int sp[2] = {-1, -1};
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sp) != 0) {
        printf("FATAL: socketpair: %s\n", strerror(errno));
        return 1;
    }
    int consumer = sp[0];
    int feeder   = sp[1];

    /* 1) 构造一帧 QUEUE_FRAME（1080×2400 / stride 4352 / ABGR8888） */
    munch_vp_wire_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.magic       = MUNCH_VP_MAGIC;
    msg.msg_type    = MUNCH_VP_MSG_QUEUE_FRAME;
    msg.slot_id     = 0;
    msg.width       = MUNCH_DISP_WIDTH;
    msg.height      = MUNCH_DISP_HEIGHT;
    msg.stride      = MUNCH_DISP_STRIDE_BYTES;
    msg.drm_format  = MUNCH_DRM_FORMAT_ABGR8888;
    msg.modifier    = MUNCH_DRM_MOD_LINEAR;
    msg.frame_seq   = 1;
    msg.timestamp_ns = 0;
    msg.flags       = MUNCH_VP_FLAG_HAS_DMABUF_FD;

    char err[96] = {0};
    CHECK(vp_validate_frame(&msg, err, sizeof(err)), "帧校验通过（munch 契约常量）");

    /* SCM_RIGHTS 带一个 /dev/null fd 充当 dmabuf */
    int null_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    CHECK(null_fd >= 0, "open /dev/null 作为 dmabuf 占位 fd");

    struct iovec iov = { .iov_base = &msg, .iov_len = sizeof(msg) };
    union {
        char buf[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } cmsg_u;
    memset(&cmsg_u, 0, sizeof(cmsg_u));
    struct msghdr mh;
    memset(&mh, 0, sizeof(mh));
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = cmsg_u.buf;
    mh.msg_controllen = sizeof(cmsg_u.buf);
    struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
    cm->cmsg_level = SOL_SOCKET;
    cm->cmsg_type = SCM_RIGHTS;
    cm->cmsg_len   = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(cm), &null_fd, sizeof(int));
    mh.msg_controllen = CMSG_SPACE(sizeof(int));

    ssize_t w = sendmsg(feeder, &mh, MSG_NOSIGNAL);
    CHECK(w == (ssize_t)sizeof(msg), "feeder 写出 QUEUE_FRAME 消息");

    /* 2) 消费侧收包 + 入队 */
    munch_vp_wire_msg_t rx;
    int dmabuf = -1, fence = -1;
    int rc = mv_recv_pkt(consumer, &rx, &dmabuf, &fence);
    CHECK(rc == 0, "消费侧 recv_pkt 成功");
    CHECK(rx.frame_seq == 1 && rx.width == MUNCH_DISP_WIDTH, "帧字段回读一致");
    CHECK(dmabuf >= 0, "SCM_RIGHTS dmabuf fd 被接收");

    int slot = vp_alloc_slot(&bridge);
    CHECK(slot >= 0, "round-robin 分配到空闲槽位");
    CHECK(vp_queue_frame(&bridge, &rx, dmabuf, -1) == 0, "帧入队桥核心");

    /* 3) 上屏标记 + 释放 */
    CHECK(vp_mark_presented(&bridge, (uint32_t)slot) == 0, "标记 PRESENTED");
    CHECK(vp_release_slot(&bridge, (uint32_t)slot) == 0, "释放槽位回 FREE");
    CHECK(bridge.stat_released == 1, "释放计数 = 1");

    /* 4) 触摸帧编解码闭环 */
    munch_vp_touch_frame_t touch;
    memset(&touch, 0, sizeof(touch));
    touch.magic        = MUNCH_VP_TOUCH_MAGIC;
    touch.action       = MUNCH_TOUCH_DOWN;
    touch.pointer_id   = 0;
    touch.pointer_count = 1;
    touch.x_q16        = (uint32_t)(540u << 16);
    touch.y_q16        = (uint32_t)(1200u << 16);
    touch.pressure_q16 = (uint32_t)(0x8000u);

    int act = -1;
    uint32_t x = 0, y = 0, pr = 0;
    CHECK(vp_touch_decode(&touch, &act, &x, &y, &pr), "触摸帧解码通过");
    CHECK(act == MUNCH_TOUCH_DOWN && x == (540u << 16), "触摸动作/坐标回读一致");

    CHECK(mv_send_touch(feeder, &touch) == 0, "触摸帧回灌发送");
    munch_vp_touch_frame_t rx_touch;
    ssize_t tr = recv(consumer, &rx_touch, sizeof(rx_touch), 0);
    CHECK(tr == (ssize_t)sizeof(rx_touch), "触摸帧 socketpair 回环一致");
    CHECK(rx_touch.magic == MUNCH_VP_TOUCH_MAGIC && rx_touch.pointer_id == 0, "触摸帧字段回读一致");

    /* 5) VSync 相位 SHM 跨 mmap 只读闭环：写端造 64B 共享区，读端 attach 回读 */
    {
        const char *shm_path = "/tmp/munch-shm-test.shm";
        int wfd = open(shm_path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
        CHECK(wfd >= 0, "open 临时 VSync SHM 文件");
        CHECK(ftruncate(wfd, sizeof(munch_vsync_shm_t)) == 0, "截断 SHM 到 64B");
        munch_vsync_shm_t *w = mmap(NULL, sizeof(munch_vsync_shm_t), PROT_READ | PROT_WRITE,
                                    MAP_SHARED, wfd, 0);
        CHECK(w != MAP_FAILED, "写端 mmap SHM");
        w->magic = MUNCH_VSYNC_SHM_MAGIC;
        w->version = 1;
        atomic_store(&w->period_ns, MUNCH_HOST_HW_VSYNC_NS);
        atomic_store(&w->seq, 7);
        atomic_store(&w->host_publish_cnt, 3);
        msync(w, sizeof(*w), MS_SYNC);
        close(wfd);

        munch_vsync_shm_t *r = NULL;
        CHECK(mv_shm_attach(shm_path, &r) == 0, "读端 attach VSync SHM（magic 校验通过）");
        CHECK(r != NULL && atomic_load(&r->period_ns) == MUNCH_HOST_HW_VSYNC_NS, "period_ns 回读一致");
        CHECK(r != NULL && atomic_load(&r->seq) == 7, "VSync seq 回读一致");
        mv_shm_detach(r);
        munmap(w, sizeof(*w));
        unlink(shm_path);
    }

    /* 6) 控制口 ALLOC_SLOT → ALLOC_SLOT_RESP 解析闭环。
     * responder 端先把 RESP 排队进 pair 接收缓冲（无独立线程），napi 侧发 ALLOC 后
     * recv 解析 RESP 的槽号/状态/seq 回显；覆盖成功与无空闲两个分支。 */
    {
        int csp[2] = {-1, -1};
        CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, csp) == 0,
              "控制口 socketpair 建立");
        int napi_ctrl = csp[0], responder = csp[1];

        /* 6a) 成功分支：responder 回 slot=0、status=0、seq=7 回显 */
        {
            munch_vp_wire_msg_t resp;
            memset(&resp, 0, sizeof(resp));
            resp.magic     = MUNCH_VP_MAGIC;
            resp.msg_type  = MUNCH_VP_MSG_ALLOC_SLOT_RESP;
            resp.slot_id   = 0;
            resp.frame_seq = 7;
            resp.flags     = 0;
            struct iovec iov = { .iov_base = &resp, .iov_len = sizeof(resp) };
            struct msghdr mh; memset(&mh, 0, sizeof(mh));
            mh.msg_iov = &iov; mh.msg_iovlen = 1;
            CHECK(sendmsg(responder, &mh, MSG_NOSIGNAL) == (ssize_t)sizeof(resp),
                  "responder 排队成功 RESP");
            int slot_r = -1, st = -1;
            int rc_a = mv_ctrl_alloc_slot(napi_ctrl, 7, &slot_r, &st);
            CHECK(rc_a == 0, "ALLOC 成功返回 0");
            CHECK(slot_r == 0 && st == 0, "RESP 槽号/状态解析一致（slot 0, status 0）");
        }

        /* 6b) 失败分支：responder 回 status=2（EAGAIN 绝对值），无空闲槽 */
        {
            munch_vp_wire_msg_t resp;
            memset(&resp, 0, sizeof(resp));
            resp.magic     = MUNCH_VP_MAGIC;
            resp.msg_type  = MUNCH_VP_MSG_ALLOC_SLOT_RESP;
            resp.slot_id   = 0;
            resp.frame_seq = 9;
            resp.flags     = 2u & MUNCH_VP_RESP_STATUS_MASK;
            struct iovec iov = { .iov_base = &resp, .iov_len = sizeof(resp) };
            struct msghdr mh; memset(&mh, 0, sizeof(mh));
            mh.msg_iov = &iov; mh.msg_iovlen = 1;
            CHECK(sendmsg(responder, &mh, MSG_NOSIGNAL) == (ssize_t)sizeof(resp),
                  "responder 排队失败 RESP");
            int slot_r = -1, st = -1;
            int rc_a = mv_ctrl_alloc_slot(napi_ctrl, 9, &slot_r, &st);
            CHECK(rc_a == -2, "ALLOC 失败返回 -2");
            CHECK(st == 2, "RESP 失败状态码解析一致（status=2）");
        }

        close(napi_ctrl);
        close(responder);
    }

    close(consumer);
    close(feeder);
    close(null_fd);

    printf("selftest: %d checks, %d fails\n", g_checks, g_fails);
    if (g_fails == 0) {
        printf("\"selftest\":\"PASS\"\n");
        return 0;
    }
    printf("\"selftest\":\"FAIL\"\n");
    return 1;
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--selftest") == 0) {
        return selftest();
    }
    /* host-test 模式：无 OH 运行时，不进入常驻帧泵；真机路径见 __OHOS__ 段。 */
    fprintf(stderr, "munch_viewport_napi: host-test build, use --selftest\n");
    return 0;
}

#endif /* MUNCH_HOST_VIEW_TEST */
