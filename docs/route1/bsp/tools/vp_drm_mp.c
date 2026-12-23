/* SPDX-License-Identifier: Apache-2.0
 * vp_drm_mp.c — 宿主桥 DRM ops 挂钩表 ↔ 已验证 mp_* KMS scan-out 层适配
 *
 * 复用 hybris 阶段真机 PASS 的 munch_drm_present.c（ION dma-buf → PRIME → ADDFB2 →
 * SETCRTC → PAGE_FLIP → WAIT_VBLANK，4.19 老/5.7+ 新 SETCRTC 布局双试）。
 * 本适配器只做签名/语义对接，不新增 DRM 逻辑；未接真机前 ops 可整体置 NULL。
 *
 * 语义对齐：
 *   - stride 传**字节**（proto 契约 MUNCH_DISP_STRIDE_BYTES=4352），mp_import 直接用；
 *   - fb 句柄以 (void *)(uintptr_t)fb_id 传递；
 *   - 首次 pageflip 前先 mp_set_mode 绑 fb（否则 crtc 关闭，flip 必 EINVAL）。
 */
#include <stdint.h>
#include <stddef.h>

#include "munch_vp_bridge.h"
#include "munch_drm_present.h"

static mp_dev  g_mp;
static int     g_mp_open  = 0;
static int     g_mode_set = 0;
static uint32_t g_first_fb = 0;

/* 打开 card0 + 选 target/模式；幂等。0 成功，负 errno 失败。 */
int vp_mp_drm_open(void)
{
    if (g_mp_open) return 0;
    if (mp_open(&g_mp, "/dev/dri/card0") != 0) return -1;
    mp_pick_target(&g_mp, NULL);
    g_mp_open = 1;
    return 0;
}

static int mp_ad_import_fd(int dmabuf_fd, uint32_t w, uint32_t h, uint32_t stride,
                           uint32_t fmt, uint64_t mod, void **fb)
{
    uint32_t fb_id = 0;
    int rc;
    (void)mod;
    if (!fb) return -1;
    rc = mp_import(&g_mp, dmabuf_fd, w, h, stride, fmt, &fb_id);
    if (rc != 0) return rc;
    *fb = (void *)(uintptr_t)fb_id;
    if (!g_mode_set) g_first_fb = fb_id;
    return 0;
}

static int mp_ad_pageflip(void *fb)
{
    uint32_t fb_id = (uint32_t)(uintptr_t)fb;
    if (!g_mode_set) {
        int rc = mp_set_mode(&g_mp, g_first_fb, NULL, NULL);
        if (rc != 0) return rc;
        g_mode_set = 1;
    }
    return mp_pageflip(&g_mp, fb_id);
}

static int mp_ad_wait_flip(void)
{
    return mp_wait_flip(&g_mp, MUNCH_VP_FENCE_MAX_WAIT_MS);
}

static const struct vp_drm_ops mp_drm_ops = {
    .import_fd = mp_ad_import_fd,
    .pageflip  = mp_ad_pageflip,
    .wait_flip = mp_ad_wait_flip,
};

const struct vp_drm_ops *vp_mp_drm_ops(void)
{
    return &mp_drm_ops;
}

int vp_mp_last_errno(void) { return g_mp.last_errno; }
const char *vp_mp_last_step(void) { return g_mp.last_step; }
