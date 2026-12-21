// SPDX-License-Identifier: MIT
// probe-v3: M1b 观测探针
// 目的：在 mainline 6.6 arm64 + 厂商 DTB 下，尽可能建立一条“看得见”的通道。
//   1) 挂 proc/sys/dev/configfs
//   2) 用 configfs 组一个 CDC-ACM gadget（PC 侧应出现一个串口）
//   3) 把 /dev/kmsg 的历史 + 后续实时日志全部灌到 /dev/ttyGS0
//   4) 提供最小命令通道：uname / dmesg / ls <dir> / cat <file> / dt / udc / drm / tty / uptime / reboot / help
//   5) 900 秒后主动 exit -> 内核 panic -> panic=30 自动重启回 Android（无人值守自愈）
// 静态链接，不依赖 initramfs 里任何库。

#define _GNU_SOURCE
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dirent.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/utsname.h>
#include <sys/reboot.h>
#include <time.h>

static int g_out = -1;
static const char *TTY = "/dev/ttyGS0";

static void out(const char *s) {
    if (g_out < 0) return;
    size_t n = strlen(s);
    const char *p = s;
    while (n) {
        ssize_t w = write(g_out, p, n);
        if (w <= 0) return;
        p += w; n -= (size_t)w;
    }
}

static void outf(const char *fmt, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    out(buf);
}

static int wr(const char *path, const char *val) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    ssize_t n = write(fd, val, strlen(val));
    close(fd);
    return n == (ssize_t)strlen(val) ? 0 : -1;
}

static int rd_print(const char *path, int maxbytes) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) { outf("  !! 打不开 %s (%s)\n", path, strerror(errno)); return -1; }
    char buf[1024];
    int total = 0;
    ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0 && total < maxbytes) {
        ssize_t off = 0;
        while (off < n) { ssize_t w = write(g_out, buf + off, (size_t)(n - off)); if (w <= 0) break; off += w; }
        total += (int)n;
    }
    close(fd);
    out("\n");
    return total;
}

static void setup_mounts(void) {
    mkdir("/proc", 0755); mkdir("/sys", 0755); mkdir("/dev", 0755); mkdir("/tmp", 0777);
    if (access("/proc/cmdline", F_OK)) mount("proc", "/proc", "proc", 0, NULL);
    if (access("/sys/kernel", F_OK)) mount("sysfs", "/sys", "sysfs", 0, NULL);
    if (access("/dev/kmsg", F_OK)) mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
    mkdir("/sys/kernel/config", 0755);
    mount("configfs", "/sys/kernel/config", "configfs", 0, NULL);
}

static void wait_tty(int secs) {
    for (int i = 0; i < secs * 4; i++) {
        g_out = open(TTY, O_RDWR | O_NOCTTY);
        if (g_out >= 0) return;
        usleep(250000);
    }
}

// 组 CDC-ACM gadget；PC 侧应出现一个新串口（Windows 自动装 usbser）
static int setup_gadget(void) {
    const char *g = "/sys/kernel/config/usb_gadget/g1";
    if (access("/sys/kernel/config/usb_gadget", F_OK)) return -1;
    mkdir(g, 0755);
    char p[256];
#define W(sub, val) do { snprintf(p, sizeof p, "%s/%s", g, sub); wr(p, val); } while (0)
    W("idVendor", "0x1d6b");
    W("idProduct", "0x0104");
    W("bcdDevice", "0x0100");
    W("bcdUSB", "0x0200");
    W("bDeviceClass", "0x02");   // CDC -> Windows 自动绑 usbser.sys
    W("bDeviceSubClass", "0x00");
    W("bDeviceProtocol", "0x00");
    mkdir("/sys/kernel/config/usb_gadget/g1/strings/0x409", 0755);
    W("strings/0x409/serialnumber", "munch-m1b");
    W("strings/0x409/manufacturer", "munch-mainline");
    W("strings/0x409/product", "munch-probe-console");
    mkdir("/sys/kernel/config/usb_gadget/g1/configs/c.1", 0755);
    mkdir("/sys/kernel/config/usb_gadget/g1/configs/c.1/strings/0x409", 0755);
    W("configs/c.1/strings/0x409/configuration", "cdc-acm");
    W("configs/c.1/MaxPower", "500");
    mkdir("/sys/kernel/config/usb_gadget/g1/functions/acm.gs0", 0755);
    if (symlink("/sys/kernel/config/usb_gadget/g1/functions/acm.gs0",
                "/sys/kernel/config/usb_gadget/g1/configs/c.1/acm.gs0") && errno != EEXIST) {
        outf("symlink acm 失败: %s\n", strerror(errno));
    }
    DIR *d = opendir("/sys/class/udc");
    if (!d) { out("!! /sys/class/udc 不存在：dwc3 没起来\n"); return -1; }
    struct dirent *e; char udc[128] = "";
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        snprintf(udc, sizeof udc, "%s", e->d_name);
        break;
    }
    closedir(d);
    if (!udc[0]) { out("!! /sys/class/udc 是空的：没有 UDC 设备\n"); return -1; }
    outf("[gadget] 绑定 UDC=%s\n", udc);
    W("UDC", udc);
    return 0;
}

static void dump_env(void) {
    out("\n======== munch M1b probe v3 ========\n");
    out("--- /proc/cmdline ---\n"); rd_print("/proc/cmdline", 2048);
    out("--- uname ---\n");
    struct utsname u;
    if (uname(&u) == 0) outf("%s %s %s %s\n", u.sysname, u.release, u.version, u.machine);
    out("--- DT model ---\n"); rd_print("/sys/firmware/devicetree/base/model", 512);
    out("--- DT compatible ---\n"); rd_print("/sys/firmware/devicetree/base/compatible", 512);
    const char *dirs[] = { "/dev", "/sys/class/udc", "/sys/class/drm", "/sys/class/tty" };
    for (unsigned i = 0; i < sizeof(dirs)/sizeof(dirs[0]); i++) {
        outf("--- %s ---\n", dirs[i]);
        DIR *d = opendir(dirs[i]);
        if (!d) { out("  (无)\n"); continue; }
        struct dirent *e;
        while ((e = readdir(d))) { if (e->d_name[0] == '.') continue; outf("  %s\n", e->d_name); }
        closedir(d);
    }
    out("===================================\n");
}

static void do_cmd(char *line) {
    while (*line == '\r' || *line == ' ' || *line == '\n') line++;
    char *nl = strpbrk(line, "\r\n"); if (nl) *nl = 0;
    if (!*line) return;
    if (!strcmp(line, "help")) {
        out("命令: uname | dmesg | dt | ls <dir> | cat <file> | drm | udc | tty | uptime | reboot | help\n");
    } else if (!strcmp(line, "uname")) {
        struct utsname u; if (uname(&u) == 0) outf("%s %s %s %s\n", u.sysname, u.release, u.version, u.machine);
    } else if (!strcmp(line, "dmesg")) {
        rd_print("/dev/kmsg", 400000);
    } else if (!strcmp(line, "dt")) {
        rd_print("/sys/firmware/devicetree/base/model", 512);
        rd_print("/sys/firmware/devicetree/base/compatible", 512);
    } else if (!strcmp(line, "drm")) {
        DIR *d = opendir("/sys/class/drm");
        if (!d) { out("(无 /sys/class/drm)\n"); return; }
        struct dirent *e; char p[300];
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            outf("== %s\n", e->d_name);
            snprintf(p, sizeof p, "/sys/class/drm/%s/status", e->d_name); rd_print(p, 256);
            snprintf(p, sizeof p, "/sys/class/drm/%s/modes", e->d_name); rd_print(p, 512);
        }
        closedir(d);
    } else if (!strcmp(line, "udc")) {
        DIR *d = opendir("/sys/class/udc");
        if (!d) { out("(无)\n"); return; }
        struct dirent *e; while ((e = readdir(d))) { if (e->d_name[0] != '.') outf("  %s\n", e->d_name); } closedir(d);
    } else if (!strcmp(line, "tty")) {
        rd_print("/proc/tty/drivers", 4096);
    } else if (!strcmp(line, "uptime")) {
        rd_print("/proc/uptime", 128);
    } else if (!strcmp(line, "reboot")) {
        out("reboot\n"); sync(); reboot(0x4321fedc);
    } else if (!strncmp(line, "ls", 2)) {
        char *dir = line + 2; while (*dir == ' ') dir++;
        if (!*dir) dir = "/";
        DIR *d = opendir(dir);
        if (!d) { outf("ls: %s: %s\n", dir, strerror(errno)); return; }
        struct dirent *e; while ((e = readdir(d))) { outf("  %s\n", e->d_name); } closedir(d);
    } else if (!strncmp(line, "cat ", 4)) {
        rd_print(line + 4, 65536);
    } else {
        outf("未知命令: %s（help 看列表）\n", line);
    }
}

int main(void) {
    setup_mounts();
    out("[probe-v3] init 起来了，组 gadget…\n");
    int gok = setup_gadget();
    wait_tty(20);
    if (g_out < 0) {
        int k = open("/dev/kmsg", O_WRONLY);
        if (k >= 0) { const char *m = "probe-v3: no ttyGS0, gadget failed\n"; ssize_t r = write(k, m, strlen(m)); (void)r; close(k); }
    } else {
        outf("[probe-v3] gadget=%s, 有控制台了\n", gok == 0 ? "ok" : "失败");
        dump_env();
        out("输入 help 回车看命令；900 秒后自动重启。\n> ");
        rd_print("/dev/kmsg", 200000);
    }

    int kmsg = open("/dev/kmsg", O_RDONLY | O_NONBLOCK);
    char buf[4096];
    time_t t0 = time(NULL);
    char line[512]; int lp = 0;
    while (time(NULL) - t0 < 900) {
        fd_set rf; FD_ZERO(&rf);
        int maxfd = 0;
        if (kmsg >= 0) { FD_SET(kmsg, &rf); if (kmsg > maxfd) maxfd = kmsg; }
        if (g_out >= 0) { FD_SET(g_out, &rf); if (g_out > maxfd) maxfd = g_out; }
        struct timeval tv = { 1, 0 };
        int r = select(maxfd + 1, &rf, NULL, NULL, &tv);
        if (r > 0) {
            if (kmsg >= 0 && FD_ISSET(kmsg, &rf)) {
                ssize_t n;
                while ((n = read(kmsg, buf, sizeof buf - 1)) > 0) {
                    if (g_out < 0) continue;
                    char *semi = memchr(buf, ';', (size_t)n);
                    if (semi) { size_t off = (size_t)(semi - buf) + 1; ssize_t w = write(g_out, buf + off, (size_t)n - off); (void)w; }
                    else { ssize_t w = write(g_out, buf, (size_t)n); (void)w; }
                }
            }
            if (g_out >= 0 && FD_ISSET(g_out, &rf)) {
                ssize_t n = read(g_out, buf, sizeof buf - 1);
                if (n > 0) {
                    for (ssize_t i = 0; i < n; i++) {
                        char c = buf[i];
                        if (c == '\n' || c == '\r') {
                            line[lp] = 0;
                            if (lp) { do_cmd(line); lp = 0; out("> "); }
                        } else if (lp < (int)sizeof line - 1) {
                            line[lp++] = c;
                        }
                    }
                }
            }
        }
    }
    out("\n[probe-v3] 900 秒到，主动退出让内核 panic 重启\n");
    sync();
    return 0;
}
