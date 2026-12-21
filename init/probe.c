/* 路线 B M1 探针 init：只用来看“内核是否起来 + 串口是否通 + 能不能点屏”。
 * 不依赖 OH、不依赖动态库，static 编。
 * 输出三道路径：
 *   1. /dev/console（内核已打开的串口控制台，ttyGS0）
 *   2. /dev/kmsg（pstore/ramoops 能抓到）
 *   3. /dev/fb0（若 simpledrm/msm 提供了 framebuffer）
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

static int kfd = -1;

static void out(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n > (int)sizeof(buf) - 1) n = sizeof(buf) - 1;
    write(1, buf, n);
    if (kfd >= 0) write(kfd, buf, n);
}

static int paint(void)
{
    int w = 1080, h = 2400;
    unsigned long need = (unsigned long)w * h * 4;
    unsigned char *fb;
    int fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) {
        out("[probe] 无 /dev/fb0 (errno=%d)\n", errno);
        return -1;
    }
    fb = mmap(0, need, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb == MAP_FAILED) {
        out("[probe] fb mmap 失败 errno=%d\n", errno);
        close(fd);
        return -1;
    }
    /* 纯绿色满屏：一眼就能区分“黑屏”和“出图了但内容错” */
    for (unsigned long i = 0; i < (unsigned long)w * h; i++) {
        fb[i * 4 + 0] = 0x00;
        fb[i * 4 + 1] = 0xFF;
        fb[i * 4 + 2] = 0x00;
        fb[i * 4 + 3] = 0x00;
    }
    msync(fb, need, MS_SYNC);
    out("[probe] fb 已绘绿屏 %dx%d\n", w, h);
    return 0;
}

int main(void)
{
    struct utsname u;
    mkdir("/proc", 0755); mkdir("/sys", 0755); mkdir("/dev", 0755);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);

    kfd = open("/dev/kmsg", O_WRONLY);

    out("\n===== munch route-B probe (M1) =====\n");
    if (uname(&u) == 0)
        out("[probe] uname: %s %s %s\n", u.sysname, u.release, u.machine);
    {
        char cl[2048] = {0};
        int f = open("/proc/cmdline", O_RDONLY);
        if (f >= 0) {
            ssize_t n = read(f, cl, sizeof(cl) - 1);
            if (n > 0) out("[probe] cmdline: %s\n", cl);
            close(f);
        }
    }
    out("[probe] 检查面板节点...\n");
    {
        const char *c[] = {"/sys/class/drm/card0-DSI-1",
                          "/sys/class/graphics/fb0",
                          "/sys/devices/platform/soc/ae00000.qcom,mdss_mdp",
                          NULL};
        struct stat st;
        for (int i = 0; c[i]; i++)
            out("[probe] %-60s %s\n", c[i], stat(c[i], &st) == 0 ? "存在" : "无");
    }
    paint();
    out("[probe] 进入待机循环（串口保持），按 Ctrl+A x 退出\n");
    for (;;) {
        sleep(30);
        out("[probe] alive\n");
    }
    return 0;
}
