// probe-v5: M1c 探针
// 目标：在没有可用 UART / 没有 USB gadget 的情况下，仍然把内核日志与真实设备树送出来。
// 手法：init 直接找 userdata 分区（f2fs/ext4）→ 挂载 → dump 写到 /local/tmp/munch-probe.txt
//       → 卸载 → 重启回 Android → 主机侧 adb pull 读文件（不依赖串口、不依赖 gadget、不写分区表）
// 附带：仍尝试 configfs CDC-ACM 控制台；任何路径 180 秒内必自杀重启，不挂死。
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
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/utsname.h>
#include <sys/select.h>
#include <time.h>

static int OUT = -1;
static int TTY = -1;
static const char *TTYDEV = "/dev/ttyGS0";

static void wout(const char *s, size_t n) {
    if (OUT < 0) return;
    const char *p = s;
    while (n) { ssize_t w = write(OUT, p, n); if (w <= 0) return; p += w; n -= (size_t)w; }
}
static void out(const char *s) { wout(s, strlen(s)); }
static void outf(const char *f, ...) {
    char b[4096]; va_list ap; va_start(ap, f); vsnprintf(b, sizeof b, f, ap); va_end(ap); out(b);
}
static int wr(const char *p, const char *v) {
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    ssize_t n = write(fd, v, strlen(v)); close(fd);
    return n == (ssize_t)strlen(v) ? 0 : -1;
}
static int dump_file(const char *p, long max) {
    int fd = open(p, O_RDONLY);
    if (fd < 0) { outf("  !! %s : %s\n", p, strerror(errno)); return -1; }
    char b[2048]; long t = 0; ssize_t n;
    while ((n = read(fd, b, sizeof b)) > 0 && t < max) { wout(b, (size_t)n); t += n; }
    close(fd); if (t && b[0] != '\n') out("\n");
    return (int)t;
}
static int dump_hex(const char *p, long max) {
    int fd = open(p, O_RDONLY);
    if (fd < 0) { outf("  !! %s : %s\n", p, strerror(errno)); return -1; }
    unsigned char b[1024]; long t = 0; ssize_t n; char line[3 * 1024 + 8];
    while ((n = read(fd, b, sizeof b)) > 0 && t < max) {
        int o = 0;
        for (ssize_t i = 0; i < n; i++) o += snprintf(line + o, sizeof line - o, "%02x", b[i]);
        o += snprintf(line + o, sizeof line - o, "\n");
        wout(line, (size_t)o); t += n;
    }
    close(fd);
    return (int)t;
}
static int dir_count(const char *p) { DIR *d = opendir(p); if (!d) return -1; int c = 0; struct dirent *e; while ((e = readdir(d))) if (e->d_name[0] != '.') c++; closedir(d); return c; }

static void mounts(void) {
    mkdir("/proc", 0755); mkdir("/sys", 0755); mkdir("/dev", 0755); mkdir("/mnt", 0755);
    if (access("/proc/cmdline", F_OK)) mount("proc", "/proc", "proc", 0, NULL);
    if (access("/sys/kernel", F_OK)) mount("sysfs", "/sys", "sysfs", 0, NULL);
    if (access("/dev/kmsg", F_OK)) mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
    mkdir("/sys/kernel/debug", 0755);
    mount("debugfs", "/sys/kernel/debug", "debugfs", 0, NULL);
}

// 从 /sys/class/block/*/uevent 里按 PARTNAME 找分区，返回 /dev/<name>
static int find_part(const char *want, char *devpath, size_t sz) {
    DIR *d = opendir("/sys/class/block");
    if (!d) return -1;
    struct dirent *e; int found = -1;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char u[256]; snprintf(u, sizeof u, "/sys/class/block/%s/uevent", e->d_name);
        FILE *f = fopen(u, "r");
        if (!f) continue;
        char part[128] = "", name[128] = ""; int maj = -1, min = -1; char line[256];
        while (fgets(line, sizeof line, f)) {
            char *nl = strchr(line, '\n'); if (nl) *nl = 0;
            if (!strncmp(line, "PARTNAME=", 9)) snprintf(part, sizeof part, "%s", line + 9);
            else if (!strncmp(line, "DEVNAME=", 8)) snprintf(name, sizeof name, "%s", line + 8);
            else if (!strncmp(line, "MAJOR=", 6)) maj = atoi(line + 6);
            else if (!strncmp(line, "MINOR=", 6)) min = atoi(line + 6);
        }
        fclose(f);
        if (part[0] && name[0] && maj >= 0 && min >= 0 && !strcmp(part, want)) {
            snprintf(devpath, sz, "/dev/%s", name);
            mknod(devpath, S_IFBLK | 0600, makedev(maj, min));
            found = 0;
            break;
        }
    }
    closedir(d);
    return found;
}

static int dump_dt_node(const char *path, int depth) {
    if (depth > 60) return 0;
    DIR *d = opendir(path);
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char full[1024];
        snprintf(full, sizeof full, "%s/%s", path, e->d_name);
        struct stat st;
        if (lstat(full, &st)) continue;
        const char *shortp = full + strlen("/sys/firmware/devicetree/base");
        if (S_ISDIR(st.st_mode)) {
            outf("\nNODE %s\n", shortp);
            dump_dt_node(full, depth + 1);
        } else {
            outf("PROP %s = ", shortp);
            dump_hex(full, 8192);
        }
    }
    closedir(d);
    return 0;
}

static int gadget(void) {
    const char *g = "/sys/kernel/config/usb_gadget/g1"; char p[256];
    mkdir("/sys/kernel/config", 0755);
    if (mount("configfs", "/sys/kernel/config", "configfs", 0, NULL) && access("/sys/kernel/config/usb_gadget", F_OK)) return 1;
    if (dir_count("/sys/class/udc") <= 0) return 2;
    mkdir(g, 0755);
    mkdir("/sys/kernel/config/usb_gadget/g1/strings/0x409", 0755);
#define W(s, v) do { snprintf(p, sizeof p, "%s/%s", g, s); wr(p, v); } while (0)
    W("idVendor", "0x1d6b"); W("idProduct", "0x0104"); W("bcdDevice", "0x0100"); W("bcdUSB", "0x0200");
    W("bDeviceClass", "0x02"); W("bDeviceSubClass", "0x00"); W("bDeviceProtocol", "0x00");
    W("strings/0x409/serialnumber", "munch-v5");
    W("strings/0x409/manufacturer", "munch-mainline");
    W("strings/0x409/product", "munch-probe-console");
    mkdir("/sys/kernel/config/usb_gadget/g1/configs/c.1", 0755);
    mkdir("/sys/kernel/config/usb_gadget/g1/configs/c.1/strings/0x409", 0755);
    W("configs/c.1/strings/0x409/configuration", "cdc-acm"); W("configs/c.1/MaxPower", "500");
    if (mkdir("/sys/kernel/config/usb_gadget/g1/functions/acm.gs0", 0755) && errno != EEXIST) return 3;
    if (symlink("/sys/kernel/config/usb_gadget/g1/functions/acm.gs0", "/sys/kernel/config/usb_gadget/g1/configs/c.1/acm.gs0") && errno != EEXIST) return 4;
    DIR *d = opendir("/sys/class/udc"); if (!d) return 2;
    struct dirent *e; char udc[128] = "";
    while ((e = readdir(d))) { if (e->d_name[0] == '.') continue; snprintf(udc, sizeof udc, "%s", e->d_name); break; }
    closedir(d);
    if (!udc[0]) return 2;
    W("UDC", udc);
    return 0;
}

static void finish(int secs) {
    sleep((unsigned)secs);
    if (TTY >= 0) out("\nprobe-v5: bye\n");
    sync();
    syscall(SYS_reboot, 0xfee1dead, 672274793, 0x01234567, NULL);
    reboot(RB_AUTOBOOT);
    for (;;) sleep(1);
}

int main(void) {
    mounts();
    int grc = gadget();
    for (int i = 0; i < 32; i++) { TTY = open(TTYDEV, O_RDWR | O_NOCTTY); if (TTY >= 0) break; usleep(250000); }

    char dev[128] = "";
    int mounted = 0;
    const char *fstypes[2] = { "f2fs", "ext4" };
    if (find_part("userdata", dev, sizeof dev) == 0) {
        for (int i = 0; i < 2 && !mounted; i++) {
            mkdir("/mnt", 0755);
            if (mount(dev, "/mnt", fstypes[i], 0, NULL) == 0) { mounted = 1; break; }
        }
    }

    char dump[256] = "";
    if (mounted) {
        mkdir("/mnt/local", 0755); mkdir("/mnt/local/tmp", 0771);
        snprintf(dump, sizeof dump, "/mnt/local/tmp/munch-probe.txt");
        OUT = open(dump, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (OUT >= 0) chmod(dump, 0644);
    }
    if (OUT < 0 && TTY >= 0) OUT = TTY;

    if (OUT >= 0) {
        out("==== munch probe v5 ====\n");
        outf("gadget_rc=%d tty=%d userdata_mounted=%d dev=%s\n", grc, TTY, mounted, dev);
        out("--- /proc/cmdline ---\n"); dump_file("/proc/cmdline", 4096);
        out("--- uname ---\n");
        struct utsname u; if (!uname(&u)) outf("%s %s %s %s\n", u.sysname, u.release, u.version, u.machine);
        out("--- model/compatible ---\n");
        dump_file("/sys/firmware/devicetree/base/model", 512);
        dump_file("/sys/firmware/devicetree/base/compatible", 1024);
        out("--- devices_deferred ---\n"); dump_file("/sys/kernel/debug/devices_deferred", 8192);
        out("--- udc ---\n");
        { DIR *d = opendir("/sys/class/udc"); struct dirent *e;
          if (d) { int c = 0; while ((e = readdir(d))) if (e->d_name[0] != '.') { outf("  %s\n", e->d_name); c++; } closedir(d); if (!c) out("  (空)\n"); }
          else out("  (无 /sys/class/udc)\n"); }
        out("--- drm ---\n");
        { DIR *d = opendir("/sys/class/drm"); struct dirent *e;
          if (d) { while ((e = readdir(d))) if (e->d_name[0] != '.') outf("  %s\n", e->d_name); closedir(d); } else out("  (无)\n"); }
        out("--- tty ---\n");
        { DIR *d = opendir("/sys/class/tty"); struct dirent *e;
          if (d) { while ((e = readdir(d))) if (e->d_name[0] != '.') outf("  %s\n", e->d_name); closedir(d); } else out("  (无)\n"); }
        out("--- devicetree 全量 ---\n");
        dump_dt_node("/sys/firmware/devicetree/base", 0);
        out("\n--- raw fdt ---\n"); dump_hex("/sys/firmware/fdt", 200000);
        out("\n--- dmesg 全量 ---\n"); dump_file("/dev/kmsg", 800000);
        out("\n==== end ====\n");
        if (OUT != TTY) { fsync(OUT); close(OUT); }
        OUT = -1;
    }
    if (mounted) { sync(); umount("/mnt"); }

    if (TTY >= 0) {
        OUT = TTY;
        out("\n控制台已连上\n");
        int kfd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK);
        time_t t0 = time(NULL);
        while (time(NULL) - t0 < 180) {
            fd_set s; FD_ZERO(&s); FD_SET(TTY, &s); if (kfd >= 0) FD_SET(kfd, &s);
            struct timeval tv = { 1, 0 };
            int m = (TTY > kfd ? TTY : kfd) + 1;
            if (select(m, &s, NULL, NULL, &tv) > 0 && kfd >= 0 && FD_ISSET(kfd, &s)) {
                char b[4096]; ssize_t n;
                while ((n = read(kfd, b, sizeof b)) > 0) wout(b, (size_t)n);
            }
        }
    }
    finish(2);
    return 0;
}
