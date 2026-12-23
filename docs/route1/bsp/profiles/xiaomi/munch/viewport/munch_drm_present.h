/* munch_drm_present —— 把 munch_gfx 出的 gralloc dma-buf 直接推到 DRM/KMS 上屏
 *
 * 背景（真机实测，2026-12-22）：
 *   - munch 上**没有** /dev/fb0、没有 /dev/graphics（msm DRM only）
 *   - /dev/dri/card0 权限是 crw-rw-rw-，但 SELinux 上下文 u:r:shell:s0 下 open 仍然
 *     EACCES(13) → 在现网 Android 的 shell 进程里**不可能**上屏
 *   - 因此本模块的落地场景是：自编 boot.img 起来的 OH 内核 / init（uid 0、无 SELinux 限制）
 *
 * 用法（OH 侧 display HDI 的骨架）：
 *   mp_dev d; if (mp_open(&d, "/dev/dri/card0") == 0) {
 *       mp_pick_target(&d, NULL);
 *       for (;;) { munch_gfx_bind(g, i); 渲染; munch_gfx_flush(g, i, &s);
 *                  mp_present(&d, s.fd, w, h, (uint32_t)s.stride, 0x34324241u); }
 *   }
 *
 * 约束（不许绕）：
 *   - gralloc buffer 是 QTI 布局，AddFB2 用 modifier=0(LINEAR) 起步；失败了再试 AddFB 旧接口
 *   - 必须 SET_MASTER 才能 page-flip；退出要 DROP_MASTER，否则下次拿不到 master
 */
#ifndef MUNCH_DRM_PRESENT_H
#define MUNCH_DRM_PRESENT_H

#include <stdint.h>
#include <drm/drm_mode.h>

typedef struct {
    int      fd;
    int      w, h;
    uint32_t mode_w, mode_h;
    uint32_t crtc_id;
    uint32_t connector_id;
    uint32_t conn_type;
    uint32_t cur_fb;
    int      master;      /* 1 = 已 SET_MASTER */
    int      last_errno;
    char     last_step[24];   /* 最近失败的子步骤：set_master/prime/addfb2/addfb/setmode/flip */
    int      setcrtc_err_a, setcrtc_err_b;
    int      setcrtc_layout;      /* 0=还没试 1=4.19 老顺序可用 2=5.7+ 新顺序可用 */
    int      has_mode;            /* 1 = picked_modeinfo 已填 */
    struct drm_mode_modeinfo picked_modeinfo;
    struct { char name[32]; uint32_t clock; uint16_t hdisplay, vdisplay, htotal, vtotal, vrefresh; } picked_mode;
    /* dma-buf → framebuffer 缓存：每块缓冲只导入一次，之后只 flip（否则每帧
     * PRIME_FD_TO_HANDLE + ADDFB 会不停新建 GEM handle，跑几分钟就把内核对象耗光） */
    struct { int fd; uint32_t fb; uint32_t fourcc; } fbc[8];
    int      n_fbc;
} mp_dev;

/* 打开 card 并取到 resources/crtc/connector；0 成功，负 errno 失败 */
int  mp_open(mp_dev *d, const char *path);
int  mp_pick_target(mp_dev *d, uint32_t *conn_out);

/* 只取模式表（不做 SETCRTC）：真实分辨率拿它，别拿 max_width 去分配缓冲 */
int  mp_query_mode(mp_dev *d, uint32_t *out_w, uint32_t *out_h);

/* 把 dma-buf 导入成 KMS framebuffer（零拷贝），fb_id 写回 out_fb */
int  mp_import(mp_dev *d, int dmabuf_fd, uint32_t w, uint32_t h, uint32_t pitch,
               uint32_t fourcc, uint32_t *out_fb);

/* 一步到位：dma-buf 首次导入成 fb（并按 fd 缓存），然后 page-flip + 等一个 vblank。
 * pitch_px 是**像素**stride（字节 pitch 内部算 *4）。0 成功，负 errno 失败。 */
int  mp_present(mp_dev *d, int dmabuf_fd, uint32_t w, uint32_t h,
                uint32_t pitch_px, uint32_t fourcc);

/* 给 crtc 设模式并绑上 fb（首次上屏必须做：没 SETCRTC 的 crtc 是关着的，直接 flip 必 EINVAL）。
 * 选 connector 的首选模式，可用 MUNCH_MODE=1088x2400 覆盖。0 成功。 */
int  mp_set_mode(mp_dev *d, uint32_t fb_id, uint32_t *out_w, uint32_t *out_h);

int  mp_pageflip(mp_dev *d, uint32_t fb_id);
int  mp_wait_flip(mp_dev *d, int timeout_ms);

void mp_close(mp_dev *d);

#endif
