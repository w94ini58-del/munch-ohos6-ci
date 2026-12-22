/* munch_drm_present —— 把 munch_gfx 出的 gralloc dma-buf 直接推到 DRM/KMS 上屏 */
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
    int      master;
    int      last_errno;
    int      setcrtc_err_a, setcrtc_err_b;
    int      setcrtc_layout;
    int      has_mode;
    struct drm_mode_modeinfo picked_modeinfo;
    struct { char name[32]; uint32_t clock; uint16_t hdisplay, vdisplay, htotal, vtotal, vrefresh; } picked_mode;
    struct { int fd; uint32_t fb; uint32_t fourcc; } fbc[8];
    int      n_fbc;
} mp_dev;

int  mp_open(mp_dev *d, const char *path);
int  mp_pick_target(mp_dev *d, uint32_t *conn_out);
int  mp_query_mode(mp_dev *d, uint32_t *out_w, uint32_t *out_h);
int  mp_import(mp_dev *d, int dmabuf_fd, uint32_t w, uint32_t h, uint32_t pitch,
               uint32_t fourcc, uint32_t *out_fb);
int  mp_present(mp_dev *d, int dmabuf_fd, uint32_t w, uint32_t h,
                uint32_t pitch_px, uint32_t fourcc);
int  mp_set_mode(mp_dev *d, uint32_t fb_id, uint32_t *out_w, uint32_t *out_h);
int  mp_pageflip(mp_dev *d, uint32_t fb_id);
int  mp_wait_flip(mp_dev *d, int timeout_ms);
void mp_close(mp_dev *d);

#endif
