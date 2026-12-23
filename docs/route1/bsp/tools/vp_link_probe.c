/* SPDX-License-Identifier: Apache-2.0
 * vp_link_probe.c — munch 路线1 视口桥真机链路探针（客户端身份）。
 *
 * 用途：bridge daemon 在真机起监听后，本探针作为消费侧替身连入真实 UNIX socket，
 * 走完 HELLO → ALLOC_SLOT → QUEUE_FRAME(mock dmabuf) → RELEASE_SLOT 一轮，验证
 * 真机真实 accept → recvmsg → 槽位登记链路（区别于离线 socketpair 回环）。
 * 纯 POSIX / 静态 aarch64，不引用 OH NDK；不碰 DRM/uinput。
 *
 * 用法：
 *   vp_link_probe --selftest                 离线 socketpair 回环自验帧构造/收发
 *   vp_link_probe --connect <viewport.sock>  真机连入 bridge daemon 发一轮帧
 *
 * 退出码：0 全步成功；非 0 首步失败的负 errno 取反。
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "munch_vp_proto.h"
#include "munch_ion_alloc.h"

static int g_checks = 0, g_fails = 0;
#define LP_CHECK(cond, label) do { \
    ++g_checks; \
    if (cond) { printf("  [ok] %s\n", label); } \
    else { ++g_fails; printf("  [FAIL] %s\n", label); } \
} while (0)

static void fill_default(munch_vp_wire_msg_t *m)
{
    memset(m, 0, sizeof(*m));
    m->magic      = MUNCH_VP_MAGIC;
    m->width      = MUNCH_DISP_WIDTH;
    m->height     = MUNCH_DISP_HEIGHT;
    m->stride     = MUNCH_DISP_STRIDE_BYTES;
    m->drm_format = MUNCH_DRM_FORMAT_ABGR8888;
    m->modifier   = MUNCH_DRM_MOD_LINEAR;
    m->flags      = 0;
}

/* 发一帧；dmabuf_fd >= 0 时经 SCM_RIGHTS 附带（置 HAS_DMABUF_FD）。返回 send/recv 结果。 */
static int send_frame(int fd, const munch_vp_wire_msg_t *m, int dmabuf_fd)
{
    struct iovec iov = { .iov_base = (void *)m, .iov_len = sizeof(*m) };
    union {
        char buf[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } u;
    memset(&u, 0, sizeof(u));

    struct msghdr mh;
    memset(&mh, 0, sizeof(mh));
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;

    if (dmabuf_fd >= 0) {
        mh.msg_control = u.buf;
        mh.msg_controllen = sizeof(u.buf);
        struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
        cm->cmsg_level = SOL_SOCKET;
        cm->cmsg_type = SCM_RIGHTS;
        cm->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(cm), &dmabuf_fd, sizeof(dmabuf_fd));
    }

    ssize_t s = sendmsg(fd, &mh, 0);
    return s == (ssize_t)sizeof(*m) ? 0 : -errno;
}

/* 收一帧（自测服务端侧）；out_dmabuf_fd 回传收到的 fd，无则 -1。 */
static int recv_frame(int fd, munch_vp_wire_msg_t *m, int *out_dmabuf_fd)
{
    if (out_dmabuf_fd) *out_dmabuf_fd = -1;
    struct iovec iov = { .iov_base = m, .iov_len = sizeof(*m) };
    union {
        char buf[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } u;
    memset(&u, 0, sizeof(u));

    struct msghdr mh;
    memset(&mh, 0, sizeof(mh));
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = u.buf;
    mh.msg_controllen = sizeof(u.buf);

    ssize_t r = recvmsg(fd, &mh, MSG_CMSG_CLOEXEC);
    if (r != (ssize_t)sizeof(*m)) return (r <= 0) ? -EIO : -EPROTO;
    for (struct cmsghdr *cm = CMSG_FIRSTHDR(&mh); cm; cm = CMSG_NXTHDR(&mh, cm)) {
        if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS) {
            int *fds = (int *)CMSG_DATA(cm);
            if (out_dmabuf_fd) *out_dmabuf_fd = fds[0];
        }
    }
    return 0;
}

static int connect_unix(const char *path)
{
    if (!path || path[0] == '\0' || strlen(path) >= sizeof(((struct sockaddr_un *)0)->sun_path))
        return -EINVAL;
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) return -errno;
    struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
    if (connect(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0) {
        int e = -errno;
        close(fd);
        return e;
    }
    return fd;
}

/* 分配真 ION dma-buf 帧缓冲并填纯色；成功返回 dma-buf fd（调用方 close），*len 回传字节数。
 * 映射保持到帧发出后由探针 munmap；bridge 侧经 PRIME import 独立引用该 dma-buf。 */
static int ion_alloc_frame(uint32_t abgr, int *out_fd, size_t *out_len)
{
    size_t len = (size_t)MUNCH_DISP_STRIDE_BYTES * MUNCH_DISP_HEIGHT;
    int fd = -1;
    int rc = munch_ion_alloc(len, &fd);
    if (rc < 0) return rc;

    uint32_t *p = (uint32_t *)mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) { close(fd); return -errno; }
    for (size_t i = 0; i < len / 4; ++i) p[i] = abgr;
    msync(p, len, MS_SYNC);
    __sync_synchronize();
    munmap(p, len);

    *out_fd = fd;
    *out_len = len;
    return 0;
}

/* 真机链路：连入 bridge，发一轮 HELLO/ALLOC/QUEUE/RELEASE。
 * use_ion=1 时 QUEUE 带真 ION dma-buf；否则带 /dev/null mock fd。 */
static int run_connect(const char *vp_sock, int use_ion, uint32_t color, int keep_sec)
{
    int fd = connect_unix(vp_sock);
    if (fd < 0) { printf("{\"op\":\"connect\",\"rc\":%d}\n", fd); return 1; }
    printf("{\"op\":\"connect\",\"rc\":0,\"path\":\"%s\"}\n", vp_sock);

    munch_vp_wire_msg_t m;
    int rc;
    int frame_fd = -1;
    size_t frame_len = 0;

    if (use_ion) {
        rc = ion_alloc_frame(color, &frame_fd, &frame_len);
        if (rc < 0) { printf("{\"op\":\"ion_alloc\",\"rc\":%d}\n", rc); close(fd); return 1; }
        printf("{\"op\":\"ion_alloc\",\"rc\":0,\"fd\":%d,\"bytes\":%zu}\n", frame_fd, frame_len);
    }

    fill_default(&m);
    m.msg_type = MUNCH_VP_MSG_HELLO;
    rc = send_frame(fd, &m, -1);
    printf("{\"op\":\"hello\",\"rc\":%d}\n", rc);
    if (rc) goto out;

    m.msg_type = MUNCH_VP_MSG_ALLOC_SLOT;
    rc = send_frame(fd, &m, -1);
    printf("{\"op\":\"alloc_slot\",\"rc\":%d}\n", rc);
    if (rc) goto out;

    /* mock：/dev/null fd；ion：真 ION dma-buf fd，均经 SCM_RIGHTS 附带。 */
    if (frame_fd < 0) frame_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    m.msg_type = MUNCH_VP_MSG_QUEUE_FRAME;
    m.frame_seq = 1;
    m.slot_id = 0;
    m.flags = MUNCH_VP_FLAG_HAS_DMABUF_FD;
    rc = send_frame(fd, &m, frame_fd);
    if (frame_fd >= 0) close(frame_fd);
    frame_fd = -1;
    printf("{\"op\":\"queue_frame\",\"rc\":%d}\n", rc);
    if (rc) goto out;

    if (use_ion && keep_sec > 0) {
        printf("{\"op\":\"hold\",\"seconds\":%d}\n", keep_sec);
        sleep((unsigned)keep_sec);
    }

    m.msg_type = MUNCH_VP_MSG_RELEASE_SLOT;
    m.slot_id = 0;
    m.flags = 0;
    rc = send_frame(fd, &m, -1);
    printf("{\"op\":\"release_slot\",\"rc\":%d}\n", rc);

out:
    if (frame_fd >= 0) close(frame_fd);
    close(fd);
    return rc == 0 ? 0 : 1;
}

/* 离线回环：socketpair 两端，客户端发四帧，服务端校验类型序列与 fd 传递。 */
static int run_selftest(void)
{
    int sp[2];
    LP_CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sp) == 0, "socketpair 建立");
    if (sp[0] < 0) return 1;

    int cli = sp[1], srv = sp[0];
    munch_vp_wire_msg_t m;
    int rc;

    fill_default(&m);
    m.msg_type = MUNCH_VP_MSG_HELLO;
    rc = send_frame(cli, &m, -1);
    LP_CHECK(rc == 0, "发 HELLO");

    m.msg_type = MUNCH_VP_MSG_ALLOC_SLOT;
    rc = send_frame(cli, &m, -1);
    LP_CHECK(rc == 0, "发 ALLOC_SLOT");

    int mock = open("/dev/null", O_RDONLY | O_CLOEXEC);
    m.msg_type = MUNCH_VP_MSG_QUEUE_FRAME;
    m.frame_seq = 1;
    m.flags = MUNCH_VP_FLAG_HAS_DMABUF_FD;
    rc = send_frame(cli, &m, mock);
    LP_CHECK(rc == 0, "发 QUEUE_FRAME（带 mock fd）");
    if (mock >= 0) close(mock);

    m.msg_type = MUNCH_VP_MSG_RELEASE_SLOT;
    m.slot_id = 0;
    m.flags = 0;
    rc = send_frame(cli, &m, -1);
    LP_CHECK(rc == 0, "发 RELEASE_SLOT");

    uint32_t expect[4] = {
        MUNCH_VP_MSG_HELLO, MUNCH_VP_MSG_ALLOC_SLOT,
        MUNCH_VP_MSG_QUEUE_FRAME, MUNCH_VP_MSG_RELEASE_SLOT
    };
    for (int i = 0; i < 4; ++i) {
        munch_vp_wire_msg_t r;
        int fd_recv = -1;
        rc = recv_frame(srv, &r, &fd_recv);
        LP_CHECK(rc == 0, "服务端收一帧");
        if (rc == 0) {
            LP_CHECK(r.msg_type == expect[i], "帧类型匹配");
            LP_CHECK(r.magic == MUNCH_VP_MAGIC, "帧 magic 匹配");
            if (i == 2) {
                LP_CHECK(fd_recv >= 0, "QUEUE 帧 SCM_RIGHTS fd 收到");
                if (fd_recv >= 0) close(fd_recv);
            }
        }
    }

    close(cli);
    close(srv);
    printf("selftest: %d checks, %d fails\n", g_checks, g_fails);
    if (g_fails == 0) { printf("\"selftest\":\"PASS\"\n"); return 0; }
    printf("\"selftest\":\"FAIL\"\n");
    return 1;
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--selftest") == 0) return run_selftest();
    if (argc > 2 && strcmp(argv[1], "--connect") == 0) return run_connect(argv[2], 0, 0, 0);
    if (argc > 2 && strcmp(argv[1], "--ion") == 0) {
        /* 可选第三参：ABGR8888 颜色（十六进制）；默认红 0x00FF0000。
         * 可选第四参：驻留秒数（默认 6），帧留在槽位上屏供屏摄。 */
        uint32_t color = 0x00FF0000u;
        int keep = 6;
        if (argc > 3) color = (uint32_t)strtoul(argv[3], NULL, 16);
        if (argc > 4) keep = (int)strtol(argv[4], NULL, 10);
        return run_connect(argv[2], 1, color, keep);
    }
    fprintf(stderr, "vp_link_probe: --selftest | --connect <sock> | --ion <sock> [abgr-color] [keep-sec]\n");
    return 2;
}
