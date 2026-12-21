/* probe-v9.c —— C 线观测 init（mainline 6.6 用）
 * v7 只给了 4 个特征位，C9 解出 code=8（dwc3 报 failed to）但不知道是哪条。
 * v9 在 v8 基础上把 "failed to get" 拆到具体来源（30-38），延时 = 60 + 20*code：
 *
 *   0  /dev/kmsg 读不到
 *   1  wrapper a600000.ssusb 设备不存在
 *   2  wrapper 存在但未绑定驱动
 *   3  dwc3 子设备不存在
 *   8  dwc3 "failed to initialize core" + (-110 / timed out)   ← 核心 soft-reset 超时
 *   9  dwc3 "failed to initialize core" 其它 errno
 *  10  dwc3 "failed to setup/set up core"
 *  11  dwc3 reset 相关 fail/timeout
 *  12  dwc3 "failed to get ..."（v9 起细分：30 extcon / 31 clocks / 32 resets /
 *      33 memory resource / 34 platform device / 35 icc path / 36 interconnect /
 *      37 phy / 38 clk；都不匹配才回到 12）
 *  13  dwc3 phy 相关 fail / init 失败
 *  14  dwc3 clk/clock 相关 fail
 *  15  dwc3 "failed to enable ..."
 *  16  dwc3 "failed to allocate" / no memory
 *  17  dwc3 "failed to register/add/..."
 *  18  dwc3 "no usable event buffer"
 *  19  dwc3 "deferred"
 *  20  dwc3 有输出但没 failed to（core 起来了，卡在后面）
 *  21  kmsg 里完全没 dwc3
 *  22  ssusb/wrapper 相关 failed
 *  23  gadget 相关 fail/error
 *  24  udc 相关 fail/error
 *  25  ttygs 相关 fail/error
 *  26  出现 xhci（被当成 HOST 走了 host 分支）
 *  27  vbus 相关输出
 *  28  role/otg 相关输出
 *  29  兜底（有 kmsg 但都没命中）
 *  4/5/6/7 = 结构码（无 UDC / 无 ttyGS0 / 全好）
 *
 * 目标：只要上机就说话。不依赖 DRM、不依赖 OH 用户态、不依赖 /data。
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
#include <ctype.h>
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

/* ---- kmsg 抓取与关键词判定 ---- */
static char *kbuf;
static size_t klen;

static int read_kmsg_all(void)
{
	int fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK);
	if (fd < 0) return -1;
	kbuf = malloc(500000);
	if (!kbuf) { close(fd); return -1; }
	klen = 0;
	for (;;) {
		if (klen > 480000) break;
		ssize_t n = read(fd, kbuf + klen, 480000 - klen);
		if (n <= 0) break;
		klen += (size_t)n;
	}
	close(fd);
	kbuf[klen] = 0;
	for (size_t i = 0; i < klen; i++) kbuf[i] = (char)tolower((unsigned char)kbuf[i]);
	return (int)klen;
}

static int has(const char *pat) { return (klen && strstr(kbuf, pat)) ? 1 : 0; }

/* 见文件头注释的表 */
static int stage_code(void)
{
	if (access("/sys/bus/platform/devices/a600000.ssusb", F_OK)) return 0;
	if (access("/sys/bus/platform/devices/a600000.ssusb/driver", F_OK)) return 1;
	if (access("/sys/bus/platform/devices/a600000.dwc3", F_OK)) return 2;
	if (access("/sys/bus/platform/devices/a600000.dwc3/driver", F_OK)) return 3;
	{
		DIR *d = opendir("/sys/class/udc");
		int any = 0;
		if (d) {
			struct dirent *e;
			while ((e = readdir(d))) if (e->d_name[0] != '.') { any = 1; break; }
			closedir(d);
		}
		if (!any) return 4;
	}
	if (access("/dev/ttyGS0", F_OK)) return 6;
	return 7;
}

/* 返回最终要用的 code（见文件头） */
static int has2(const char *a, const char *b)
{ return (klen && strstr(kbuf, a) && strstr(kbuf, b)) ? 1 : 0; }

static int decide_code(void)
{
	int s = stage_code();
	int c;

	putf("[c-init] 结构码 s=%d\n", s);
	if (klen == 0) return 0;

	/* 交给 内核消息 判断（信息量最大），先排最可疑的 */
	if (has2("dwc3", "initialize core")) {
		if (has("-110") || has("timed out") || has("timeout")) c = 8; else c = 9;
		putf("[c-init] 命中 initialize core -> %d\n", c); return c; }
	if (has2("dwc3", "setup core") || has2("dwc3", "set up core")) return 10;
	if (has2("dwc3", "reset") && (has("failed") || has("timeout") || has("timed out"))) return 11;
	if (has2("dwc3", "failed to get")) {
		/* v9: 拆来源，避免 12 这一个码含糊 */
		if (has("extcon")) return 30;
		if (has("clocks")) return 31;
		if (has("resets")) return 32;
		if (has("memory resource")) return 33;
		if (has("platform device")) return 34;
		if (has("usb-ddr") || has("apps-usb")) return 35;
		if (has("interconnect")) return 36;
		if (has("phy")) return 37;
		if (has("clk")) return 38;
		return 12;
	}
	if (has2("dwc3", "phy") && (has("failed") || has("fail") || has("init"))) return 13;
	if (has2("dwc3", "clk") || has2("dwc3", "clock")) { if (has("fail") || has("error") || has("not found")) return 14; }
	if (has2("dwc3", "failed to enable")) return 15;
	if (has2("dwc3", "failed to allocate") || has2("dwc3", "no memory")) return 16;
	if (has2("dwc3", "failed to register") || has2("dwc3", "failed to add")) return 17;
	if (has2("dwc3", "no usable event buffer")) return 18;
	if (has2("dwc3", "deferred")) return 19;
	if (has2("dwc3", "failed to")) return 20;

	if (has("ssusb") && (has("failed") || has("error"))) return 22;
	if (has("gadget") && (has("failed") || has("error"))) return 23;
	if (has("udc") && (has("failed") || has("error"))) return 24;
	if (has("ttygs") && (has("failed") || has("error"))) return 25;
	if (has("xhci")) return 26;
	if (has("vbus")) return 27;
	if (has("otg")) return 28;
	if (has("dwc3")) return 21;

	if (s == 7) return 7;
	if (s >= 5) return 5;
	if (s == 4) return 4;
	return 29;
}

static void kmsg(const char *fmt, ...)
{
	char b[512]; va_list ap; va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
	int fd = open("/dev/kmsg", O_WRONLY);
	if (fd >= 0) { if (write(fd, b, strlen(b)) < 0) {} close(fd); }
}

int main(void)
{
	int i;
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

	put("\n\n[c-init] C 线启动：mainline 内核 + A 线观测装备（v9 来源细分编码）\n");
	putf("[c-init] pid=%d\n", getpid());

	int gret = gadget_setup();

	for (i = 0; i < 60 && gs < 0; i++) {
		gs = open("/dev/ttyGS0", O_RDWR | O_NOCTTY | O_NONBLOCK);
		if (gs < 0) usleep(200000);
	}
	putf("[c-init] ttyGS0 = %d（gadget_setup 返回 %d）\n", gs, gret);
	if (gs < 0) put("[c-init] 串口没起来，走时间编码通道\n");
	sleep(6);

	put("[c-init] ==== 串口就绪，开始输出 ====\n");
	print_facts();

	int rn = read_kmsg_all();
	put("[c-init] ==== 内核日志回放 ====\n");
	if (rn > 0) {
		put(kbuf);
		putf("\n[c-init] ==== 回放结束 %d 字节 ====\n", rn);
	} else {
		putf("[c-init] /dev/kmsg 读不到（rn=%d）\n", rn);
	}

	if (gs < 0) {
		int code = decide_code();
		int delay = (code == 0) ? 20 : (60 + code * 20);
		putf("[c-init] 串口不通，code=%d 延时=%d 秒\n", code, delay);
		kmsg("c-init: v9 code=%d delay=%d\n", code, delay);
		sleep(delay);
		put("[c-init] 编码等待结束，重启\n");
		reboot(LINUX_REBOOT_CMD_RESTART2);
		return 0;
	}

	put("[c-init] b=回bootloader p=关机，其余忽略；开始心跳（有串口时 300s 后自行重启）\n");
	for (i = 1; i <= 60; i++) {
		putf("[c-init] 心跳 #%d\n", i);
		struct pollfd pf = { gs, POLLIN, 0 };
		if (poll(&pf, 1, 5000) > 0) {
			char c; if (read(gs, &c, 1) == 1) {
				if (c == 'b') reboot(LINUX_REBOOT_CMD_RESTART2);
				if (c == 'p') reboot(LINUX_REBOOT_CMD_POWER_OFF);
			}
		}
	}
	put("[c-init] 心跳结束，重启\n");
	reboot(LINUX_REBOOT_CMD_RESTART2);
	return 0;
}
