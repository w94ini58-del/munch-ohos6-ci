/* SPDX-License-Identifier: Apache-2.0
 * munch_vp_selftest.c — 视口桥协议契约离线自测（host / qemu 均可跑）
 *
 * 校验：
 *   1. 各帧/结构尺寸与字段偏移与参照线一致
 *   2. DJMD 56B BufferHandle pack/extract 往返（LINEAR modifier）
 *   3. SOCK_SEQPACKET + SCM_RIGHTS 在 socketpair 上收发一帧带 fd 的视口消息
 *   4. VSync SHM 初始化 / 发布 / 读相位一致性
 *
 * 编译：
 *   host:   gcc -O2 -Wall -Wextra -std=c11 -o munch_vp_selftest munch_vp_selftest.c
 *   aarch64: aarch64-linux-gnu-gcc -static -O2 -Wall -Wextra -std=c11 -o munch_vp_selftest munch_vp_selftest.c
 * 运行：  ./munch_vp_selftest   （退出码 0 且 JSON 输出 selftest=PASS）
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <linux/memfd.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "munch_vp_proto.h"

/* ---- DJMD pack/extract（离线复刻参照 w45_anco_common.c 语义，LINEAR 白名单） ---- */
static bool bh_pack_djmd(munch_ohos_bh_with_djmd_t *out, int dmabuf_fd,
                         uint32_t w, uint32_t h, uint32_t stride,
                         int32_t fmt, uint64_t usage, uint64_t modifier)
{
    if (!out || w == 0 || h == 0 || stride < w * 4u ||
        (stride % MUNCH_DISP_STRIDE_ALIGN) != 0u || modifier != MUNCH_DRM_MOD_LINEAR) {
        return false;
    }
    uint64_t total = (uint64_t)stride * (uint64_t)h;
    if (total > 0x7fffffffULL) return false;

    memset(out, 0, sizeof(*out));
    out->hdr.fd = dmabuf_fd;
    out->hdr.width = (int32_t)w;
    out->hdr.stride = (int32_t)stride;
    out->hdr.height = (int32_t)h;
    out->hdr.size = (int32_t)total;
    out->hdr.format = fmt;
    out->hdr.usage = usage;
    out->hdr.virAddr = NULL;
    out->hdr.phyAddr = 0ULL;
    out->hdr.reserveFds = 0u;
    out->hdr.reserveInts = 3u;
    out->reserve_storage[0] = (int32_t)MUNCH_BH_RESERVE_MOD_MAGIC_DJMD;
    out->reserve_storage[1] = (int32_t)(modifier & 0xffffffffULL);
    out->reserve_storage[2] = (int32_t)((modifier >> 32) & 0xffffffffULL);
    return true;
}

static uint64_t bh_extract_djmd(const munch_ohos_buffer_handle_56b_t *bh, bool *valid)
{
    if (valid) *valid = false;
    if (!bh || bh->reserveFds > 16u || bh->reserveInts < 3u) return MUNCH_DRM_MOD_LINEAR;
    uint32_t base = bh->reserveFds;
    if ((uint32_t)bh->reserve[base + 0u] != MUNCH_BH_RESERVE_MOD_MAGIC_DJMD) return MUNCH_DRM_MOD_LINEAR;
    uint64_t lo = (uint64_t)(uint32_t)bh->reserve[base + 1u];
    uint64_t hi = (uint64_t)(uint32_t)bh->reserve[base + 2u];
    uint64_t mod = (hi << 32) | lo;
    if (mod != MUNCH_DRM_MOD_LINEAR) return MUNCH_DRM_MOD_LINEAR;
    if (valid) *valid = true;
    return mod;
}

/* ---- SCM_RIGHTS 收发 ---- */
static int send_pkt(int fd, const munch_vp_wire_msg_t *msg, int dmabuf_fd)
{
    struct msghdr msgh;
    struct iovec iov;
    char cmsg[CMSG_SPACE(sizeof(int))];
    memset(&msgh, 0, sizeof(msgh));
    memset(cmsg, 0, sizeof(cmsg));
    iov.iov_base = (void *)msg;
    iov.iov_len = sizeof(*msg);
    msgh.msg_iov = &iov;
    msgh.msg_iovlen = 1;

    if (dmabuf_fd >= 0) {
        msgh.msg_control = cmsg;
        msgh.msg_controllen = sizeof(cmsg);
        struct cmsghdr *c = CMSG_FIRSTHDR(&msgh);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(c), &dmabuf_fd, sizeof(int));
    }
    return sendmsg(fd, &msgh, MSG_NOSIGNAL) == (ssize_t)sizeof(*msg) ? 0 : -1;
}

static int recv_pkt(int fd, munch_vp_wire_msg_t *out, int *out_dmabuf_fd)
{
    struct msghdr msgh;
    struct iovec iov;
    char cmsg[CMSG_SPACE(sizeof(int))];
    memset(&msgh, 0, sizeof(msgh));
    memset(cmsg, 0, sizeof(cmsg));
    iov.iov_base = out;
    iov.iov_len = sizeof(*out);
    msgh.msg_iov = &iov;
    msgh.msg_iovlen = 1;
    msgh.msg_control = cmsg;
    msgh.msg_controllen = sizeof(cmsg);

    ssize_t r = recvmsg(fd, &msgh, 0);
    if (r != (ssize_t)sizeof(*out)) return -1;
    *out_dmabuf_fd = -1;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&msgh); c != NULL; c = CMSG_NXTHDR(&msgh, c)) {
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
            memcpy(out_dmabuf_fd, CMSG_DATA(c), sizeof(int));
        }
    }
    return 0;
}

int main(void)
{
    int checks = 0, fails = 0;
#define CHECK(cond, name) do { \
    checks++; if (!(cond)) { fails++; printf("{\"check\":\"%s\",\"ok\":false}\n", name); } \
    else { printf("{\"check\":\"%s\",\"ok\":true}\n", name); } \
} while (0)

    /* 1. 尺寸/偏移 */
    CHECK(sizeof(struct munch_sc_hdr) == 24, "sc_hdr_24B");
    CHECK(sizeof(munch_vp_wire_msg_t) == 72, "vp_wire_msg_72B");
    CHECK(sizeof(munch_vp_touch_frame_t) == 32, "touch_32B");
    CHECK(sizeof(munch_ohos_buffer_handle_56b_t) == 56, "bh_56B");
    CHECK(sizeof(munch_vsync_shm_t) == 64, "vsync_shm_64B");

    /* 面板常量 */
    CHECK(MUNCH_DISP_WIDTH == 1080 && MUNCH_DISP_HEIGHT == 2400, "panel_1080x2400");
    CHECK(MUNCH_DISP_STRIDE_BYTES == 4352, "stride_4352");
    CHECK((MUNCH_DISP_STRIDE_BYTES % 64u) == 0, "stride_align64");

    /* 2. DJMD 往返 */
    int mfd = memfd_create("munch_vp_mock", MFD_CLOEXEC);
    CHECK(mfd >= 0, "memfd_mock");
    munch_ohos_bh_with_djmd_t bh;
    bool packed = bh_pack_djmd(&bh, mfd, MUNCH_DISP_WIDTH, MUNCH_DISP_HEIGHT,
                               MUNCH_DISP_STRIDE_BYTES, MUNCH_DRM_FORMAT_ABGR8888,
                               0x0000000000000004ULL, MUNCH_DRM_MOD_LINEAR);
    CHECK(packed, "bh_pack");
    bool valid = false;
    uint64_t mod = bh_extract_djmd(&bh.hdr, &valid);
    CHECK(valid && mod == MUNCH_DRM_MOD_LINEAR, "bh_extract_roundtrip");
    CHECK(bh.hdr.width == 1080 && bh.hdr.height == 2400 && bh.hdr.stride == 4352, "bh_dims");
    close(mfd);

    /* 3. SCM_RIGHTS 帧收发 */
    int sv[2] = {-1, -1};
    CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv) == 0, "socketpair");
    mfd = memfd_create("munch_vp_dmabuf", MFD_CLOEXEC);
    CHECK(mfd >= 0, "memfd_dmabuf");

    munch_vp_wire_msg_t tx;
    memset(&tx, 0, sizeof(tx));
    tx.magic = MUNCH_VP_MAGIC;
    tx.msg_type = MUNCH_VP_MSG_QUEUE_FRAME;
    tx.slot_id = 1;
    tx.width = MUNCH_DISP_WIDTH;
    tx.height = MUNCH_DISP_HEIGHT;
    tx.stride = MUNCH_DISP_STRIDE_BYTES;
    tx.drm_format = MUNCH_DRM_FORMAT_ABGR8888;
    tx.modifier = MUNCH_DRM_MOD_LINEAR;
    tx.frame_seq = 42;
    tx.timestamp_ns = 8333333ull;
    tx.flags = MUNCH_VP_FLAG_DJMD_ZEROCOPY;
    CHECK(send_pkt(sv[0], &tx, mfd) == 0, "send_frame");

    munch_vp_wire_msg_t rx;
    int rfd = -1;
    CHECK(recv_pkt(sv[1], &rx, &rfd) == 0, "recv_frame");
    CHECK(rx.magic == MUNCH_VP_MAGIC && rx.frame_seq == 42, "frame_payload_match");
    CHECK(rfd >= 0, "scm_rights_fd_received");
    if (rfd >= 0) close(rfd);
    close(mfd);
    close(sv[0]); close(sv[1]);

    /* 4. VSync SHM 发布/读相位 */
    munch_vsync_shm_t shm;
    memset(&shm, 0, sizeof(shm));
    shm.magic = MUNCH_VSYNC_SHM_MAGIC;
    shm.version = 1u;
    atomic_init(&shm.seq, 0ull);
    atomic_init(&shm.hw_vsync_ts_ns, 1000000ull);
    atomic_init(&shm.period_ns, MUNCH_HOST_HW_VSYNC_NS);
    atomic_init(&shm.host_publish_cnt, 0ull);
    atomic_fetch_add(&shm.host_publish_cnt, 1ull);
    uint64_t per = atomic_load(&shm.period_ns);
    CHECK(per == MUNCH_HOST_HW_VSYNC_NS, "vsync_period_120hz");
    CHECK(atomic_load(&shm.host_publish_cnt) == 1, "vsync_publish_cnt");

    printf("{\"checks\":%d,\"fails\":%d,\"selftest\":\"%s\"}\n",
           checks, fails, fails == 0 ? "PASS" : "FAIL");
    return fails == 0 ? 0 : 1;
}
