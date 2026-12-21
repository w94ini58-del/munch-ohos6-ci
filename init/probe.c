/* 路线 B M1 探针 init：只看“内核是否起来 + 串口是否通 + 能不能点屏”。static 编，不依赖任何库。 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/mount.h>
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
    if (write(1, buf, n) < 0) { /* console 不可写就算了 */ }
    if (kfd >= 0 && write(kfd, buf, n) < 0) { /* kmsg 不可写就算了 */ }
}

static void paint(void)
{
    int w = 1080, h = 2400;
    size_t need = (size_t)w * h * 4;
    unsigned char *fb;
    int fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) {
        out("[probe] 无 /dev/fb0 (errno=%d)\n", errno);
        return;
    }
    fb = (unsigned char *)mmap(NULL, need, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb == MAP_FAILED) {
        out("[probe] fb mmap 失败 errno=%d\n", errno);
        close(fd);
        return;
    }
    for (size_t i = 0; i < (size_t)w * h; i++) {
        fb[i * 4 + 0] = 0x00;
        fb[i * 4 + 1] = 0xFF;
        fb[i * 4 + 2] = 0x00;
        fb[i * 4 + 3] = 0x00;
    }
    msync(fb, need, MS_SYNC);
    out("[probe] fb 已绘绿屏 %dx%d\n", w, h);
    close(fd);
}

int main(void)
{
    struct utsname u;
    struct stat st;
    const char *nodes[] = {
        "/sys/class/drm/card0-DSI-1",
        "/sys/class/graphics/fb0",
        "/sys/devices/platform/soc/ae00000.qcom,mdss_mdp",
        NULL,
    };

    mkdir("/proc", 0755); mkdir("/sys", 0755); mkdir("/dev", 0755);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);

    kfd = open("/dev/kmsg", O_WRONLY);

    out("\n===== munch route-B probe (M1) =====\n");
    if (uname(&u) == 0)
        out("[probe] uname: %s %s %s\n", u.sysname, u.release, u.machine);
    {
        char cl[2048];
        memset(cl, 0, sizeof(cl));
        int f = open("/proc/cmdline", O_RDONLY);
        if (f >= 0) {
            ssize_t n = read(f, cl, sizeof(cl) - 1);
            if (n > 0) out("[probe] cmdline: %s\n", cl);
            close(f);
        }
    }
    for (int i = 0; nodes[i]; i++)
        out("[probe] %-60s %s\n", nodes[i], stat(nodes[i], &st) == 0 ? "存在" : "无");
    paint();
    out("[probe] 进入待机循环（串口保持）\n");
    for (;;) {
        sleep(30);
        out("[probe] alive\n");
    }
    return 0;
}
