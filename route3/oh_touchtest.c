/* r102: 在独立 OH 用户态里创建 uinput 虚拟触摸屏并注入点击，验证 ohui 触摸选卡与响应。 */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <linux/uinput.h>

static int g_fd = -1;
static void emit(int type, int code, int val) {
    struct input_event ev; memset(&ev, 0, sizeof ev);
    ev.type = type; ev.code = code; ev.value = val;
    if (write(g_fd, &ev, sizeof ev) < 0) {}
}
static void syn(void) { emit(EV_SYN, SYN_REPORT, 0); }
static void tap(int x, int y, const char *tag) {
    printf("[TCH] tap %s x=%d y=%d\n", tag, x, y);
    emit(EV_ABS, ABS_MT_TRACKING_ID, 0);
    emit(EV_ABS, ABS_MT_POSITION_X, x);
    emit(EV_ABS, ABS_MT_POSITION_Y, y);
    emit(EV_KEY, BTN_TOUCH, 1); syn();
    usleep(180000);
    emit(EV_ABS, ABS_MT_TRACKING_ID, -1);
    emit(EV_KEY, BTN_TOUCH, 0); syn();
    usleep(350000);
}
int main(void) {
    printf("[TCH] start pid=%d\n", getpid());
    g_fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (g_fd < 0) { printf("[TCH] open /dev/uinput fail errno=%d\n", errno); return 1; }
    if (ioctl(g_fd, UI_SET_EVBIT, EV_KEY) < 0) {}
    if (ioctl(g_fd, UI_SET_EVBIT, EV_ABS) < 0) {}
    if (ioctl(g_fd, UI_SET_KEYBIT, BTN_TOUCH) < 0) {}
    if (ioctl(g_fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT) < 0) {}
    if (ioctl(g_fd, UI_SET_ABSBIT, ABS_MT_SLOT) < 0) {}
    if (ioctl(g_fd, UI_SET_ABSBIT, ABS_MT_TRACKING_ID) < 0) {}
    if (ioctl(g_fd, UI_SET_ABSBIT, ABS_MT_POSITION_X) < 0) {}
    if (ioctl(g_fd, UI_SET_ABSBIT, ABS_MT_POSITION_Y) < 0) {}
    struct uinput_setup us; memset(&us, 0, sizeof us);
    snprintf(us.name, sizeof us.name, "r102_vtouch");
    us.id.bustype = BUS_VIRTUAL; us.id.vendor = 0x1024; us.id.product = 0x0102; us.id.version = 1;
    us.ff_effects_max = 0;
    int r = ioctl(g_fd, UI_DEV_SETUP, &us);
    struct { int code, max; } axes[] = {
        { ABS_MT_POSITION_X, 1079 }, { ABS_MT_POSITION_Y, 2399 },
        { ABS_MT_SLOT, 9 }, { ABS_MT_TRACKING_ID, 65535 },
    };
    for (size_t i = 0; i < sizeof(axes)/sizeof(axes[0]); i++) {
        struct uinput_abs_setup as; memset(&as, 0, sizeof as);
        as.code = (unsigned short)axes[i].code;
        as.absinfo.minimum = 0; as.absinfo.maximum = axes[i].max;
        as.absinfo.fuzz = 0; as.absinfo.flat = 0; as.absinfo.resolution = 0;
        int ar = ioctl(g_fd, UI_ABS_SETUP, &as);
        printf("[TCH] ABS_SETUP code=%d max=%d r=%d\n", axes[i].code, axes[i].max, ar);
    }
    printf("[TCH] UI_DEV_SETUP r=%d errno=%d\n", r, errno);
    r = ioctl(g_fd, UI_DEV_CREATE);
    printf("[TCH] UI_DEV_CREATE r=%d errno=%d\n", r, errno);
    if (r < 0) return 2;
    sleep(5);   /* 等 ohui 扫描到虚拟事件节点后再开始点 */
    /* r208: 打开 GALLERY 验证多目录相册 9 张 PNG/JPEG/R3I 实际缩略图，并点选右下格 PNG-SKY.PNG */
    tap(630, 1548, "open-gallery");
    sleep(4);
    tap(855, 1695, "select-gallery-sky");
    sleep(12);
    printf("[TCH] done\n");
    sleep(30);
    ioctl(g_fd, UI_DEV_DESTROY);
    close(g_fd);
    return 0;
}
