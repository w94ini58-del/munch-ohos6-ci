/* SPDX-License-Identifier: Apache-2.0
 * vp_touch_uinput.c — 宿主桥触摸 ops ←→ /dev/uinput 多点触摸设备适配（v1 竖屏单槽）
 *
 * 参照 anco_vp_uinput_core.c 的 uinput 注册/MT 协议；首期裁剪：
 *   - 面板竖屏 1080×2400，不做横竖屏旋转逆映射（rotation 留上机按 InputReader 方向补）；
 *   - 单槽跟踪，pointer_id 暂不展开多 slot；
 *   - 坐标契约 Q16（x_q16 >> 16 取像素），压力 Q16 → 0..1024。
 *
 * 未接真机前 ops 可整体置 NULL；open 失败不影响 present 通路。
 */
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <linux/uinput.h>

#include "munch_vp_bridge.h"
#include "munch_vp_proto.h"

static int g_fd = -1;

static int emit(int fd, uint16_t type, uint16_t code, int32_t value)
{
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.code = code;
    ev.value = value;
    if (write(fd, &ev, sizeof(ev)) != (ssize_t)sizeof(ev)) return -1;
    return 0;
}

/* 打开并创建 uinput 触摸设备；幂等。0 成功，负 errno 失败。 */
int vp_uinput_touch_open(void)
{
    struct uinput_setup uset;
    struct uinput_abs_setup abs;

    if (g_fd >= 0) return 0;
    g_fd = open("/dev/uinput", O_RDWR | O_CLOEXEC);
    if (g_fd < 0) return -1;

    ioctl(g_fd, UI_SET_EVBIT, EV_KEY);
    ioctl(g_fd, UI_SET_KEYBIT, BTN_TOUCH);
    ioctl(g_fd, UI_SET_EVBIT, EV_ABS);
    ioctl(g_fd, UI_SET_ABSBIT, ABS_MT_SLOT);
    ioctl(g_fd, UI_SET_ABSBIT, ABS_MT_TRACKING_ID);
    ioctl(g_fd, UI_SET_ABSBIT, ABS_MT_POSITION_X);
    ioctl(g_fd, UI_SET_ABSBIT, ABS_MT_POSITION_Y);
    ioctl(g_fd, UI_SET_ABSBIT, ABS_MT_PRESSURE);
    ioctl(g_fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);

    memset(&abs, 0, sizeof(abs));
    abs.code = ABS_MT_POSITION_X;
    abs.absinfo.minimum = 0;
    abs.absinfo.maximum = MUNCH_DISP_WIDTH - 1;
    ioctl(g_fd, UI_ABS_SETUP, &abs);

    memset(&abs, 0, sizeof(abs));
    abs.code = ABS_MT_POSITION_Y;
    abs.absinfo.minimum = 0;
    abs.absinfo.maximum = MUNCH_DISP_HEIGHT - 1;
    ioctl(g_fd, UI_ABS_SETUP, &abs);

    memset(&abs, 0, sizeof(abs));
    abs.code = ABS_MT_PRESSURE;
    abs.absinfo.minimum = 0;
    abs.absinfo.maximum = 1024;
    ioctl(g_fd, UI_ABS_SETUP, &abs);

    memset(&uset, 0, sizeof(uset));
    strncpy(uset.name, "munch-vp-touch", UINPUT_MAX_NAME_SIZE - 1);
    uset.id.bustype = BUS_VIRTUAL;
    uset.id.vendor  = 0x16c0;
    uset.id.product = 0x0c01;
    uset.id.version = 1;
    if (ioctl(g_fd, UI_DEV_SETUP, &uset) < 0) { close(g_fd); g_fd = -1; return -1; }
    if (ioctl(g_fd, UI_DEV_CREATE) < 0)       { close(g_fd); g_fd = -1; return -1; }
    return 0;
}

static int clamp_pix(int32_t v, uint32_t max)
{
    if (v < 0) return 0;
    if ((uint32_t)v >= max) return (int32_t)max - 1;
    return v;
}

static int uinput_inject(int action, uint32_t x_q16, uint32_t y_q16, uint32_t pressure_q16)
{
    int32_t x, y, pr;
    int down;

    if (g_fd < 0) return -1;

    x = clamp_pix((int32_t)(x_q16 >> 16), MUNCH_DISP_WIDTH);
    y = clamp_pix((int32_t)(y_q16 >> 16), MUNCH_DISP_HEIGHT);
    /* 压力 Q16（0..1 ×65536）→ 0..1024：缩放 6 位（65536/1024=64） */
    pr = (int32_t)(pressure_q16 >> 6);
    if (pr < 0) pr = 0;
    if (pr > 1024) pr = 1024;
    if (pr == 0) pr = 512;

    switch (action) {
    case MUNCH_TOUCH_DOWN:
    case MUNCH_TOUCH_POINTER_DOWN:
        down = 1;
        break;
    case MUNCH_TOUCH_UP:
    case MUNCH_TOUCH_CANCEL:
    case MUNCH_TOUCH_POINTER_UP:
        down = 0;
        break;
    default:
        return -1;
    }

    emit(g_fd, EV_KEY, BTN_TOUCH, down);
    emit(g_fd, EV_ABS, ABS_MT_SLOT, 0);
    if (down) {
        emit(g_fd, EV_ABS, ABS_MT_TRACKING_ID, 0);
        emit(g_fd, EV_ABS, ABS_MT_POSITION_X, x);
        emit(g_fd, EV_ABS, ABS_MT_POSITION_Y, y);
        emit(g_fd, EV_ABS, ABS_MT_PRESSURE, pr);
    } else {
        emit(g_fd, EV_ABS, ABS_MT_TRACKING_ID, -1);
    }
    emit(g_fd, EV_SYN, SYN_REPORT, 0);
    return 0;
}

static const struct vp_touch_ops uinput_touch_ops = {
    .inject = uinput_inject,
};

const struct vp_touch_ops *vp_uinput_touch_ops(void)
{
    return &uinput_touch_ops;
}
