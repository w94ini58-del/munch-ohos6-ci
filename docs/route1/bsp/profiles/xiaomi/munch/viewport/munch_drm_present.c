#include "munch_drm_present.h"

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <drm/drm_fourcc.h>

#ifndef DRM_MODE_CONNECTOR_DSI
#define DRM_MODE_CONNECTOR_DSI 16
#endif

/* 结构体宽度错一次就要烧一轮真机（ION 那个 28 字节的坑就是这么来的）。
 * 这里用内核 uapi 头 + 编译期断言把 ABI 钉死：
 *   prime_handle=12  fb_cmd2=104  page_flip=24  card_res=64
 *   get_connector=80 get_encoder=20 wait_vblank=24 */
_Static_assert(sizeof(struct drm_prime_handle) == 12, "drm_prime_handle 必须是 12 字节");
_Static_assert(sizeof(struct drm_mode_fb_cmd2) == 104, "drm_mode_fb_cmd2 必须是 104 字节");
_Static_assert(sizeof(struct drm_mode_crtc_page_flip) == 24, "page_flip 必须是 24 字节");
_Static_assert(sizeof(struct drm_mode_card_res) == 64, "card_res 必须是 64 字节");
_Static_assert(sizeof(struct drm_mode_get_connector) == 80, "get_connector 必须是 80 字节");
_Static_assert(sizeof(struct drm_mode_get_encoder) == 20, "get_encoder 必须是 20 字节");
_Static_assert(sizeof(drm_wait_vblank_t) == 24, "wait_vblank 必须是 24 字节");

static int mi(int fd, unsigned long req, void *arg, int *errs)
{
    int r = ioctl(fd, req, arg);
    if (r < 0 && errs) *errs = errno;
    return r;
}

void mp_close(mp_dev *d)
{
    if (!d || d->fd < 0) return;
    if (d->master) { drm_magic_t m; (void)ioctl(d->fd, DRM_IOCTL_DROP_MASTER, NULL); (void)m; d->master = 0; }
    close(d->fd);
    d->fd = -1;
}

int mp_open(mp_dev *d, const char *path)
{
    struct drm_mode_card_res res;
    uint32_t crtcs[16], conns[32], encs[32], fbs[4];
    int e = 0;

    memset(d, 0, sizeof *d);
    d->fd = open(path, O_RDWR | O_CLOEXEC);
    if (d->fd < 0) { d->last_errno = errno; return -errno; }

    memset(&res, 0, sizeof res);
    res.crtc_id_ptr = (uint64_t)(uintptr_t)crtcs;
    res.connector_id_ptr = (uint64_t)(uintptr_t)conns;
    res.encoder_id_ptr = (uint64_t)(uintptr_t)encs;
    res.fb_id_ptr = (uint64_t)(uintptr_t)fbs;
    res.count_crtcs = 16; res.count_connectors = 32; res.count_encoders = 32; res.count_fbs = 4;
    if (mi(d->fd, DRM_IOCTL_MODE_GETRESOURCES, &res, &e) < 0) {
        d->last_errno = e; mp_close(d); return -e ? -e : -1;
    }
    d->w = (int)res.max_width; d->h = (int)res.max_height;

    if (ioctl(d->fd, DRM_IOCTL_SET_MASTER, NULL) == 0) {
        d->master = 1;
        snprintf(d->last_step, sizeof d->last_step, "set_master");
    } else {
        d->master = 0;
        d->last_errno = errno;
        snprintf(d->last_step, sizeof d->last_step, "set_master");
    }
    /* 拿不到 master 不算致命：某些平台 resources 可读、flip 会自己失败 */
    return 0;
}

int mp_pick_target(mp_dev *d, uint32_t *conn_out)
{
    struct drm_mode_card_res res;
    uint32_t crtcs[16], conns[32], encs[32], fbs[4];
    int e = 0;

    memset(&res, 0, sizeof res);
    res.crtc_id_ptr = (uint64_t)(uintptr_t)crtcs;
    res.connector_id_ptr = (uint64_t)(uintptr_t)conns;
    res.encoder_id_ptr = (uint64_t)(uintptr_t)encs;
    res.fb_id_ptr = (uint64_t)(uintptr_t)fbs;
    res.count_crtcs = 16; res.count_connectors = 32; res.count_encoders = 32; res.count_fbs = 4;
    if (mi(d->fd, DRM_IOCTL_MODE_GETRESOURCES, &res, &e) < 0) { d->last_errno = e; return -e; }

    uint32_t best_conn = 0, best_crtc = 0, best_type = 0;
    for (uint32_t i = 0; i < res.count_connectors; i++) {
        struct drm_mode_get_connector c;
        memset(&c, 0, sizeof c);
        c.connector_id = conns[i];
        if (ioctl(d->fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) < 0) continue;
        if (c.connection != 1 /* connected */) continue;
        struct drm_mode_get_encoder en;
        memset(&en, 0, sizeof en);
        en.encoder_id = c.encoder_id;
        uint32_t crtc = 0;
        if (c.encoder_id && ioctl(d->fd, DRM_IOCTL_MODE_GETENCODER, &en) == 0) crtc = en.crtc_id;
        /* 优先 DSI（手机主屏），否则第一个已连接 */
        if (!best_conn || (c.connector_type == DRM_MODE_CONNECTOR_DSI && best_type != DRM_MODE_CONNECTOR_DSI)) {
            best_conn = c.connector_id; best_crtc = crtc; best_type = c.connector_type;
        }
    }
    if (!best_conn) { d->last_errno = ENODEV; return -ENODEV; }

    /* connector 没绑 crtc 时，取第一个可用 crtc */
    if (!best_crtc && res.count_crtcs) best_crtc = crtcs[0];
    d->connector_id = best_conn;
    d->conn_type = best_type;
    d->crtc_id = best_crtc;
    if (conn_out) *conn_out = best_conn;
    return best_crtc ? 0 : -ENODEV;
}

int mp_import(mp_dev *d, int dmabuf_fd, uint32_t w, uint32_t h, uint32_t pitch,
              uint32_t fourcc, uint32_t *out_fb)
{
    struct drm_prime_handle ph;
    struct drm_mode_fb_cmd2 fb2;
    int e = 0;

    memset(&ph, 0, sizeof ph);
    ph.fd = (uint32_t)dmabuf_fd;
    ph.flags = DRM_CLOEXEC;
    if (mi(d->fd, DRM_IOCTL_PRIME_FD_TO_HANDLE, &ph, &e) < 0) {
        d->last_errno = e; snprintf(d->last_step, sizeof d->last_step, "prime"); return -e;
    }

    memset(&fb2, 0, sizeof fb2);
    fb2.width  = w;
    fb2.height = h;
    fb2.pixel_format = fourcc;
    fb2.handles[0] = ph.handle;
    fb2.pitches[0] = pitch;
    fb2.offsets[0] = 0;
    fb2.modifier[0] = 0;          /* LINEAR，QTI gralloc 先按这个试 */
    if (ioctl(d->fd, DRM_IOCTL_MODE_ADDFB2, &fb2) == 0) {
        if (out_fb) *out_fb = fb2.fb_id;
        d->cur_fb = fb2.fb_id;
        return 0;
    }
    e = errno;
    snprintf(d->last_step, sizeof d->last_step, "addfb2");

    /* 退路：老 AddFB（无 modifier/多平面） */
    struct drm_mode_fb_cmd fb1;
    memset(&fb1, 0, sizeof fb1);
    fb1.width = w; fb1.height = h; fb1.pitch = pitch;
    fb1.bpp = 32; fb1.depth = 24; fb1.handle = ph.handle;
    if (ioctl(d->fd, DRM_IOCTL_MODE_ADDFB, &fb1) == 0) {
        if (out_fb) *out_fb = fb1.fb_id;
        d->cur_fb = fb1.fb_id;
        return 0;
    }
    d->last_errno = errno ? errno : e;
    snprintf(d->last_step, sizeof d->last_step, "addfb");
    return -(d->last_errno);
}

/* dma-buf 首次导入 + 缓存，然后 flip。pitch_px 是像素 stride。 */
int mp_present(mp_dev *d, int dmabuf_fd, uint32_t w, uint32_t h,
               uint32_t pitch_px, uint32_t fourcc)
{
    if (!d || d->fd < 0) return -EBADF;
    uint32_t pitch = pitch_px * 4u;      /* 字节！传像素值进 ADDFB2 必 EINVAL */
    uint32_t fb = 0;
    int i;
    for (i = 0; i < d->n_fbc; i++) {
        if (d->fbc[i].fd == dmabuf_fd && d->fbc[i].fourcc == fourcc) { fb = d->fbc[i].fb; break; }
    }
    if (!fb) {
        int ir = mp_import(d, dmabuf_fd, w, h, pitch, fourcc, &fb);
        if (ir != 0) return ir;
        if (d->n_fbc < (int)(sizeof d->fbc / sizeof d->fbc[0])) {
            d->fbc[d->n_fbc].fd = dmabuf_fd;
            d->fbc[d->n_fbc].fb = fb;
            d->fbc[d->n_fbc].fourcc = fourcc;
            d->n_fbc++;
        }
    }
    int fr = mp_pageflip(d, fb);
    if (fr != 0) return fr;
    return mp_wait_flip(d, 100);
}

/* 给 crtc 选模式 + 绑 fb。probe / OH 首次上屏都靠它。
 *
 * ⚠ 这里踩过一个真机坑：DRM_IOCTL_MODE_SETCRTC 的结构体在**不同内核**上字段顺序不一样，
 *   4.19 的 uapi 是 `set_connectors_ptr` 打头（struct drm_mode_crtc），
 *   5.7+ 改成了 `crtc_id` 打头（struct drm_mode_setcrtc）。两者都是 104 字节，
 *   用错顺序时内核读到的是垃圾指针 → 只回 EFAULT(14)，看不出是顺序问题。
 *   所以这里两种布局都试，谁成功用谁，并把结果打进日志 —— 不再靠猜。 */
struct mp_crtc_old {          /* kernel <= 5.6 / uapi struct drm_mode_crtc */
    uint64_t set_connectors_ptr;
    uint32_t count_connectors;
    uint32_t crtc_id;
    uint32_t fb_id;
    uint32_t x, y;
    uint32_t gamma_size;
    uint32_t mode_valid;
    struct drm_mode_modeinfo mode;
};
struct mp_crtc_new {          /* kernel >= 5.7 / uapi struct drm_mode_setcrtc */
    uint32_t crtc_id;
    uint32_t fb_id;
    uint32_t x, y;
    uint32_t connector_count;
    uint32_t pad;
    uint64_t set_connectors_ptr;
    struct drm_mode_modeinfo mode;
};
_Static_assert(sizeof(struct mp_crtc_old) == 104, "old setcrtc 必须 104 字节");
_Static_assert(sizeof(struct mp_crtc_new) == 104, "new setcrtc 必须 104 字节");

/* 取 connector 的模式表，按 MUNCH_MODE 或"首选模式"定下 d->picked_mode。
 * 返回模式个数，负 errno 失败。给 mp_set_mode / 上游分配缓冲用（必须先知道
 * 真实分辨率再 ION 分配，否则会照 max_width=16384 去要 540MB）。 */
static int mp_load_mode(mp_dev *d)
{
    struct drm_mode_get_connector c;
    struct drm_mode_modeinfo modes[32];
    uint32_t nm, i;
    int e = 0;

    if (!d || d->fd < 0) return -EBADF;
    if (!d->connector_id) return -ENODEV;

    memset(&c, 0, sizeof c);
    c.connector_id = d->connector_id;
    if (mi(d->fd, DRM_IOCTL_MODE_GETCONNECTOR, &c, &e) < 0) { d->last_errno = e; return -e; }
    if (!c.count_modes) { d->last_errno = ENODEV; return -ENODEV; }

    nm = c.count_modes > 32 ? 32 : c.count_modes;
    memset(modes, 0, sizeof modes);
    c.modes_ptr = (uint64_t)(uintptr_t)modes;
    c.count_modes = nm;
    /* ⚠ 必须把不要的东西清零：pass1 回填的 count_props=18 / count_encoders=1 若留着，
     * 对应的 props_ptr / encoders_ptr 是 0，内核照样去 copy_to_user(NULL) → EFAULT(14)。
     * drm-paint9.c 是这么写的，所以它能拿到模式；我们照抄这条纪律。 */
    c.count_props = 0; c.props_ptr = 0; c.prop_values_ptr = 0;
    c.count_encoders = 0; c.encoders_ptr = 0;
    if (mi(d->fd, DRM_IOCTL_MODE_GETCONNECTOR, &c, &e) < 0) { d->last_errno = e; return -e; }
    nm = c.count_modes > 32 ? 32 : c.count_modes;
    if (!nm) { d->last_errno = ENODEV; return -ENODEV; }

    uint32_t pick = 0;
    const char *env = getenv("MUNCH_MODE");
    if (env) {
        unsigned mw = 0, mh = 0;
        if (sscanf(env, "%ux%u", &mw, &mh) == 2) {
            for (i = 0; i < nm; i++)
                if (modes[i].hdisplay == mw && modes[i].vdisplay == mh) { pick = i; break; }
        }
    }
    memset(&d->picked_mode, 0, sizeof d->picked_mode);
    snprintf(d->picked_mode.name, sizeof d->picked_mode.name, "%.31s", modes[pick].name);
    d->picked_mode.clock    = modes[pick].clock;
    d->picked_mode.hdisplay = modes[pick].hdisplay;
    d->picked_mode.vdisplay = modes[pick].vdisplay;
    d->picked_mode.htotal   = modes[pick].htotal;
    d->picked_mode.vtotal   = modes[pick].vtotal;
    d->picked_mode.vrefresh = modes[pick].vrefresh;

    /* SETCRTC 需要完整 modeinfo，这里留一份给 set_mode 用 */
    memcpy(&d->picked_modeinfo, &modes[pick], sizeof(struct drm_mode_modeinfo));
    d->has_mode = 1;
    return (int)nm;
}

int mp_query_mode(mp_dev *d, uint32_t *out_w, uint32_t *out_h)
{
    int n = mp_load_mode(d);
    if (n < 0) return n;
    if (out_w) *out_w = d->picked_mode.hdisplay;
    if (out_h) *out_h = d->picked_mode.vdisplay;
    return n;
}

int mp_set_mode(mp_dev *d, uint32_t fb_id, uint32_t *out_w, uint32_t *out_h)
{
    uint32_t conn;
    struct drm_mode_modeinfo mode;
    int r;

    if (!d || d->fd < 0) return -EBADF;
    if (!d->connector_id) return -ENODEV;
    conn = d->connector_id;

    if (!d->has_mode) {
        r = mp_load_mode(d);
        if (r < 0) return r;
    }
    mode = d->picked_modeinfo;

    /* 布局 A：4.19 老顺序 */
    {
        struct mp_crtc_old s;
        memset(&s, 0, sizeof s);
        s.set_connectors_ptr = (uint64_t)(uintptr_t)&conn;
        s.count_connectors = 1;
        s.crtc_id = d->crtc_id;
        s.fb_id = fb_id;
        s.mode_valid = 1;
        s.mode = mode;
        if (ioctl(d->fd, DRM_IOCTL_MODE_SETCRTC, &s) == 0) {
            d->setcrtc_layout = 1;
            goto ok;
        }
        d->setcrtc_err_a = errno;
        d->last_errno = errno;
    }
    /* 布局 B：5.7+ 新顺序 */
    {
        struct mp_crtc_new s;
        memset(&s, 0, sizeof s);
        s.crtc_id = d->crtc_id;
        s.fb_id = fb_id;
        s.connector_count = 1;
        s.set_connectors_ptr = (uint64_t)(uintptr_t)&conn;
        s.mode = mode;
        if (ioctl(d->fd, DRM_IOCTL_MODE_SETCRTC, &s) == 0) {
            d->setcrtc_layout = 2;
            goto ok;
        }
        d->setcrtc_err_b = errno;
        d->last_errno = errno;
        return -errno;
    }
ok:
    d->mode_w = mode.hdisplay;
    d->mode_h = mode.vdisplay;
    d->cur_fb = fb_id;
    if (out_w) *out_w = d->mode_w;
    if (out_h) *out_h = d->mode_h;
    return 0;
}

int mp_pageflip(mp_dev *d, uint32_t fb_id)
{
    struct drm_mode_crtc_page_flip pf;
    int e = 0;
    memset(&pf, 0, sizeof pf);
    pf.crtc_id = d->crtc_id;
    pf.fb_id = fb_id;
    pf.flags = 0;                 /* 不要 EVENT：先同步等 vblank 验证通路 */
    pf.reserved = 0;
    if (mi(d->fd, DRM_IOCTL_MODE_PAGE_FLIP, &pf, &e) < 0) { d->last_errno = e; return -e; }
    d->cur_fb = fb_id;
    return 0;
}

int mp_wait_flip(mp_dev *d, int timeout_ms)
{
    drm_wait_vblank_t v;
    int e = 0;
    memset(&v, 0, sizeof v);
    v.request.type = _DRM_VBLANK_RELATIVE;
    v.request.sequence = 1;
    v.request.signal = 0;
    if (timeout_ms > 0) {
        /* 简易超时：ioctl 本身阻塞到 vblank，超时保护交给上层 */
        (void)timeout_ms;
    }
    if (mi(d->fd, DRM_IOCTL_WAIT_VBLANK, &v, &e) < 0) { d->last_errno = e; return -e; }
    return 0;
}
