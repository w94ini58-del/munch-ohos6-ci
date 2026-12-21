/* c-init.c —— C 线观测 init（mainline 6.6 用）
 * 目标：只要上机就说话。不依赖 DRM、不依赖 OH 用户态、不依赖 /data。
 * 顺序：mount → gadget(configfs+acm) → 等 ttyGS0 → 打事实 → 回放 kmsg → 心跳
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <time.h>
#include <poll.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/reboot.h>
#include <sys/sysmacros.h>
#include <linux/reboot.h>

static int gs = -1;

static void put(const char *s)
{
	if (gs >= 0) { size_t n = strlen(s); if (write(gs, s, n) < 0) {} }
	if (write(1, s, strlen(s)) < 0) {}
}
static void putf(const char *fmt, ...)
{
	char b[2048]; va_list ap; va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap); va_end(ap); put(b);
}

static void mnt(const char *src, const char *tgt, const char *fs)
{
	mkdir(tgt, 0755);
	if (mount(src, tgt, fs, 0, NULL) && errno != EBUSY) {}
}

static void wr(const char *path, const char *val)
{
	int fd = open(path, O_WRONLY);
	if (fd < 0) { putf("[gadget] 写不开 %s: %s\n", path, strerror(errno)); return; }
	if (write(fd, val, strlen(val)) < 0) {}
	close(fd);
}

static void dump_dir(const char *p)
{
	DIR *d = opendir(p); struct dirent *e;
	if (!d) { putf("[facts] %s 不存在\n", p); return; }
	putf("[facts] %s: ", p);
	while ((e = readdir(d))) if (e->d_name[0] != '.') putf("%s ", e->d_name);
	put("\n"); closedir(d);
}

static void dump_file_head(const char *p, int max)
{
	int fd = open(p, O_RDONLY); char b[4096]; int n, tot = 0;
	if (fd < 0) { putf("[facts] %s 打不开: %s\n", p, strerror(errno)); return; }
	while ((n = read(fd, b, sizeof b - 1)) > 0 && tot < max) {
		b[n] = 0;
		for (int i = 0; i < n; i++) if (b[i] == '\n') b[i] = ' ';
		putf("[facts] %s: %s\n", p, b);
		tot += n;
	}
	close(fd);
}

/* ---------- gadget：照搬 A 线的 configfs 建链 ---------- */
static int gadget_setup(void)
{
#define G "/sys/kernel/config/usb_gadget/g1"
	char udc[128] = "";
	DIR *d; struct dirent *e;

	mnt("none", "/sys", "sysfs");
	mnt("none", "/sys/kernel/config", "configfs");
	if (access("/sys/kernel/config/usb_gadget", F_OK)) {
		put("[gadget] 没有 usb_gadget（USB_CONFIGFS 未开或 configfs 没挂上）\n");
		return -1;
	}
	mkdir(G, 0755);
	wr(G "/idVendor", "0x0483");
	wr(G "/idProduct", "0x5740");
	mkdir(G "/strings/0x409", 0755);
	wr(G "/strings/0x409/serialnumber", "munchc001");
	wr(G "/strings/0x409/manufacturer", "munch-c-line");
	wr(G "/strings/0x409/product", "munch 6.6 console");
	mkdir(G "/configs/c.1", 0755);
	mkdir(G "/configs/c.1/strings/0x409", 0755);
	wr(G "/configs/c.1/strings/0x409/configuration", "acm");
	wr(G "/configs/c.1/MaxPower", "500");
	if (mkdir(G "/functions/acm.GS0", 0755) && errno != EEXIST) {
		putf("[gadget] 建 acm.GS0 失败: %s\n", strerror(errno));
		return -1;
	}
	if (symlink(G "/functions/acm.GS0", G "/configs/c.1/acm.GS0") && errno != EEXIST) {}

	d = opendir("/sys/class/udc");
	if (d) {
		while ((e = readdir(d))) if (e->d_name[0] != '.') { snprintf(udc, sizeof udc, "%s", e->d_name); break; }
		closedir(d);
	}
	if (!udc[0]) { put("[gadget] /sys/class/udc 为空 —— dwc3 没注册 UDC\n"); return -1; }
	putf("[gadget] UDC = %s，开始绑定\n", udc);
	wr(G "/UDC", udc);
	return 0;
}

static void print_facts(void)
{
	put("\n########## C 线事实清单 ##########\n");
	dump_dir("/sys/class/udc");
	dump_dir("/sys/class/block");
	dump_dir("/sys/class/net");
	dump_dir("/sys/bus/platform/devices");
	dump_file_head("/proc/cmdline", 600);
	dump_file_head("/proc/version", 300);
	dump_file_head("/sys/firmware/devicetree/base/model", 200);
	put("########## 事实清单结束 ##########\n\n");
}

int main(void)
{
	int km, i;
	setvbuf(stdout, NULL, _IONBF, 0);
	mnt("none", "/proc", "proc");
	mnt("none", "/sys", "sysfs");
	mnt("none", "/dev", "devtmpfs");
	mkdir("/dev/pts", 0755);
	mnt("none", "/dev/pts", "devpts");
	if (access("/dev/ttyGS0", F_OK)) {
		mknod("/dev/ttyGS0", S_IFCHR | 0600, makedev(4, 64));
		mknod("/dev/kmsg", S_IFCHR | 0600, makedev(1, 11));
		mknod("/dev/console", S_IFCHR | 0600, makedev(5, 1));
	}

	put("\n\n[c-init] C 线启动：mainline 内核 + A 线观测装备\n");
	putf("[c-init] pid=%d uptime=%.0f 秒\n", getpid(), (double)time(NULL));

	int gret = gadget_setup();

	for (i = 0; i < 60 && gs < 0; i++) {
		gs = open("/dev/ttyGS0", O_RDWR | O_NOCTTY | O_NONBLOCK);
		if (gs < 0) usleep(200000);
	}
	putf("[c-init] ttyGS0 = %d（gadget_setup 返回 %d）\n", gs, gret);
	if (gs < 0) put("[c-init] 串口没起来，只能靠屏/延迟码，但仍会把事实写到 kmsg\n");
	sleep(6);

	put("[c-init] ==== 串口就绪，开始输出 ====\n");
	print_facts();

	km = open("/dev/kmsg", O_RDONLY | O_NONBLOCK);
	put("[c-init] ==== 内核日志回放 ====\n");
	if (km >= 0) {
		int n, tot = 0; char b[8192];
		while ((n = read(km, b, sizeof b - 1)) > 0) {
			b[n] = 0; put(b); tot += n;
			if (tot > 400000) { put("[c-init] (kmsg 截断 400KB)\n"); break; }
		}
		close(km);
		putf("[c-init] ==== 回放结束 %d 字节 ====\n", tot);
	} else {
		putf("[c-init] /dev/kmsg 打不开: %s\n", strerror(errno));
	}

	put("[c-init] b=回bootloader p=关机，其余忽略；开始心跳\n");
	for (i = 1; i <= 200; i++) {
		putf("[c-init] 心跳 #%d\n", i);
		if (gs >= 0) {
			struct pollfd pf = { gs, POLLIN, 0 };
			if (poll(&pf, 1, 3000) > 0) {
				char c; if (read(gs, &c, 1) == 1) {
					if (c == 'b') reboot(LINUX_REBOOT_CMD_RESTART2);
					if (c == 'p') reboot(LINUX_REBOOT_CMD_POWER_OFF);
				}
			}
		} else sleep(3);
	}
	put("[c-init] 心跳结束，重启\n");
	reboot(LINUX_REBOOT_CMD_RESTART2);
	return 0;
}
