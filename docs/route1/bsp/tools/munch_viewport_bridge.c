/* SPDX-License-Identifier: Apache-2.0
 * munch_viewport_bridge.c — 宿主侧视口桥线程骨架（R1 sidecar，munch）
 *
 * 线程模型（见 ROUTE1-G4-BRIDGE.md §2）：
 *   - accept 线程：监听 viewport.sock，每连接起一个 reader 线程
 *   - reader 线程：recvmsg 收 72B 帧头 + SCM_RIGHTS fd，校验/入队，不碰 DRM
 *   - present 线程（单条，串行 flip）：fence wait → DRM import → pageflip → wait_flip，
 *     再 vp_mark_presented 发布 VSync 相位；保证 flip 顺序与提交顺序一致
 *   - touch 线程：收 viewport_touch.sock 32B 触摸帧，映射 uinput 注入
 *   - vsync 线程：纯 POSIX 120Hz 定时器发布 SHM 相位（去 OH 化兜底）
 *
 * 本骨架离线可编译/语法检查；真机挂钩（DRM open/PRIME 导入/pageflip、uinput 注入、
 * socket accept 实战）在宿主域落地时填进 ops 表，桥核心状态机/校验/计数复用
 * `munch_vp_bridge.c`。不直开 kgsl、不初始化厂商 EGL（裸 PID1 直连线已五轮真机判死）。
 *
 * 编译（语法检查，host）：
 *   gcc -fsyntax-only -Wall -Wextra -pthread -I<viewport> munch_viewport_bridge.c
 * 交叉静态链接入真机时：与 munch_vp_bridge.c 一起编入宿主桥 ELF。
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "munch_vp_bridge.h"

/* ---- DRM / 触摸挂钩表：真机宿主域填实现，骨架内为占位 ---- */
struct vp_drm_ops {
    /* dmabuf → PRIME fb；成功写 *fb 返回 0 */
    int (*import_fd)(int dmabuf_fd, uint32_t w, uint32_t h, uint32_t stride,
                     uint32_t fmt, uint64_t mod, void **fb);
    int (*pageflip)(void *fb);
    int (*wait_flip)(void);
};

struct vp_touch_ops {
    int (*inject)(int action, uint32_t x_q16, uint32_t y_q16, uint32_t pressure_q16);
};

typedef struct {
    vp_bridge_t *br;
    const struct vp_drm_ops *drm;
    const struct vp_touch_ops *touch;
    munch_vsync_shm_t shm;
    pthread_t accept_thr;
    pthread_t present_thr;
    pthread_t touch_thr;
    pthread_t vsync_thr;
    atomic_int stop;
} vp_host_t;

static uint64_t mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* ---- reader 连接上下文 ---- */
typedef struct {
    vp_host_t *host;
    int conn_fd;
} vp_conn_t;

/* 单帧解析：校验在桥核心完成；返回 0 入队成功，-1 非法 */
static int handle_frame(vp_host_t *host, const munch_vp_wire_msg_t *msg, int dmabuf_fd)
{
    switch (msg->msg_type) {
    case MUNCH_VP_MSG_HELLO:
        /* 报到：协商面板 1080×2400 / stride 4352 / ABGR8888 LINEAR（契约默认） */
        return 0;
    case MUNCH_VP_MSG_ALLOC_SLOT:
        return vp_alloc_slot(host->br) >= 0 ? 0 : -2;
    case MUNCH_VP_MSG_QUEUE_FRAME:
        return vp_queue_frame(host->br, msg, dmabuf_fd);
    case MUNCH_VP_MSG_RELEASE_SLOT:
        return vp_release_slot(host->br, msg->slot_id);
    case MUNCH_VP_MSG_QUERY_STATS:
        return 0;
    default:
        return -1;
    }
}

/* reader 线程：收帧 → 入队；不做 DRM 操作 */
static void *reader_thread(void *arg)
{
    vp_conn_t *c = arg;
    vp_host_t *host = c->host;
    for (;;) {
        munch_vp_wire_msg_t msg;
        int dmabuf_fd = -1;
        struct msghdr msgh;
        struct iovec iov;
        char cmsg[CMSG_SPACE(sizeof(int))];
        memset(&msgh, 0, sizeof(msgh));
        memset(cmsg, 0, sizeof(cmsg));
        iov.iov_base = &msg;
        iov.iov_len = sizeof(msg);
        msgh.msg_iov = &iov;
        msgh.msg_iovlen = 1;
        msgh.msg_control = cmsg;
        msgh.msg_controllen = sizeof(cmsg);

        ssize_t r = recvmsg(c->conn_fd, &msgh, 0);
        if (r != (ssize_t)sizeof(msg)) break;
        for (struct cmsghdr *cm = CMSG_FIRSTHDR(&msgh); cm; cm = CMSG_NXTHDR(&msgh, cm)) {
            if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS)
                memcpy(&dmabuf_fd, CMSG_DATA(cm), sizeof(int));
        }
        handle_frame(host, &msg, dmabuf_fd);
    }
    close(c->conn_fd);
    free(c);
    return NULL;
}

/* present 线程：串行上屏；fb/导入由 DRM ops 填实现 */
static void *present_thread(void *arg)
{
    vp_host_t *host = arg;
    while (!atomic_load(&host->stop)) {
        for (uint32_t i = 0; i < MUNCH_VP_MAX_SLOTS; ++i) {
            vp_slot_t *s = &host->br->slots[i];
            if (s->state != VP_SLOT_QUEUED) continue;
            void *fb = NULL;
            if (host->drm && host->drm->import_fd &&
                host->drm->import_fd(s->dmabuf_fd, s->width, s->height, s->stride,
                                     s->format, s->modifier, &fb) == 0 &&
                host->drm->pageflip && host->drm->pageflip(fb) == 0 &&
                host->drm->wait_flip) {
                host->drm->wait_flip();
            }
            vp_mark_presented(host->br, i);
        }
        usleep(1000);
    }
    return NULL;
}

/* VSync 兜底线程：纯 POSIX 120Hz 定时器发布 SHM 相位。
 * 参照 dijun 桥靠 OH_NativeVSync(libnative_vsync.z.so) 驱动；本骨架不携带 OH native 库，
 * 改为定时器节拍（真机也可换成 DRM vblank wait），host 侧对 OH native 子集零依赖。 */
static void *vsync_thread(void *arg)
{
    vp_host_t *host = arg;
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    while (!atomic_load(&host->stop)) {
        next.tv_nsec += (long)MUNCH_HOST_HW_VSYNC_NS;
        while (next.tv_nsec >= 1000000000L) {
            next.tv_nsec -= 1000000000L;
            next.tv_sec += 1;
        }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        if (atomic_load(&host->stop)) break;
        vp_publish_vsync(host->br, mono_ns());
    }
    return NULL;
}

/* touch 线程：解码触摸帧 → uinput 注入（ops 填实现）。
 * TODO(上机)：bind/accept MUNCH_TOUCH_SOCK，recvmsg 收 32B 触摸帧后解码注入。 */
static void *touch_thread(void *arg)
{
    vp_host_t *host = arg;
    (void)host;
    while (!atomic_load(&host->stop)) {
        usleep(10000);
    }
    return NULL;
}

/* accept 线程：建 socket 目录、bind、accept 后起 reader */
static int bind_viewport_socket(const char *path)
{
    struct sockaddr_un sa;
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    snprintf(sa.sun_path, sizeof(sa.sun_path), "%s", path);
    unlink(path);
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) { close(fd); return -1; }
    chmod(path, 0666);
    listen(fd, 4);
    return fd;
}

static void *accept_thread(void *arg)
{
    vp_host_t *host = arg;
    int vfd = bind_viewport_socket(MUNCH_VIEWPORT_SOCK);
    if (vfd < 0) return NULL;
    while (!atomic_load(&host->stop)) {
        int cf = accept(vfd, NULL, NULL);
        if (cf < 0) continue;
        vp_conn_t *c = malloc(sizeof(*c));
        if (!c) { close(cf); continue; }
        c->host = host;
        c->conn_fd = cf;
        pthread_t th;
        pthread_create(&th, NULL, reader_thread, c);
        pthread_detach(th);
    }
    close(vfd);
    return NULL;
}

int main(void)
{
    vp_host_t host;
    vp_bridge_t br;
    memset(&host, 0, sizeof(host));
    memset(&br, 0, sizeof(br));
    vp_bridge_init(&br, &host.shm);
    host.br = &br;

    mkdir(MUNCH_IPC_RUN_DIR, 0755);
    pthread_create(&host.accept_thr, NULL, accept_thread, &host);
    pthread_create(&host.present_thr, NULL, present_thread, &host);
    pthread_create(&host.touch_thr, NULL, touch_thread, &host);
    pthread_create(&host.vsync_thr, NULL, vsync_thread, &host);

    pthread_join(host.accept_thr, NULL);
    atomic_store(&host.stop, 1);
    pthread_join(host.present_thr, NULL);
    pthread_join(host.touch_thr, NULL);
    pthread_join(host.vsync_thr, NULL);
    return 0;
}
