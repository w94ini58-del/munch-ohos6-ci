/* SPDX-License-Identifier: Apache-2.0
 * munch_viewport_bridge.c — 宿主侧视口桥线程骨架（R1 sidecar，munch）
 *
 * 线程模型（见 ROUTE1-G4-BRIDGE.md §2）：
 *   - accept 线程：监听 viewport.sock，每连接起一个 reader 线程
 *   - reader 线程：recvmsg 收 72B 帧头 + SCM_RIGHTS fd，校验/入队，不碰 DRM
 *   - present 线程（单条，串行 flip）：fence wait → DRM import → pageflip → wait_flip，
 *     再 vp_mark_presented 发布 VSync 相位；保证 flip 顺序与提交顺序一致
 *   - touch 线程：收 viewport_touch.sock 32B 触摸帧，映射 uinput 注入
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
#include <poll.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "munch_vp_bridge.h"

/* ---- DRM / 触摸挂钩表：真机宿主域填实现，骨架内为占位 ---- */
/* DRM/触摸 ops 挂钩表类型见 munch_vp_bridge.h；mp_* 适配层见 vp_drm_mp.c */
extern int vp_mp_drm_open(void);
extern const struct vp_drm_ops *vp_mp_drm_ops(void);
extern int vp_uinput_touch_open(void);
extern const struct vp_touch_ops *vp_uinput_touch_ops(void);

typedef struct {
    vp_bridge_t *br;
    const struct vp_drm_ops *drm;
    const struct vp_touch_ops *touch;
    munch_vsync_shm_t shm_local;
    munch_vsync_shm_t *shm;
    int shm_fd;
    int shm_mapped;
    pthread_t accept_thr;
    pthread_t present_thr;
    pthread_t touch_thr;
    pthread_t vsync_thr;
    atomic_int stop;
    pthread_mutex_t stats_lock;
    int stats_fd;
} vp_host_t;

/* 把 VSync 相位 SHM 落到共享文件（MAP_SHARED），供 OH 消费侧只读 mmap 同路径；
 * 建目录/打开/截断/映射任一失败则回退到进程内嵌 shm_local（桩阶段不跨进程）。 */
#define MUNCH_BRIDGE_STATS_PATH MUNCH_IPC_RUN_DIR "/bridge.stats"
static void host_shm_init(vp_host_t *host)
{
    host->shm = &host->shm_local;
    host->shm_fd = -1;
    host->shm_mapped = 0;
    host->stats_fd = -1;

    mkdir(MUNCH_VIRT_BASE_DIR, 0755);
    if (mkdir(MUNCH_IPC_RUN_DIR, 0755) < 0 && errno != EEXIST) return;

    int fd = open(MUNCH_VSYNC_SHM_HOST_PATH, O_RDWR | O_CREAT, 0666);
    if (fd < 0) return;
    if (ftruncate(fd, (off_t)sizeof(munch_vsync_shm_t)) != 0) { close(fd); return; }

    void *p = mmap(NULL, sizeof(munch_vsync_shm_t), PROT_READ | PROT_WRITE,
                   MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) { close(fd); return; }

    host->shm = p;
    host->shm_fd = fd;
    host->shm_mapped = 1;

    host->stats_fd = open(MUNCH_BRIDGE_STATS_PATH, O_RDWR | O_CREAT | O_TRUNC, 0666);
}

/* 累计计数快照落盘（JSON 单行），供外部只读回收 queued/presented/released/dropped 硬证据。
 * reader 与 present 线程并发，stats_lock 保护文件偏移与写入。 */
static void stats_snapshot(vp_host_t *host)
{
    if (!host->br) return;
    pthread_mutex_lock(&host->stats_lock);
    if (host->stats_fd >= 0) {
        char buf[512];
        const vp_bridge_t *br = host->br;
        int n = snprintf(buf, sizeof(buf),
            "{\"queued\":%llu,\"presented\":%llu,\"dropped\":%llu,\"released\":%llu,"
            "\"slots\":[%d,%d,%d,%d]}\n",
            (unsigned long long)br->stat_queued,
            (unsigned long long)br->stat_presented,
            (unsigned long long)br->stat_dropped,
            (unsigned long long)br->stat_released,
            br->slots[0].state, br->slots[1].state, br->slots[2].state, br->slots[3].state);
        lseek(host->stats_fd, 0, SEEK_SET);
        (void)ftruncate(host->stats_fd, 0);
        if (n > 0) (void)write(host->stats_fd, buf, (size_t)n);
    }
    pthread_mutex_unlock(&host->stats_lock);
}

static uint64_t mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static int bind_viewport_socket(const char *path);

/* ---- reader 连接上下文 ---- */
typedef struct {
    vp_host_t *host;
    int conn_fd;
} vp_conn_t;

/* 回写 ALLOC_SLOT 响应（复用 72B wire msg）。conn_fd<0（离线自测直调）时跳过写回。 */
static void send_alloc_resp(int conn_fd, const munch_vp_wire_msg_t *req,
                           int status, uint32_t slot_id)
{
    if (conn_fd < 0) return;
    munch_vp_wire_msg_t resp;
    memset(&resp, 0, sizeof(resp));
    resp.magic      = MUNCH_VP_MAGIC;
    resp.msg_type   = MUNCH_VP_MSG_ALLOC_SLOT_RESP;
    resp.slot_id    = slot_id;
    resp.frame_seq  = req->frame_seq;
    resp.flags      = (uint32_t)(status < 0 ? (unsigned)(-status) : (unsigned)status)
                      & MUNCH_VP_RESP_STATUS_MASK;
    struct msghdr msgh;
    struct iovec iov;
    memset(&msgh, 0, sizeof(msgh));
    iov.iov_base = &resp;
    iov.iov_len  = sizeof(resp);
    msgh.msg_iov = &iov;
    msgh.msg_iovlen = 1;
    (void)sendmsg(conn_fd, &msgh, MSG_NOSIGNAL);
}

/* 单帧解析：校验在桥核心完成。
 * 返回值：HELLO/QUEUE/RELEASE/QUERY 成功 0；ALLOC_SLOT 成功返回槽号(>=0)；
 * 失败返回负 errno（-1 非法 / -2 无空闲槽位）。conn_fd<0 时不回写 RESP。 */
static int handle_frame(vp_host_t *host, const munch_vp_wire_msg_t *msg,
                        int dmabuf_fd, int fence_fd, int conn_fd)
{
    switch (msg->msg_type) {
    case MUNCH_VP_MSG_HELLO:
        /* 报到：协商面板 1080×2400 / stride 4352 / ABGR8888 LINEAR（契约默认） */
        return 0;
    case MUNCH_VP_MSG_ALLOC_SLOT: {
        int slot = vp_alloc_slot(host->br);
        if (slot < 0) {
            send_alloc_resp(conn_fd, msg, -2, 0);
            return -2;
        }
        send_alloc_resp(conn_fd, msg, 0, (uint32_t)slot);
        return slot;
    }
    case MUNCH_VP_MSG_QUEUE_FRAME:
        return vp_queue_frame(host->br, msg, dmabuf_fd, fence_fd);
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
        int dmabuf_fd = -1, fence_fd = -1;
        struct msghdr msgh;
        struct iovec iov;
        char cmsg[CMSG_SPACE(2 * sizeof(int))];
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
            if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS) {
                int cnt = (int)((cm->cmsg_len - CMSG_LEN(0)) / sizeof(int));
                int *fds = (int *)CMSG_DATA(cm);
                for (int k = 0; k < cnt; ++k) {
                    if (k == 0) dmabuf_fd = fds[k];
                    else        fence_fd = fds[k];
                }
            }
        }
        if (!(msg.flags & MUNCH_VP_FLAG_HAS_FENCE_FD)) fence_fd = -1;
        handle_frame(host, &msg, dmabuf_fd, fence_fd, c->conn_fd);
        stats_snapshot(host);
    }
    close(c->conn_fd);
    free(c);
    return NULL;
}

/* touch 连接上下文 */
typedef struct {
    vp_host_t *host;
    int conn_fd;
} vp_touch_conn_t;

/* touch reader：收 32B 触摸帧 → 解码 → 经 touch ops 注入；无 ops 则丢弃 */
static void *touch_reader_thread(void *arg)
{
    vp_touch_conn_t *c = arg;
    vp_host_t *host = c->host;
    for (;;) {
        munch_vp_touch_frame_t t;
        struct msghdr msgh;
        struct iovec iov;
        memset(&msgh, 0, sizeof(msgh));
        iov.iov_base = &t;
        iov.iov_len = sizeof(t);
        msgh.msg_iov = &iov;
        msgh.msg_iovlen = 1;
        if (recvmsg(c->conn_fd, &msgh, 0) != (ssize_t)sizeof(t)) break;
        int action;
        uint32_t x, y, pr;
        if (!vp_touch_decode(&t, &action, &x, &y, &pr)) continue;
        if (host->touch && host->touch->inject)
            host->touch->inject(action, x, y, pr);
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
            /* 等待 acquire fence 信号后导入；超时也继续（避免死等堵帧） */
            if (s->fence_fd >= 0) {
                struct pollfd pf = { .fd = s->fence_fd, .events = POLLIN, .revents = 0 };
                (void)poll(&pf, 1, MUNCH_VP_FENCE_MAX_WAIT_MS);
                close(s->fence_fd);
                s->fence_fd = -1;
            }
            void *fb = NULL;
            int prc = -1;
            if (host->drm && host->drm->import_fd) {
                prc = host->drm->import_fd(s->dmabuf_fd, s->width, s->height, s->stride,
                                           s->format, s->modifier, &fb);
                if (prc == 0 && host->drm->pageflip)
                    prc = host->drm->pageflip(fb);
                if (prc == 0 && host->drm->wait_flip)
                    prc = host->drm->wait_flip();
            }
            if (prc == 0) {
                vp_mark_presented(host->br, i);
            } else {
                host->br->stat_dropped++;
                s->state = VP_SLOT_FAILED;  /* 坏帧不再重试，等 RELEASE 清槽 */
                fprintf(stderr, "[bridge] present slot %u FAIL rc=%d step=%s errno=%d dmabuf=%d\n",
                        i, prc, vp_mp_last_step(), vp_mp_last_errno(), s->dmabuf_fd);
            }
            stats_snapshot(host);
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

/* touch 线程：bind/accept MUNCH_TOUCH_SOCK，每连接起一个 touch reader 线程 */
static void *touch_thread(void *arg)
{
    vp_host_t *host = arg;
    int tfd = bind_viewport_socket(MUNCH_TOUCH_SOCK);
    if (tfd < 0) return NULL;
    while (!atomic_load(&host->stop)) {
        int cf = accept(tfd, NULL, NULL);
        if (cf < 0) continue;
        vp_touch_conn_t *c = malloc(sizeof(*c));
        if (!c) { close(cf); continue; }
        c->host = host;
        c->conn_fd = cf;
        pthread_t th;
        pthread_create(&th, NULL, touch_reader_thread, c);
        pthread_detach(th);
    }
    close(tfd);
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

/* 真机通道落点预检：只建目录 + bind 三条 UNIX socket，打印每条结果/errno，
 * 不起 DRM/uinput/present/vsync，不常驻；用于 root 下验证落点权限与 SELinux 拦截。 */
static int probe_listen(void)
{
    static const char *chans[] = {
        MUNCH_VIEWPORT_SOCK, MUNCH_VIEWPORT_CONSUMER_SOCK, MUNCH_TOUCH_SOCK,
    };
    int fds[3] = { -1, -1, -1 };
    int ok = 0;

    if (mkdir(MUNCH_VIRT_BASE_DIR, 0755) < 0 && errno != EEXIST)
        printf("PROBE mkdir %s -> errno %d (%s)\n", MUNCH_VIRT_BASE_DIR, errno, strerror(errno));
    if (mkdir(MUNCH_IPC_RUN_DIR, 0755) < 0 && errno != EEXIST)
        printf("PROBE mkdir %s -> errno %d (%s)\n", MUNCH_IPC_RUN_DIR, errno, strerror(errno));

    for (int i = 0; i < 3; ++i) {
        int fd = bind_viewport_socket(chans[i]);
        fds[i] = fd;
        if (fd < 0)
            printf("PROBE bind %s -> FAIL errno %d (%s)\n", chans[i], errno, strerror(errno));
        else {
            printf("PROBE bind %s -> OK fd=%d\n", chans[i], fd);
            ok++;
        }
    }
    printf("PROBE channels ok=%d/3\n", ok);
    sleep(2);
    for (int i = 0; i < 3; ++i) if (fds[i] >= 0) close(fds[i]);
    return ok == 3 ? 0 : 1;
}

/* 双通道 listener：viewport.sock 走控制/槽位消息，viewport_consumer.sock 走帧广播；
 * 两条通道回环同构 reader 线程（参照 dijun 双通道划分）。 */
static void *accept_thread(void *arg)
{
    vp_host_t *host = arg;
    int vfd = bind_viewport_socket(MUNCH_VIEWPORT_SOCK);
    int cfd = bind_viewport_socket(MUNCH_VIEWPORT_CONSUMER_SOCK);
    if (vfd < 0 && cfd < 0) return NULL;

    struct pollfd pf[2];
    int n = 0;
    if (vfd >= 0) { pf[n].fd = vfd; pf[n].events = POLLIN; pf[n].revents = 0; n++; }
    if (cfd >= 0) { pf[n].fd = cfd; pf[n].events = POLLIN; pf[n].revents = 0; n++; }

    while (!atomic_load(&host->stop)) {
        if (poll(pf, n, 200) <= 0) continue;
        for (int k = 0; k < n; ++k) {
            if (!(pf[k].revents & POLLIN)) continue;
            int cf = accept(pf[k].fd, NULL, NULL);
            if (cf < 0) continue;
            vp_conn_t *c = malloc(sizeof(*c));
            if (!c) { close(cf); continue; }
            c->host = host;
            c->conn_fd = cf;
            pthread_t th;
            pthread_create(&th, NULL, reader_thread, c);
            pthread_detach(th);
        }
    }
    if (vfd >= 0) close(vfd);
    if (cfd >= 0) close(cfd);
    return NULL;
}

/* 离线自测：不建线程、不 bind socket，直接走 handle_frame 协议分派，
 * 校验宿主桥骨架与桥核心的对接（hello/alloc/queue/release 闭环）。 */
static int bridge_selftest(void)
{
    vp_bridge_t br;
    vp_host_t host;
    memset(&br, 0, sizeof(br));
    memset(&host, 0, sizeof(host));
    vp_bridge_init(&br, &host.shm_local);
    host.br = &br;

    int checks = 0, fails = 0;
#define BR_CHECK(cond, label) do { \
    ++checks; \
    if (cond) { printf("  [ok] %s\n", label); } \
    else { ++fails; printf("  [FAIL] %s\n", label); } \
} while (0)

    munch_vp_wire_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.magic      = MUNCH_VP_MAGIC;
    msg.width      = MUNCH_DISP_WIDTH;
    msg.height     = MUNCH_DISP_HEIGHT;
    msg.stride     = MUNCH_DISP_STRIDE_BYTES;
    msg.drm_format = MUNCH_DRM_FORMAT_ABGR8888;
    msg.modifier   = MUNCH_DRM_MOD_LINEAR;

    msg.msg_type = MUNCH_VP_MSG_HELLO;
    BR_CHECK(handle_frame(&host, &msg, -1, -1, -1) == 0, "HELLO 报到分派");

    msg.msg_type = MUNCH_VP_MSG_ALLOC_SLOT;
    BR_CHECK(handle_frame(&host, &msg, -1, -1, -1) >= 0, "ALLOC_SLOT 分派到槽位");

    int null_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    msg.msg_type = MUNCH_VP_MSG_QUEUE_FRAME;
    msg.frame_seq = 1;
    BR_CHECK(handle_frame(&host, &msg, null_fd, -1, -1) == 0, "QUEUE_FRAME 入队桥核心");
    BR_CHECK(br.stat_queued == 1, "入队计数 = 1");

    msg.msg_type = MUNCH_VP_MSG_RELEASE_SLOT;
    msg.slot_id = br.slots[0].state == VP_SLOT_QUEUED ? 0 : 1;
    BR_CHECK(handle_frame(&host, &msg, -1, -1, -1) == 0, "RELEASE_SLOT 释放槽位");
    BR_CHECK(br.stat_released == 1, "释放计数 = 1");

    close(null_fd);
    printf("selftest: %d checks, %d fails\n", checks, fails);
    if (fails == 0) { printf("\"selftest\":\"PASS\"\n"); return 0; }
    printf("\"selftest\":\"FAIL\"\n");
    return 1;
#undef BR_CHECK
}

/* 经 socketpair 把一条真实连接喂给 reader_thread：走 recvmsg + SCM_RIGHTS 提取 +
 * handle_frame 分派，验证 accept/reader 通路离线闭环（不 bind 监听口、不碰 DRM）。 */
static int loopback_selftest(void)
{
    vp_bridge_t br;
    vp_host_t host;
    memset(&br, 0, sizeof(br));
    memset(&host, 0, sizeof(host));
    vp_bridge_init(&br, &host.shm_local);
    host.br = &br;

    int checks = 0, fails = 0;
#define LB_CHECK(cond, label) do { \
    ++checks; \
    if (cond) { printf("  [ok] %s\n", label); } \
    else { ++fails; printf("  [FAIL] %s\n", label); } \
} while (0)

    int sp[2];
    LB_CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sp) == 0,
             "socketpair 建立回环连接");
    if (sp[0] < 0) { printf("selftest: %d checks, %d fails\n", checks, fails); return 1; }

    vp_conn_t *c = malloc(sizeof(*c));
    c->host = &host;
    c->conn_fd = sp[0];
    pthread_t th;
    LB_CHECK(pthread_create(&th, NULL, reader_thread, c) == 0, "reader 线程启动");

    int cl = sp[1];
    int null_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);

    munch_vp_wire_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.magic      = MUNCH_VP_MAGIC;
    msg.width      = MUNCH_DISP_WIDTH;
    msg.height     = MUNCH_DISP_HEIGHT;
    msg.stride     = MUNCH_DISP_STRIDE_BYTES;
    msg.drm_format = MUNCH_DRM_FORMAT_ABGR8888;
    msg.modifier   = MUNCH_DRM_MOD_LINEAR;

    struct msghdr msgh;
    struct iovec iov;
    char cmsg[CMSG_SPACE(sizeof(int))];

    /* 发送一帧（可选携带 SCM_RIGHTS fd） */
    #define LB_SEND(m, send_fd) do { \
        memset(&msgh, 0, sizeof(msgh)); \
        memset(cmsg, 0, sizeof(cmsg)); \
        iov.iov_base = &(m); iov.iov_len = sizeof(m); \
        msgh.msg_iov = &iov; msgh.msg_iovlen = 1; \
        if ((send_fd) >= 0) { \
            int f = (send_fd); \
            msgh.msg_control = cmsg; msgh.msg_controllen = sizeof(cmsg); \
            struct cmsghdr *cm = CMSG_FIRSTHDR(&msgh); \
            cm->cmsg_level = SOL_SOCKET; cm->cmsg_type = SCM_RIGHTS; \
            cm->cmsg_len = CMSG_LEN(sizeof(int)); \
            memcpy(CMSG_DATA(cm), &f, sizeof(int)); \
        } \
        LB_CHECK(sendmsg(cl, &msgh, 0) == (ssize_t)sizeof(m), "发送 " #m " 帧"); \
    } while (0)

    msg.msg_type = MUNCH_VP_MSG_HELLO;
    LB_SEND(msg, -1);

    msg.msg_type = MUNCH_VP_MSG_ALLOC_SLOT;
    LB_SEND(msg, -1);

    /* 回读 ALLOC_SLOT RESP：槽号 0、status 0 */
    {
        munch_vp_wire_msg_t rx;
        ssize_t rr = recv(cl, &rx, sizeof(rx), 0);
        LB_CHECK(rr == (ssize_t)sizeof(rx), "回环收到 ALLOC_SLOT_RESP");
        LB_CHECK(rx.msg_type == MUNCH_VP_MSG_ALLOC_SLOT_RESP && rx.slot_id == 0 &&
                 (rx.flags & MUNCH_VP_RESP_STATUS_MASK) == 0,
                 "RESP 槽号/状态回读一致");
    }

    msg.msg_type = MUNCH_VP_MSG_QUEUE_FRAME;
    msg.frame_seq = 1;
    LB_SEND(msg, null_fd);

    /* 等入队计数落地 */
    uint64_t deadline = mono_ns() + 2000000000ull;
    while (br.stat_queued < 1 && mono_ns() < deadline) usleep(2000);
    LB_CHECK(br.stat_queued == 1, "回环入队计数 = 1");

    msg.msg_type = MUNCH_VP_MSG_RELEASE_SLOT;
    msg.slot_id = br.slots[0].state == VP_SLOT_QUEUED ? 0 : 1;
    LB_SEND(msg, -1);

    deadline = mono_ns() + 2000000000ull;
    while (br.stat_released < 1 && mono_ns() < deadline) usleep(2000);
    LB_CHECK(br.stat_released == 1, "回环释放计数 = 1");

    close(null_fd);
    close(cl);  /* 触发 reader EOF 退出 */
    pthread_join(th, NULL);

    printf("selftest: %d checks, %d fails\n", checks, fails);
    if (fails == 0) { printf("\"selftest\":\"PASS\"\n"); return 0; }
    printf("\"selftest\":\"FAIL\"\n");
    return 1;
#undef LB_CHECK
#undef LB_SEND
}

/* 触摸回环：socketpair 喂给 touch_reader_thread，验解码 + 注入分派（fake ops 记录调用） */
static int g_fake_action = -1;
static uint32_t g_fake_x = 0, g_fake_y = 0;
static int fake_inject(int action, uint32_t x, uint32_t y, uint32_t pressure_q16)
{
    (void)pressure_q16;
    g_fake_action = action; g_fake_x = x; g_fake_y = y;
    return 0;
}
static const struct vp_touch_ops fake_touch_ops = { .inject = fake_inject };

static int touch_loopback_selftest(void)
{
    vp_bridge_t br;
    vp_host_t host;
    memset(&br, 0, sizeof(br));
    memset(&host, 0, sizeof(host));
    vp_bridge_init(&br, &host.shm_local);
    host.br = &br;
    host.touch = &fake_touch_ops;

    int checks = 0, fails = 0;
#define TT_CHECK(cond, label) do { \
    ++checks; \
    if (cond) { printf("  [ok] %s\n", label); } \
    else { ++fails; printf("  [FAIL] %s\n", label); } \
} while (0)

    int sp[2];
    TT_CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sp) == 0,
             "触摸 socketpair 建立");
    if (sp[0] < 0) { printf("selftest: %d checks, %d fails\n", checks, fails); return 1; }

    vp_touch_conn_t *c = malloc(sizeof(*c));
    c->host = &host;
    c->conn_fd = sp[0];
    pthread_t th;
    TT_CHECK(pthread_create(&th, NULL, touch_reader_thread, c) == 0, "touch reader 线程启动");

    munch_vp_touch_frame_t t;
    memset(&t, 0, sizeof(t));
    t.magic = MUNCH_VP_TOUCH_MAGIC;
    t.action = MUNCH_TOUCH_DOWN;
    t.pointer_id = 0;
    t.x_q16 = 540u << 16;
    t.y_q16 = 1200u << 16;
    t.pressure_q16 = 512u << 16;

    struct msghdr msgh;
    struct iovec iov;
    memset(&msgh, 0, sizeof(msgh));
    iov.iov_base = &t; iov.iov_len = sizeof(t);
    msgh.msg_iov = &iov; msgh.msg_iovlen = 1;
    TT_CHECK(sendmsg(sp[1], &msgh, 0) == (ssize_t)sizeof(t), "发送 DOWN 触摸帧");

    uint64_t deadline = mono_ns() + 2000000000ull;
    while (g_fake_action < 0 && mono_ns() < deadline) usleep(2000);
    TT_CHECK(g_fake_action == MUNCH_TOUCH_DOWN, "注入分派到 DOWN");
    TT_CHECK(g_fake_x == 540u << 16 && g_fake_y == 1200u << 16, "坐标 Q16 透传");

    close(sp[1]);
    pthread_join(th, NULL);

    printf("selftest: %d checks, %d fails\n", checks, fails);
    if (fails == 0) { printf("\"selftest\":\"PASS\"\n"); return 0; }
    printf("\"selftest\":\"FAIL\"\n");
    return 1;
#undef TT_CHECK
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--selftest") == 0) {
        int r1 = bridge_selftest();
        int r2 = loopback_selftest();
        int r3 = touch_loopback_selftest();
        return (r1 == 0 && r2 == 0 && r3 == 0) ? 0 : 1;
    }
    if (argc > 1 && strcmp(argv[1], "--probe-listen") == 0) return probe_listen();

    vp_host_t host;
    vp_bridge_t br;
    memset(&host, 0, sizeof(host));
    memset(&br, 0, sizeof(br));
    pthread_mutex_init(&host.stats_lock, NULL);
    host_shm_init(&host);
    vp_bridge_init(&br, host.shm);
    host.br = &br;

    /* 对接已验证的 mp_* KMS 层；打开失败则保留 NULL（桩阶段，present 线程跳过 DRM 操作） */
    if (vp_mp_drm_open() == 0) {
        host.drm = vp_mp_drm_ops();
        fprintf(stderr, "[bridge] drm mp_open OK, host.drm attached\n");
    } else {
        fprintf(stderr, "[bridge] drm mp_open FAIL, present thread skips DRM\n");
    }
    /* 对接 uinput 触摸回灌；打开失败则保留 NULL（触摸事件丢弃） */
    if (vp_uinput_touch_open() == 0) {
        host.touch = vp_uinput_touch_ops();
        fprintf(stderr, "[bridge] uinput touch_open OK\n");
    } else {
        fprintf(stderr, "[bridge] uinput touch_open FAIL, touch dropped\n");
    }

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

    if (host.shm_mapped) {
        munmap(host.shm, sizeof(munch_vsync_shm_t));
        close(host.shm_fd);
    }
    if (host.stats_fd >= 0) close(host.stats_fd);
    pthread_mutex_destroy(&host.stats_lock);
    return 0;
}
