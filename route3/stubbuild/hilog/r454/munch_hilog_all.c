/* r283 hilog tee stub v2 -- SAFE minimal vararg renderer.
 *
 * Goal: keep the r277 "do not touch a misaligned va_list" safety, but render the
 * OH common conversion specs so the real path / module name / error code /
 * exception text reaches stderr (r3_appspawn.log) instead of a bare %{public}s.
 *
 * Safety:
 *  - Every consumer uses the standard va_arg / va_copy mechanism to advance
 *    slots; no manual GP/stack arithmetic.
 *  - A `%s` pointer is NULL-checked before copy; the copy is bounded to 128B.
 *  - Unknown/unsupported conversion specifier consumes NO va_arg, so the list
 *    cannot desync; a '?' placeholder is emitted.
 *  - Braces `{public}`/`{private}`, width/precision digits and dots are skipped.
 *
 * Intercepted entry points keep the exact mangled names from the map:
 *  A. C++ OHOS::HiviewDFX::HiLog::{Info,Warn,Debug,Error,Fatal}(label, fmt, ...)
 *  B. inner writers whose last param is a std::va_list:
 *       HiLogPrintArgsInner, HiLogPrintNoDictArgs, HiLogPrintDictArgs
 *  C. plain-C HiLogPrintDictNew(type, level, domain, tag, fmtIdA, fmtIdB, fmt, ...)
 *
 * Returns 0 (success) so callers proceed as if logging worked. No hilog
 * socket, no HilogMsg built.
 */

#include <stdarg.h>
#include <stddef.h>

extern int write(int fd, const void *buf, unsigned int len);
extern int open(const char *path, int flags, ...);
extern int close(int fd);
extern int read(int fd, void *buf, unsigned int len);
extern int getpid(void);

/* r307: 宿主进程（sceneboard）独立日志通道 v2。
 * 修正 r305 三个缺陷：
 *   1) out_dual 自递归 -> 先 write(2,...) 再分流文件；
 *   2) fork 后继承的 "非宿主" 缓存使宿主永远判 0 -> 改为按 pid 失效缓存；
 *   3) 宿主 fd2 是 /dev/null（appspawn 重定向）-> 宿主一律另走独立文件
 *      /data/local/tmp/r3_host.log（init 侧 = /ohos/data/local/tmp/r3_host.log，
 *      已预建 0666），HTTP /raw/host 可收割。写量封顶 16MB 防刷爆（r476 从 4MB 提升，原上限在 SceneBoard RdbStoreHelper 循环处截断）。 */
extern int socket(int domain, int type, int protocol);
extern int connect(int fd, const void *addr, unsigned int len);

/* r309: 宿主日志网络桥。宿主在 appspawn 沙箱私有 mount ns 里看不到 init 的
 * /ohos/data/local/tmp，文件通道盲。改为把宿主行经 TCP 127.0.0.1:8080
 * 以 GET /hlog?<hex> 回传 init，由 init 追加进 r3_host.log。 */
static int g_net_on = -1;
static unsigned g_net_bytes = 0;
static int net_send(const char *buf, unsigned n) {
    if (g_net_on == 0 || g_net_bytes > 240000u) return 0;
    if (n > 190u) n = 190u;
    int fd = socket(2, 1, 0);
    if (fd < 0) { g_net_on = 0; return 0; }
    struct { unsigned short fam; unsigned short port; unsigned int addr; unsigned char z[8]; } sa;
    sa.fam = 2; sa.port = (unsigned short)((8080 >> 8) | ((8080 & 0xff) << 8));
    sa.addr = 0x0100007fu; for (int i = 0; i < 8; i++) sa.z[i] = 0;
    if (connect(fd, &sa, 16) < 0) { close(fd); g_net_on = 0; return 0; }
    g_net_on = 1;
    static const char hx[] = "0123456789abcdef";
    static const char pre[] = "GET /hlog?";
    static const char suf[] = " HTTP/1.0\r\nHost: x\r\n\r\n";
    char req[520]; int k = 0;
    for (unsigned i = 0; pre[i]; i++) req[k++] = pre[i];
    for (unsigned i = 0; i < n; i++) { unsigned char c = (unsigned char)buf[i]; req[k++] = hx[c >> 4]; req[k++] = hx[c & 15]; }
    for (unsigned i = 0; suf[i]; i++) req[k++] = suf[i];
    if (write(fd, req, (unsigned)k) > 0) g_net_bytes += n;
    close(fd);
    return 1;
}

static int g_host_fd = -1;
static int g_host_pid = -1;
static int g_is_host = 0;
static unsigned g_host_recheck = 0;
static unsigned g_host_written = 0;

static int host_read_cmdline(char *out, int cap) {
    int f = open("/proc/self/cmdline", 0);
    if (f < 0) return 0;
    int r = read(f, out, (unsigned)cap - 1);
    close(f);
    if (r <= 0) return 0;
    out[r] = 0;
    return r;
}

static void putnum(char *b, int *n, long v) {
    char d[16]; int k = 0;
    if (v == 0) d[k++] = '0';
    while (v > 0) { d[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) b[(*n)++] = d[--k];
}

/* r323: 某些 app 子进程在私有 pid/mount ns 里 /proc/self/cmdline 不可读，补 comm 兜底 */
static int host_read_comm(char *out, int cap) {
    int f = open("/proc/self/comm", 0);
    if (f < 0) return 0;
    int r = read(f, out, (unsigned)cap - 1);
    close(f);
    if (r <= 0) return 0;
    out[r] = 0;
    return r;
}

static int host_is(void) {
    int pid = getpid();
    if (g_host_pid == pid && g_is_host) return 1;
    if (g_host_pid == pid) {
        /* r332: 与 trace 同源缺陷：fork 子进程早期 comm=appspawn 时被永久缓存为非宿主，
         * 改名 ohos.sceneboard 后再也不重查。未命中时每 32 次重查，命中后锁存。 */
        if ((g_host_recheck++ & 31u) != 0u) return 0;
    } else {
        g_host_pid = pid;
        g_host_fd = -1;
        g_host_written = 0;
        g_is_host = 0;
        g_host_recheck = 0;
    }
    char cmd[128];
    if (host_read_cmdline(cmd, sizeof(cmd)) > 0) {
        static const char *kw[] = {"sceneboard", "slassistant", "Launcher", 0};
        for (int i = 0; kw[i] && !g_is_host; i++) {
            for (const char *q = cmd; *q; q++) {
                int k = 0; while (kw[i][k] && q[k] == kw[i][k]) k++;
                if (kw[i][k] == 0) { g_is_host = 1; break; }
            }
        }
    }
    if (!g_is_host) {
        char comm[64];
        if (host_read_comm(comm, sizeof(comm)) > 0) {
            static const char *kw[] = {"sceneboard", "slassistant", "Launcher", 0};
            for (int i = 0; kw[i] && !g_is_host; i++) {
                for (const char *q = comm; *q; q++) {
                    int k = 0; while (kw[i][k] && q[k] == kw[i][k]) k++;
                    if (kw[i][k] == 0) { g_is_host = 1; break; }
                }
            }
        }
    }
    if (g_is_host) {
        /* r323: /dev 在 app 沙箱中按 bind,rec 挂载且 r3_host.log 0666，是宿主日志最稳通道 */
        int fd = open("/dev/r3_host.log", 0x441, 0666);
        g_host_fd = fd;
        char h[200]; int n = 0, i;
        if (fd >= 0) {
            const char *t = "[HOSTLOG-START] pid=";
            for (i = 0; t[i]; i++) h[n++] = t[i];
            putnum(h, &n, pid);
            const char *t2 = " cmd=";
            for (i = 0; t2[i]; i++) h[n++] = t2[i];
            for (i = 0; cmd[i] && n < 190; i++) h[n++] = (cmd[i] == 0) ? ' ' : cmd[i];
            h[n++] = '\n';
            if (write(fd, h, n) > 0) g_host_written += (unsigned)n;
        } else {
            net_send(h, (unsigned)n);
        }
        /* r309: 无论文件 fd 成败，都经网络桥报一声（含 fd 结果） */
        {
            char hb[160]; int hn = 0, j;
            const char *t = "[HOSTNET] pid=";
            for (j = 0; t[j]; j++) hb[hn++] = t[j];
            putnum(hb, &hn, pid);
            const char *t2 = " filefd=";
            for (j = 0; t2[j]; j++) hb[hn++] = t2[j];
            putnum(hb, &hn, (long)fd);
            hb[hn++] = '\n';
            net_send(hb, (unsigned)hn);
        }
    }
    return g_is_host;
}

/* r311: 装载即自检：宿主进程一加载本桩就尝试网络桥 + /dev/r3_host.log，
 * 不再依赖是否有 HiLog 调用，用来判定通道本身通不通。 */
__attribute__((constructor)) static void munch_host_bootprobe(void) {
    if (!host_is()) return;
    int dfd = open("/dev/r3_host.log", 0x441, 0666);
    char hb[160]; int hn = 0, j;
    const char *t = "[BOOTNET] pid=";
    for (j = 0; t[j]; j++) hb[hn++] = t[j];
    putnum(hb, &hn, getpid());
    const char *t2 = " devfd=";
    for (j = 0; t2[j]; j++) hb[hn++] = t2[j];
    putnum(hb, &hn, (long)dfd);
    hb[hn++] = '\n';
    if (dfd >= 0) { if (write(dfd, hb, hn) < 0) {} close(dfd); }
    net_send(hb, (unsigned)hn);
}

/* 双写：fd2 保持原有流；宿主另写独立文件。不改变返回值与行为。 */
static int g_all_fd = -1;
static unsigned g_all_written = 0;
static int g_svc_cap = -1;
static int g_svc_cap_pid = -1;

/* r466: foundation/sa_main emits far more than 8MB; the old per-process cap cut off
 * late AMS/SceneBoard logs. Raise cap for foundation only, keep others at 8MB. */
static unsigned svc_cap(void) {
    int pid = getpid();
    if (g_svc_cap_pid != pid) {
        g_svc_cap_pid = pid; g_svc_cap = 0;
        char cmd[128];
        if (host_read_cmdline(cmd, sizeof(cmd)) > 0) {
            static const char *kw[] = {"foundation", "abilityms", "foundation.json", 0};
            for (int i = 0; kw[i] && !g_svc_cap; i++) {
                for (const char *q = cmd; *q; q++) {
                    int k = 0; while (kw[i][k] && q[k] == kw[i][k]) k++;
                    if (kw[i][k] == 0) { g_svc_cap = 1; break; }
                }
            }
        }
    }
    return g_svc_cap ? 67108864u : 8388608u;
}

static void out_dual(const char *buf, unsigned n) {
    write(2, buf, n);
    /* r454: every process (incl. donor init children: hdf_devmgr/foundation/render_service/...) 
     * tees its hilog lines into /data/local/tmp/r3_svc.log (pre-created 0666 by host init),
     * capped 8MB per process (64MB for foundation, r466). */
    if (g_all_written < svc_cap()) {
        if (g_all_fd < 0) {
            g_all_fd = open("/data/local/tmp/r3_svc.log", 0x441, 0666);
        }
        if (g_all_fd >= 0) {
            int w = write(g_all_fd, buf, n);
            if (w > 0) g_all_written += (unsigned)w;
        }
    }
    if (host_is()) {
        if (g_host_fd < 0 && g_host_written < 16777216u) {
            int fd = open("/dev/r3_host.log", 0x441, 0666);
            if (fd >= 0) g_host_fd = fd;
        }
        if (g_host_fd >= 0 && g_host_written < 16777216u) {
            int w = write(g_host_fd, buf, n);
            if (w > 0) g_host_written += (unsigned)w;
        } else if (g_host_fd < 0) {
            net_send(buf, n);   /* 文件不可用则逐行走网络桥（init 追加到 /ohos/dev/r3_host.log） */
        }
    }
}

struct hlabel { int logType; unsigned int domain; const char *tag; };

static void hex8(unsigned int v, char out[8]) {
    static const char h[] = "0123456789abcdef";
    int i;
    for (i = 7; i >= 0; i--) { out[i] = h[v & 0xf]; v >>= 4; }
}

static int put_uint(char *buf, int n, int cap, unsigned long long v) {
    char dg[24]; int k = 0;
    if (v == 0) { dg[k++] = '0'; }
    while (v) { dg[k++] = '0' + (v % 10); v /= 10; }
    while (k && n < cap) buf[n++] = dg[--k];
    return n;
}

static int put_hex(char *buf, int n, int cap, void *p) {
    unsigned long long v = (unsigned long long)p;
    static const char hx[] = "0123456789abcdef";
    char dg[20]; int k = 0;
    if (v == 0) { buf[n++] = '0'; return n; }
    while (v) { dg[k++] = hx[v & 0xf]; v >>= 4; }
    while (k && n < cap) buf[n++] = dg[--k];
    return n;
}

static int copy_str(char *buf, int n, int cap, const char *s, int maxcp) {
    int i = 0;
    if (!s) { if (n < cap) buf[n++] = '-'; return n; }
    for (i = 0; s[i] && i < maxcp && n < cap - 1; i++) buf[n++] = s[i];
    return n;
}

static int put_fixed2(char *buf, int n, int cap, double d) {
    if (d != d) return copy_str(buf, n, cap, "nan", 4);
    if (d < 0) { if (n < cap) buf[n++] = '-'; d = -d; }
    if (d > 1000000000.0) d = 1000000000.0;
    unsigned long long ip = (unsigned long long)d;
    n = put_uint(buf, n, cap, ip);
    double fr = d - (double)ip;
    int f = (int)(fr * 100.0 + 0.5);
    if (f > 99) f = 99;
    if (n < cap) buf[n++] = '.';
    if (n < cap) buf[n++] = (char)('0' + (f / 10));
    if (n < cap) buf[n++] = (char)('0' + (f % 10));
    return n;
}

/* Render fmt into msg; returns message length. ap is advanced by consumed specs. */
static int render_msg(char *msg, int cap, const char *fmt, va_list ap) {
    int n = 0, i = 0;
    if (!fmt) return 0;
    while (fmt[i]) {
        if (fmt[i] != '%') {
            if (n < cap - 1) msg[n++] = fmt[i];
            i++;
            continue;
        }
        i++; /* skip '%' */
        if (fmt[i] == '{') { while (fmt[i] && fmt[i] != '}') i++; i++; }
        while (fmt[i] && (fmt[i] == '.' || fmt[i] == '*' ||
                          (fmt[i] >= '0' && fmt[i] <= '9'))) i++;
        int ll = 0;
        while (fmt[i] == 'l' || fmt[i] == 'z' || fmt[i] == 'h' ||
               fmt[i] == 'j' || fmt[i] == 't') { if (fmt[i] == 'l') ll++; i++; }
        char c = fmt[i];
        if (!c) break;
        switch (c) {
            case 's': {
                const char *p = va_arg(ap, const char *);
                n = copy_str(msg, n, cap, p, 128);
                break;
            }
            case 'd': case 'i': {
                long long v;
                if (ll) v = va_arg(ap, long long); else v = va_arg(ap, int);
                if (v < 0) { if (n < cap) msg[n++] = '-'; v = -v; }
                n = put_uint(msg, n, cap, (unsigned long long)v);
                break;
            }
            case 'u': {
                unsigned long long v;
                if (ll) v = va_arg(ap, unsigned long long); else v = va_arg(ap, unsigned);
                n = put_uint(msg, n, cap, v);
                break;
            }
            case 'x': case 'X': {
                unsigned v = va_arg(ap, unsigned);
                n = put_hex(msg, n, cap, (void *)(unsigned long long)v);
                break;
            }
            case 'p': {
                void *p = va_arg(ap, void *);
                msg[n++] = '0'; msg[n++] = 'x';
                n = put_hex(msg, n, cap, p);
                break;
            }
            case 'c': {
                int ch = va_arg(ap, int);
                if (n < cap - 1) msg[n++] = (char)ch;
                break;
            }
            case 'f': case 'F': case 'g': case 'G': case 'e': case 'E': {
                double dv = va_arg(ap, double);
                n = put_fixed2(msg, n, cap, dv);
                break;
            }
            default:
                /* unknown spec: consume NO arg, emit placeholder */
                if (n < cap - 1) msg[n++] = '?';
                break;
        }
        i++;
    }
    msg[n] = 0;
    return n;
}

static void emit(const char *level, const struct hlabel *l,
                 const char *fmt, va_list ap) {
    char buf[768], msg[512];
    unsigned n = 0;
    const char *tag = l ? l->tag : 0;
    unsigned dom = l ? l->domain : 0;
    char hx[8];
    hex8(dom, hx);
    int mlen = render_msg(msg, sizeof(msg), fmt, ap);
    const char p0[] = "HLOG:";
    const char p1[] = " domain=0x";
    int i;
    for (i = 0; i < (int)sizeof(p0) - 1 && n < sizeof(buf); i++) buf[n++] = p0[i];
    for (i = 0; level[i] && n < sizeof(buf); i++) buf[n++] = level[i];
    for (i = 0; i < (int)sizeof(p1) - 1 && n < sizeof(buf); i++) buf[n++] = p1[i];
    for (i = 0; i < 8 && n < sizeof(buf); i++) buf[n++] = hx[i];
    buf[n++] = ' ';
    buf[n++] = 't'; buf[n++] = '=';
    n = copy_str(buf, n, sizeof(buf), tag, 64);
    buf[n++] = ' '; buf[n++] = 'f'; buf[n++] = '=';
    for (i = 0; i < mlen && n < sizeof(buf); i++) buf[n++] = msg[i];
    buf[n++] = '\n';
    out_dual(buf, n);
}

/* ---------- A. C++ HiLog:: methods (raw varargs) ---------- */

static void tee_v(const char *level, const struct hlabel *l, const char *fmt,
                  va_list ap) { emit(level, l, fmt, ap); }

void tee_info(const struct hlabel *l, const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX5HiLog4InfoERKNS0_10HiLogLabelEPKcz");
void tee_info(const struct hlabel *l, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); tee_v("I", l, fmt, ap); va_end(ap);
}
void tee_warn(const struct hlabel *l, const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX5HiLog4WarnERKNS0_10HiLogLabelEPKcz");
void tee_warn(const struct hlabel *l, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); tee_v("W", l, fmt, ap); va_end(ap);
}
void tee_debug(const struct hlabel *l, const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX5HiLog5DebugERKNS0_10HiLogLabelEPKcz");
void tee_debug(const struct hlabel *l, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); tee_v("D", l, fmt, ap); va_end(ap);
}
void tee_error(const struct hlabel *l, const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX5HiLog5ErrorERKNS0_10HiLogLabelEPKcz");
void tee_error(const struct hlabel *l, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); tee_v("E", l, fmt, ap); va_end(ap);
}
void tee_fatal(const struct hlabel *l, const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX5HiLog5FatalERKNS0_10HiLogLabelEPKcz");
void tee_fatal(const struct hlabel *l, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); tee_v("F", l, fmt, ap); va_end(ap);
}

/* ---------- B. inner writers: last param std::va_list ---------- */

static void emit_plain(const char *level, unsigned int domain, const char *tag,
                       const char *fmt, va_list ap) {
    struct hlabel l;
    l.logType = 0; l.domain = domain; l.tag = tag;
    emit(level, &l, fmt, ap);
}

int h_args_inner(int type, int level, unsigned int domain, const char *tag,
                 const char *fmt, va_list ap)
    __asm__("_ZN4OHOS9HiviewDFX19HiLogPrintArgsInnerE7LogType8LogLeveljPKcS4_St9__va_list");
int h_args_inner(int type, int level, unsigned int domain, const char *tag,
                 const char *fmt, va_list ap) {
    (void)type; (void)level;
    emit_plain("AI", domain, tag, fmt, ap);
    return 0;
}

int h_nodict_args(void *msg, unsigned int domain, const char *tag,
                  const char *fmt, va_list ap)
    __asm__("_ZN4OHOS9HiviewDFX20HiLogPrintNoDictArgsER8HilogMsgjPKcS4_St9__va_list");
int h_nodict_args(void *msg, unsigned int domain, const char *tag,
                  const char *fmt, va_list ap) {
    (void)msg;
    emit_plain("ND", domain, tag, fmt, ap);
    return 0;
}

int h_dict_args(void *msg, unsigned int domain, const char *tag,
                void *fmtId, const char *fmt, va_list ap)
    __asm__("_ZN4OHOS9HiviewDFX18HiLogPrintDictArgsER8HilogMsgjPKcPK5FmtIdS4_St9__va_list");
int h_dict_args(void *msg, unsigned int domain, const char *tag,
                void *fmtId, const char *fmt, va_list ap) {
    (void)msg; (void)fmtId;
    emit_plain("D", domain, tag, fmt, ap);
    return 0;
}

/* ---------- C. plain-C HiLogPrintDictNew (raw varargs) ---------- */

/* r474: capture level>=7 (FATAL) Ark/hilog messages to /raw/fatal source file. */
static void fatal_tap(const char *tag, unsigned int level, const char *msg) {
    int fd = open("/data/local/tmp/r3_fatal.log", 0x441, 0666);
    if (fd < 0) return;
    char hb[128]; int hn = 0, i;
    const char *p = "FATAL lvl=";
    for (i = 0; p[i]; i++) hb[hn++] = p[i];
    putnum(hb, &hn, (long)level);
    p = " tg=";
    for (i = 0; p[i]; i++) hb[hn++] = p[i];
    if (tag) for (i = 0; tag[i] && hn < 120; i++) hb[hn++] = tag[i];
    p = " f=";
    for (i = 0; p[i]; i++) hb[hn++] = p[i];
    write(fd, hb, (unsigned)hn);
    if (msg) { int m = 0; while (msg[m] && m < 512) m++; write(fd, msg, (unsigned)m); }
    write(fd, "\n", 1);
    close(fd);
}

static void emit_dn(unsigned int type, unsigned int level, unsigned int domain,
                    const char *tag, const char *fmt, va_list ap) {
    char buf[768], msg[512];
    unsigned n = 0, i;
    char hx[8];
    char p0[] = "HLOG:DN t=";
    char p1[] = " lvl=";
    char p2[] = " dom=0x";
    char p3[] = " tg=";
    char p4[] = " f=";
    int mlen = render_msg(msg, sizeof(msg), fmt, ap);
    if (level >= 7) fatal_tap(tag, level, msg);
    hex8(domain, hx);
    for (i = 0; i < sizeof(p0) - 1 && n < sizeof(buf); i++) buf[n++] = p0[i];
    n = put_uint(buf, n, sizeof(buf), type);
    for (i = 0; i < sizeof(p1) - 1 && n < sizeof(buf); i++) buf[n++] = p1[i];
    n = put_uint(buf, n, sizeof(buf), level);
    for (i = 0; i < sizeof(p2) - 1 && n < sizeof(buf); i++) buf[n++] = p2[i];
    for (i = 0; i < 8 && n < sizeof(buf); i++) buf[n++] = hx[i];
    buf[n++] = ' ';
    for (i = 0; i < sizeof(p3) - 1 && n < sizeof(buf); i++) buf[n++] = p3[i];
    n = copy_str(buf, n, sizeof(buf), tag, 64);
    buf[n++] = ' ';
    for (i = 0; i < sizeof(p4) - 1 && n < sizeof(buf); i++) buf[n++] = p4[i];
    for (i = 0; i < (unsigned)mlen && n < sizeof(buf); i++) buf[n++] = msg[i];
    buf[n++] = '\n';
    out_dual(buf, n);
}

int HiLogPrintDictNew(unsigned int type, unsigned int level, unsigned int domain,
                      const char *tag, unsigned int fmtIdA, unsigned int fmtIdB,
                      const char *fmt, ...) {
    (void)fmtIdA; (void)fmtIdB;
    va_list ap; va_start(ap, fmt);
    emit_dn(type, level, domain, tag, fmt, ap);
    va_end(ap);
    return 0;
}

/* ---------- D. plain-C HiLogPrint / HiLogPrintArgs (r305 补拦) ----------
 * ABI 反汇编核实（donor libhilog.so）：HiLogPrint 内部存 x5/x6、存 x7 后调
 * HiLogPrintArgsInner，固定参数 x0=type x1=level x2=domain x3=tag x4=fmt，
 * 变参 x5/x6/x7...。HiLogPrintArgs 为 va_list 版。只取固定参数、判空；
 * 变参走 v2 标准 render_msg（已上机验证安全），不做手工 GP/栈算术。 */
int HiLogPrint(int type, int level, unsigned int domain, const char *tag,
               const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    emit_plain("P", domain, tag, fmt, ap);
    va_end(ap);
    return 0;
}

int HiLogPrintArgs(int type, int level, unsigned int domain, const char *tag,
                   const char *fmt, va_list ap) {
    (void)type; (void)level;
    emit_plain("PA", domain, tag, fmt, ap);
    return 0;
}
