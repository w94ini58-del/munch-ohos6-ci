/* r100: 路线3 独立 OH 用户态图形界面：OH_Drawing(Skia) 渲染 + ION dma-buf + DRM/KMS 直出。
 * 运行在 cust 完整 OH 根盘 chroot 内，动态链接 OH musl；输入来自 /dev/input/event*。
 * 画面：深蓝渐变 + 大号 OH 标识 + 实时运动圆 + 三色磁贴（可触摸选择）+ 进度条。 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/syscall.h>
#include <math.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <linux/input.h>
#include "munch_drm_present.h"
#include "native_drawing/drawing_bitmap.h"
#include "native_drawing/drawing_brush.h"
#include "native_drawing/drawing_canvas.h"
#include "native_drawing/drawing_rect.h"
#include "native_drawing/drawing_point.h"

static OH_Drawing_Brush *g_brush;
static int g_W = 1080, g_H = 2400;
static int g_sel = 0;              /* 0..2 当前选中磁贴 */
static int g_touch_down = 0, g_touch_n = 0, g_touch_logged = 0;
static float g_tx = 540.0f, g_ty = 1200.0f;
typedef struct { int fd, xmin, xmax, ymin, ymax; } tdev;
static tdev g_td[8]; static int g_nev = 0;

static uint64_t now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
static void fill_rect(OH_Drawing_Canvas *c, float l, float t, float r, float b, uint32_t argb) {
    if (r <= l || b <= t) return;
    OH_Drawing_BrushSetColor(g_brush, argb);
    OH_Drawing_CanvasAttachBrush(c, g_brush);
    OH_Drawing_Rect *rc = OH_Drawing_RectCreate(l, t, r, b);
    OH_Drawing_CanvasDrawRect(c, rc);
    OH_Drawing_RectDestroy(rc);
    OH_Drawing_CanvasDetachBrush(c);
}
static void fill_circle(OH_Drawing_Canvas *c, float x, float y, float rad, uint32_t argb) {
    OH_Drawing_BrushSetColor(g_brush, argb);
    OH_Drawing_CanvasAttachBrush(c, g_brush);
    OH_Drawing_Point *pt = OH_Drawing_PointCreate(x, y);
    OH_Drawing_CanvasDrawCircle(c, pt, rad);
    OH_Drawing_PointDestroy(pt);
    OH_Drawing_CanvasDetachBrush(c);
}

struct glyph { char ch; const char *r[7]; };
static const struct glyph GLYPHS[] = {
 {'O',{"01110","10001","10001","10001","10001","10001","01110"}},
 {'P',{"11110","10001","10001","11110","10000","10000","10000"}},
 {'E',{"11111","10000","10000","11110","10000","10000","11111"}},
 {'N',{"10001","11001","10101","10011","10001","10001","10001"}},
 {'H',{"10001","10001","10001","11111","10001","10001","10001"}},
 {'A',{"01110","10001","10001","11111","10001","10001","10001"}},
 {'R',{"11110","10001","10001","11110","10100","10010","10001"}},
 {'M',{"10001","11011","10101","10101","10001","10001","10001"}},
 {'Y',{"10001","10001","01010","00100","00100","00100","00100"}},
 {'U',{"10001","10001","10001","10001","10001","10001","01110"}},
 {'T',{"11111","00100","00100","00100","00100","00100","00100"}},
 {'3',{"11110","00001","00001","01110","00001","00001","11110"}},
 {'S',{"01111","10000","10000","01110","00001","00001","11110"}},
 {'V',{"10001","10001","10001","10001","10001","01010","00100"}},
 {'I',{"01110","00100","00100","00100","00100","00100","01110"}},
 {'C',{"01110","10001","10000","10000","10000","10001","01110"}},
 {'K',{"10001","10010","10100","11000","10100","10010","10001"}},
 {'L',{"10000","10000","10000","10000","10000","10000","11111"}},
 {' ',{"00000","00000","00000","00000","00000","00000","00000"}},
 {'-',{"00000","00000","00000","11111","00000","00000","00000"}},
 {'0',{"01110","10001","10011","10101","11001","10001","01110"}},
 {'1',{"00100","01100","00100","00100","00100","00100","01110"}},
 {'2',{"01110","10001","00001","00010","00100","01000","11111"}},
 {'4',{"00010","00110","01010","10010","11111","00010","00010"}},
 {'5',{"11111","10000","11110","00001","00001","10001","01110"}},
 {'6',{"01110","10000","10000","11110","10001","10001","01110"}},
 {'7',{"11111","00001","00010","00100","01000","01000","01000"}},
 {'8',{"01110","10001","10001","01110","10001","10001","01110"}},
 {'9',{"01110","10001","10001","01111","00001","00001","01110"}},
 {':',{"00000","00100","00100","00000","00100","00100","00000"}},
};
static const struct glyph *find_glyph(char c) {
    for (size_t i = 0; i < sizeof(GLYPHS)/sizeof(GLYPHS[0]); i++) if (GLYPHS[i].ch == c) return &GLYPHS[i];
    return &GLYPHS[sizeof(GLYPHS)/sizeof(GLYPHS[0])-1];
}
static void draw_text(OH_Drawing_Canvas *c, const char *s, int scale, int top, uint32_t color) {
    int n = (int)strlen(s);
    int total = n * 5 * scale + (n > 1 ? (n - 1) * scale : 0);
    int cur = (g_W - total) / 2;
    for (int i = 0; i < n; i++) {
        const struct glyph *g = find_glyph(s[i]);
        for (int row = 0; row < 7; row++)
            for (int j = 0; j < 5; j++)
                if (g->r[row][j] == '1')
                    fill_rect(c, (float)(cur + j * scale), (float)(top + row * scale),
                              (float)(cur + (j + 1) * scale), (float)(top + (row + 1) * scale), color);
        cur += 6 * scale;
    }
}

/* ---------- evdev touch ---------- */
static int open_touch(void) {
    for (int i = 0; i < 8; i++) {
        char p[64]; snprintf(p, sizeof p, "/dev/input/event%d", i);
        int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned long absbits[8] = {0};
        if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absbits)), absbits) >= 0) {
            int hasx = (absbits[ABS_MT_POSITION_X / (8 * sizeof(long))] >> (ABS_MT_POSITION_X % (8 * sizeof(long)))) & 1;
            int hasy = (absbits[ABS_MT_POSITION_Y / (8 * sizeof(long))] >> (ABS_MT_POSITION_Y % (8 * sizeof(long)))) & 1;
            if (hasx && hasy) {
                struct input_absinfo ai;
                int xmin = 0, xmax = 1079, ymin = 0, ymax = 2399;
                if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ai) == 0) { xmin = ai.minimum; xmax = ai.maximum ? ai.maximum : 1079; }
                if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ai) == 0) { ymin = ai.minimum; ymax = ai.maximum ? ai.maximum : 2399; }
                printf("[OHUI] touch dev=%s x=%d..%d y=%d..%d\n", p, xmin, xmax, ymin, ymax);
                g_td[g_nev].fd = fd; g_td[g_nev].xmin = xmin; g_td[g_nev].xmax = xmax;
                g_td[g_nev].ymin = ymin; g_td[g_nev].ymax = ymax;
                g_nev++;
                if (g_nev >= 8) break;
                continue;
            }
        }
        close(fd);
    }
    printf("[OHUI] touch devices=%d\n", g_nev);
    return g_nev ? 0 : -1;
}
static float scale_x(const tdev *t, int v) { int d = t->xmax - t->xmin; return d > 0 ? (float)(v - t->xmin) * (float)(g_W - 1) / (float)d : (float)v; }
static float scale_y(const tdev *t, int v) { int d = t->ymax - t->ymin; return d > 0 ? (float)(v - t->ymin) * (float)(g_H - 1) / (float)d : (float)v; }
static void touch_poll(void) {
    for (int di = 0; di < g_nev; di++) {
        const tdev *td = &g_td[di];
        int fd = td->fd;
        struct input_event ev[32];
        ssize_t n;
        while ((n = read(fd, ev, sizeof ev)) > 0) {
            int cnt = (int)(n / (ssize_t)sizeof(struct input_event));
            for (int i = 0; i < cnt; i++) {
                if (ev[i].type == EV_ABS) {
                    if (ev[i].code == ABS_MT_POSITION_X) g_tx = scale_x(td, ev[i].value);
                    else if (ev[i].code == ABS_MT_POSITION_Y) g_ty = scale_y(td, ev[i].value);
                    else if (ev[i].code == ABS_MT_TRACKING_ID) {
                        if (ev[i].value >= 0) g_touch_down = 1; else { g_touch_down = 0; g_touch_logged = 0; }
                    }
                } else if (ev[i].type == EV_KEY && ev[i].code == BTN_TOUCH) {
                    if (ev[i].value) g_touch_down = 1; else { g_touch_down = 0; g_touch_logged = 0; }
                } else if (ev[i].type == EV_SYN && ev[i].code == SYN_REPORT) {
                    if (g_touch_down && !g_touch_logged) { g_touch_logged = 1; g_touch_n++; printf("[OHUI] touch down x=%.0f y=%.0f n=%d\n", g_tx, g_ty, g_touch_n); }
                    if (g_touch_down && g_ty >= 1600.0f && g_ty <= 1860.0f) {
                        for (int k = 0; k < 3; k++) {
                            float l = 100.0f + k * 290.0f, r = l + 240.0f;
                            if (g_tx >= l && g_tx <= r && g_sel != k) { g_sel = k; printf("[OHUI] select tile=%d at x=%.0f y=%.0f\n", k, g_tx, g_ty); }
                        }
                    }
                }
            }
        }
    }
}

static int ion_alloc(size_t len, int *out_fd) {
    int ion = open("/dev/ion", O_RDONLY | O_CLOEXEC);
    if (ion < 0) return -errno;
    struct { uint64_t len; uint32_t heap; uint32_t flags; uint32_t fd; uint32_t unused; } a;
    memset(&a, 0, sizeof a); a.len = len; a.heap = 1u << 25;
    if (ioctl(ion, _IOWR('I', 0, struct { uint64_t len; uint32_t heap; uint32_t flags; uint32_t fd; uint32_t unused; }), &a) == 0) {
        close(ion); *out_fd = (int)a.fd; return 0;
    }
    int e1 = errno;
    struct { uint64_t len; uint32_t align; uint32_t heap; uint32_t flags; uint32_t fd; } b;
    memset(&b, 0, sizeof b); b.len = len; b.align = 4096; b.heap = 1u << 25;
    if (ioctl(ion, _IOWR('I', 0, struct { uint64_t len; uint32_t align; uint32_t heap; uint32_t flags; uint32_t fd; }), &b) == 0) {
        close(ion); *out_fd = (int)b.fd; return 0;
    }
    int e2 = errno; close(ion); printf("[OHUI] ion alloc fail e1=%d e2=%d\n", e1, e2); return -e2;
}

int main(int argc, char **argv) {
    int max_frames = argc > 1 ? atoi(argv[1]) : 0; /* 0 = 无限 */
    printf("[OHUI] start pid=%d frames=%d\n", getpid(), max_frames);

    mp_dev d; memset(&d, 0, sizeof d); d.fd = -1;
    int r = mp_open(&d, "/dev/dri/card0");
    printf("[OHUI] mp_open r=%d master=%d errno=%d\n", r, d.master, d.last_errno);
    if (r != 0) return 1;
    r = mp_pick_target(&d, NULL);
    printf("[OHUI] pick r=%d crtc=%u conn=%u\n", r, d.crtc_id, d.connector_id);
    if (r != 0) return 2;
    uint32_t mw = 0, mh = 0;
    r = mp_query_mode(&d, &mw, &mh);
    printf("[OHUI] mode r=%d %ux%u\n", r, mw, mh);
    if (r < 0 || mw == 0) { mw = 1080; mh = 2400; }
    g_W = (int)mw; g_H = (int)mh;

    /* 双缓冲 ION */
    int fd[2] = {-1, -1}; unsigned char *map[2] = {NULL, NULL};
    size_t blen = (size_t)g_W * (size_t)g_H * 4u;
    for (int i = 0; i < 2; i++) {
        r = ion_alloc(blen, &fd[i]);
        if (r != 0) { printf("[OHUI] buf%d ion fail r=%d\n", i, r); return 3; }
        map[i] = (unsigned char *)mmap(NULL, blen, PROT_READ | PROT_WRITE, MAP_SHARED, fd[i], 0);
        if (map[i] == MAP_FAILED) { printf("[OHUI] buf%d mmap fail errno=%d\n", i, errno); return 4; }
        memset(map[i], 0, blen);
    }
    uint32_t fb0 = 0;
    r = mp_import(&d, fd[0], (uint32_t)g_W, (uint32_t)g_H, (uint32_t)g_W * 4u, 0x34324241u, &fb0);
    printf("[OHUI] import fb0 r=%d fb=%u err=%d\n", r, fb0, d.last_errno);
    if (r != 0) return 5;
    uint32_t ow = 0, oh = 0;
    r = mp_set_mode(&d, fb0, &ow, &oh);
    printf("[OHUI] set_mode r=%d %ux%u layout=%d errA=%d errB=%d\n", r, ow, oh, d.setcrtc_layout, d.setcrtc_err_a, d.setcrtc_err_b);
    if (r != 0) return 6;
    int bf = open("/sys/class/backlight/panel0-backlight/brightness", O_WRONLY);
    if (bf >= 0) { if (write(bf, "2047", 4) < 0) {} close(bf); }

    r = open_touch();
    printf("[OHUI] touch init r=%d devices=%d\n", r, g_nev);

    OH_Drawing_Bitmap *bmp = OH_Drawing_BitmapCreate();
    OH_Drawing_BitmapFormat fmt = { COLOR_FORMAT_RGBA_8888, ALPHA_FORMAT_PREMUL };
    OH_Drawing_BitmapBuild(bmp, (uint32_t)g_W, (uint32_t)g_H, &fmt);
    uint8_t *pix = (uint8_t *)OH_Drawing_BitmapGetPixels(bmp);
    uint32_t bstride = (uint32_t)g_W * 4u;
    OH_Drawing_Canvas *canvas = OH_Drawing_CanvasCreate();
    OH_Drawing_CanvasBind(canvas, bmp);
    g_brush = OH_Drawing_BrushCreate();
    printf("[OHUI] bitmap %dx%d pix=%p stride=%u\n", g_W, g_H, (void *)pix, bstride);
    if (!pix) return 7;

    uint64_t t0 = now_ms();
    int sent = 0;
    for (int f = 0; (max_frames <= 0 || f < max_frames); f++) {
        touch_poll();
        uint64_t ms = now_ms() - t0;
        float t = (float)(ms % 6000) / 6000.0f;

        /* 背景渐变（30 条横带） */
        for (int y = 0; y < 30; y++) {
            int R = 4 + y * 6 / 30, G = 12 + y * 26 / 30, B = 24 + y * 36 / 30;
            fill_rect(canvas, 0.0f, (float)(y * g_H / 30), (float)g_W, (float)((y + 1) * g_H / 30),
                      0xFF000000u | ((uint32_t)R << 16) | ((uint32_t)G << 8) | (uint32_t)B);
        }
        /* 顶部/底部分隔线 */
        fill_rect(canvas, 0, 150, (float)g_W, 160, 0xFF00BED2u);
        fill_rect(canvas, 0, (float)g_H - 12, (float)g_W, (float)g_H, 0xFF00BED2u);
        /* 实时时钟（内核 CLOCK_REALTIME，按北京时间 +8 显示） */
        struct timespec kts; memset(&kts, 0, sizeof kts);
        if (syscall(SYS_clock_gettime, CLOCK_REALTIME, &kts) != 0) kts.tv_sec = time(NULL);
        time_t nowt = kts.tv_sec; struct tm tmv; memset(&tmv, 0, sizeof tmv); gmtime_r(&nowt, &tmv);
        int hh = (tmv.tm_hour + 8) % 24;
        char tb[8]; snprintf(tb, sizeof tb, "%02d:%02d", hh, tmv.tm_min);
        static long last_clk = -1;
        if (nowt / 60 != last_clk) { last_clk = nowt / 60; printf("[OHUI] clock raw=%ld gm=%04d-%02d-%02d %02d:%02d hh=%02d show=%s\n", (long)nowt, tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, hh, tb); }
        draw_text(canvas, tb, 20, 220, 0xFFACEAFFu);
        /* 主标题 */
        draw_text(canvas, "OH", 64, 430, 0xFFF5FAFFu);
        fill_rect(canvas, 190, 930, 890, 936, 0xFF00BED2u);
        draw_text(canvas, "OPEN HARMONY", 12, 980, 0xFFEBF4FCu);
        draw_text(canvas, "ROUTE3", 20, 1160, 0xFF50E1D2u);
        draw_text(canvas, "LIVE UI", 14, 1380, 0xFF5AF08Cu);

        /* 三色磁贴 */
        uint32_t cols[3] = { 0xFFA000FFu, 0xFFFF8000u, 0xFF3DDC84u };
        for (int i = 0; i < 3; i++) {
            float l = 100.0f + i * 290.0f, r = l + 240.0f;
            fill_rect(canvas, l, 1600, r, 1860, cols[i]);
            if (g_sel == i) {
                fill_rect(canvas, l, 1576, r, 1600, 0xFFFFFFFFu);
                fill_rect(canvas, l, 1860, r, 1884, 0xFFFFFFFFu);
                fill_rect(canvas, l - 14, 1576, l, 1884, 0xFFFFFFFFu);
                fill_rect(canvas, r, 1576, r + 14, 1884, 0xFFFFFFFFu);
            }
        }
        /* 运动橙色圆（绕中心画椭圆轨道） */
        float ang = t * 6.28318f;
        float cx = g_W * 0.5f + 320.0f * cosf(ang);
        float cy = 2060.0f + 68.0f * sinf(ang);
        fill_circle(canvas, cx, cy, 56.0f, 0xFFFF8000u);
        /* 触摸点十字标 */
        if (g_touch_n > 0) {
            uint32_t tc = g_touch_down ? 0xFFFFFFFFu : 0xFF80C8FFu;
            fill_rect(canvas, g_tx - 46, g_ty - 6, g_tx + 46, g_ty + 6, tc);
            fill_rect(canvas, g_tx - 6, g_ty - 46, g_tx + 6, g_ty + 46, tc);
        }
        /* 底部循环进度条 + 帧节拍条 */
        float prog = (float)((ms % 3000) / 3000.0f);
        fill_rect(canvas, 80, 2200, 80 + 920.0f * prog, 2236, 0xFF00C8C8u);
        float fprog = (float)(ms % 1000) / 1000.0f;
        fill_rect(canvas, 80, 2256, 80 + 920.0f * fprog, 2276, 0xFF7A5CFFu);

        /* 拷贝到 ION buffer 并通过 KMS 双缓冲翻转 */
        int bi = f & 1;
        for (int y = 0; y < g_H; y++)
            memcpy(map[bi] + (size_t)y * (size_t)g_W * 4u, pix + (size_t)y * bstride, (size_t)g_W * 4u);
        r = mp_present(&d, fd[bi], (uint32_t)g_W, (uint32_t)g_H, (uint32_t)g_W, 0x34324241u);
        if (r != 0) { printf("[OHUI] present frame=%d r=%d errno=%d\n", f, r, d.last_errno); break; }
        sent++;
        if (f == 0 || (f % 30) == 0) {
            uint32_t hs = 2166136261u;
            for (size_t k = 0; k < blen; k += 997u) hs = (hs ^ map[bi][k]) * 16777619u;
            /* 每 30 帧输出一张 1/4 缩略 PPM 到 /data/local/tmp/ohui.ppm（PID1 /shot 取走） */
            int sw = g_W / 4, sh = g_H / 4;
            unsigned char *sb = (unsigned char *)malloc((size_t)sw * (size_t)sh * 3u);
            if (sb) {
                char ph[64];
                int pn = snprintf(ph, sizeof ph, "P6\n%d %d\n255\n", sw, sh);
                int pfd = open("/data/local/tmp/ohui.ppm.tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
                if (pfd >= 0) {
                    if (write(pfd, ph, (size_t)pn) < 0) {}
                    int o = 0;
                    for (int y = 0; y < sh; y++) {
                        const unsigned char *row = pix + (size_t)(y * 4) * bstride;
                        for (int x = 0; x < sw; x++) {
                            const unsigned char *q = row + (size_t)(x * 4) * 4u;
                            sb[o++] = q[0]; sb[o++] = q[1]; sb[o++] = q[2];
                        }
                    }
                    if (write(pfd, sb, (size_t)o) < 0) {}
                    close(pfd);
                    rename("/data/local/tmp/ohui.ppm.tmp", "/data/local/tmp/ohui.ppm");
                }
                free(sb);
            }
            printf("[OHUI] frame=%d buf=%d present=0 touches=%d down=%d sel=%d t=%ums pixhash=%08x\n", f, bi, g_touch_n, g_touch_down, g_sel, (unsigned)(ms % 100000), hs);
        }
        usleep(25000);
    }
    printf("[OHUI] done sent=%d\n", sent);
    mp_close(&d);
    return 0;
}
