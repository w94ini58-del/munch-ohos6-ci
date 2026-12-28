/* r297 MTRACE diagnostic trace stub (LD_PRELOAD, safe, no va_list, no wild deref).
 *
 * 背景：r280 真机上 ability host 子进程 spawn 成功后退出；AA 日志零 Ace/Napi/attach
 * 痕迹。退出信号号、dlopen 成败、dlerror 被 hilog tee 桩变参遮蔽，/raw 流看不到。
 * r291/r293 起 foundation(pid710) 在 SAFWK 框架初始化段 SIGSEGV(11)，但 r296 日志
 * 里未采到 crash_handler 转储段。r297 加固：
 *   1) 崩溃转储持久化到 /data/munch-crash.log（兜底 /ohos/data/munch-crash.log），
 *      不再只写 fd2，避免 fd2 被框架重定向/关闭导致转储丢失。
 *   2) 多信号覆盖：SIGSEGV/SIGBUS/SIGABRT/SIGILL/SIGFPE。
 *   3) 拦截 sigaction()/signal()，记录后续框架是否把崩溃 handler 覆盖，以及调用点
 *      返回地址(lr)，用于离线反解覆盖来自哪个 .so。
 *   4) handler 内 ucontext/si 判空，避免 handler 自身二次野指针。
 *
 * 安全约束：
 *   - 不消费 C 变参；不构造 std 对象；不经过 hilog。
 *   - 字符串入缓冲前判空；绝不解引用未知 handle/指针。
 *   - 只记录，行为保持原样：记录完一律转调真实实现。
 *   - 真实实现指针在构造函数里 dlsym(RTLD_NEXT, ...) 解析一次，避免递归。
 *   - 不导出 dlsym，否则构造函数里取真实 dlsym 会自指递归。
 */

#include <signal.h>
#include <ucontext.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>

extern int write(int fd, const void *buf, unsigned int len);
extern int getpid(void);
extern void *dlsym(void *, const char *);
extern int open(const char *path, int flags, ...);
extern int openat(int dirfd, const char *path, int flags, ...);
extern int close(int fd);
extern int read(int fd, void *buf, unsigned int len);
extern int connect(int fd, const struct sockaddr *addr, socklen_t len);
extern int socket(int domain, int type, int protocol);
extern int *__errno_location(void);
extern char *strerror(int);
typedef void *(*fn_dlopen)(const char *, int);
typedef int (*fn_dlclose)(void *);
typedef void (*fn_exit)(int);
typedef void (*fn_abort)(void);
typedef int (*fn_raise)(int);
typedef int (*fn_kill)(int, int);
typedef int (*fn_waitpid)(int, int *, int);
typedef int (*fn_wait4)(int, int *, int, void *);
typedef char *(*fn_dlerror)(void);
typedef int (*fn_sigaction)(int, const struct sigaction *, struct sigaction *);
typedef int (*fn_open)(const char *, int, ...);
typedef int (*fn_openat)(int, const char *, int, ...);
typedef int (*fn_connect)(int, const struct sockaddr *, socklen_t);
typedef int (*fn_socket)(int, int, int);
typedef int *(*fn_errno_loc)(void);

static fn_dlopen  R_dlopen;
static fn_dlclose R_dlclose;
static fn_exit    R_exit;
static fn_exit    R__exit;
static fn_abort   R_abort;
static fn_raise   R_raise;
static fn_kill    R_kill;
static fn_waitpid R_waitpid;
static fn_wait4   R_wait4;
static fn_dlerror R_dlerror;
static fn_sigaction R_sigaction;
static fn_open    R_open;
static fn_openat  R_openat;
static fn_connect  R_connect;
static fn_socket  R_socket;
static fn_errno_loc R_errno_loc;

/* r282: dlerror 兜底。bionic/musl 在“无待处理错误”时返回 NULL，Ark 紧接着
 * strlen(dlerror()) 不判空，NULL 直接 SIG11。NULL 替换成静态空串；真实错误原样返回。 */
static const char g_empty_err[] = "";
static void b_head(const char *ev);

static char tb[320];
static int  tbi;

static void b_init(void) { tbi = 0; }
static void b_str(const char *s) {
    if (!s) s = "(null)";
    while (*s && tbi < 315) tb[tbi++] = *s++;
}
static void b_num(int v) {
    char d[12]; int k = 0;
    if (v < 0) { tb[tbi++] = '-'; v = -v; }
    if (v == 0) d[k++] = '0';
    while (v) { d[k++] = (char)('0' + v % 10); v /= 10; }
    while (k) tb[tbi++] = d[--k];
}
static void b_hex(unsigned long v) {
    char h[18]; int k = 0;
    if (v == 0) { tb[tbi++] = '0'; return; }
    while (v && k < 18) { int d = (int)(v & 0xf); h[k++] = d < 10 ? (char)('0' + d) : (char)('a' + d - 10); v >>= 4; }
    while (k && tbi < 315) tb[tbi++] = h[--k];
}
static void b_nl(void) { if (tbi < 319) tb[tbi++] = '\n'; }
static void b_flush(void) { write(2, tb, (unsigned int)tbi); }

/* r301: 只记录 binder/AF_UNIX 相关路径，避免海量普通文件 open 把日志淹没。
 * 判定：路径含 binder、/dev/, /ohos/dev, /sock, .sock, /run, /data/service, /data/munchlib。 */
static int path_interesting(const char *p) {
    if (!p) return 0;
    static const char *kw[] = {
        "binder", "/dev/", "/ohos/dev", ".sock", "/sock", "/run",
        "/data/service", "/data/munchlib", "binderfs", NULL };
    for (int i = 0; kw[i]; i++) {
        const char *q = p;
        while (*q) {
            int k = 0; while (kw[i][k] && q[k] == kw[i][k]) k++;
            if (kw[i][k] == 0) return 1;
            q++;
        }
    }
    return 0;
}

/* r297: 持久崩溃文件 fd（惰性打开，异步信号安全：只 open/write/close）。 */
static int g_crash_fd = -1;

static void crash_file_write(const void *buf, unsigned int len) {
    write(2, buf, len);
    if (g_crash_fd >= 0) write(g_crash_fd, buf, len);
}

static void crash_file_open(void) {
    if (g_crash_fd >= 0) return;
    /* r301: 落到 init /raw 命名可收割目录（/ohos/data/local/tmp/r3_crash.log），
     * /raw/crash 可直接取；旧的 /data 与 /ohos/data/munch-crash.log 路径在 fs 白名单外(403)。 */
    int fd = open("/ohos/data/local/tmp/r3_crash.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) fd = open("/data/munch-crash.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) fd = open("/ohos/data/munch-crash.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    g_crash_fd = fd;
}

static void dump_maps_to(int fd) {
    int f = open("/proc/self/maps", O_RDONLY);
    if (f < 0) return;
    char b[256]; int n;
    while ((n = read(f, b, sizeof(b))) > 0) {
        write(2, b, (unsigned)n);
        if (fd >= 0) write(fd, b, (unsigned)n);
    }
    close(f);
}

/* r299: signal-safe hex parse for one maps address token. */
static unsigned long maps_hex(const char *s, int len) {
    unsigned long v = 0;
    for (int i = 0; i < len; i++) {
        char c = s[i]; unsigned d;
        if (c >= '0' && c <= '9') d = (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (unsigned)(c - 'A' + 10);
        else break;
        v = v * 16 + d;
    }
    return v;
}

/* r299: 判定 addr 是否落在某个可读映射内。-1=maps 不可读，0=未映射，1=可读。
 * 只读 /proc/self/maps（静态 64K 缓冲，不 malloc），避免 handler 内对野指针二次解引用。 */
static int maps_readable(unsigned long addr) {
    static char mb[65536];
    int f = open("/proc/self/maps", O_RDONLY);
    if (f < 0) return -1;
    int n = read(f, mb, sizeof(mb) - 1);
    close(f);
    if (n <= 0) return -1;
    mb[n] = 0;
    int i = 0;
    while (i < n) {
        int j = i;
        while (j < n && mb[j] != '\n') j++;
        int k = i;
        while (k < j && mb[k] != '-') k++;
        unsigned long st = maps_hex(mb + i, k - i);
        int e = k + 1;
        while (e < j && mb[e] != ' ') e++;
        unsigned long en = maps_hex(mb + k + 1, e - k - 1);
        int p = e;
        while (p < j && mb[p] == ' ') p++;
        int readable = (p < j && mb[p] == 'r');
        if (addr >= st && addr < en && readable) return 1;
        i = j + 1;
    }
    return 0;
}

/* r299: 崩溃对象字节 dump。base 先做非空/对齐/maps 可读校验，再逐词读取；
 * 区分代理是已释放 UAF 还是未构造/null 对象，并留内嵌字段身份供离线反解。 */
static void dump_object(const char *tag, unsigned long base, int words) {
    b_init();
    b_head("OBJ");
    b_str(tag);
    b_str(" base=0x"); b_hex(base);
    if (!base) { b_str(" null"); b_nl(); crash_file_write(tb, (unsigned)tbi); return; }
    if (base & 7UL) { b_str(" unaligned"); b_nl(); crash_file_write(tb, (unsigned)tbi); return; }
    int ok = maps_readable(base);
    if (ok <= 0) { b_str(ok < 0 ? " maps-open-fail" : " unmapped"); b_nl(); crash_file_write(tb, (unsigned)tbi); return; }
    crash_file_write(tb, (unsigned)tbi);
    const unsigned long *p = (const unsigned long *)base;
    for (int i = 0; i < words; i++) {
        unsigned long w = 0;
        if (maps_readable((unsigned long)(p + i)) > 0) w = p[i];
        b_init();
        b_str("["); b_num(i); b_str("]=0x"); b_hex(w);
        b_nl();
        crash_file_write(tb, (unsigned)tbi);
    }
}

/* r298: 原始栈窗口 dump。信号上下文里 sp 是被中断线程的有效栈，读 sp..sp+384（48 word）。
 * 判 sp 非空/16 对齐；输出分批 flush，避免 320B 缓冲溢出。离线按 maps 匹配返回地址，
 * 把 OnAcquireObject 上层调用者钉死。 */
static void dump_stack_window(unsigned long sp) {
    if (!sp || (sp & 0xfUL)) return;
    const unsigned long *p = (const unsigned long *)sp;
    enum { WORDS = 48 };
    b_init();
    b_head("STACK");
    b_str(" sp=0x"); b_hex(sp);
    crash_file_write(tb, (unsigned)tbi);
    for (int i = 0; i < WORDS; i++) {
        unsigned long w = 0;
        if (p + i) w = p[i];
        b_init();
        b_str("["); b_num(i); b_str("] 0x"); b_hex(w);
        b_nl();
        crash_file_write(tb, (unsigned)tbi);
    }
}

/* r297: fatal signal dump. Async-signal-safe: no malloc/lock/printf. 记录 fault addr、
 * PC/LR/SP、关键寄存器，并 dump maps 到 fd2 与持久文件，便于离线反解故障模块/偏移。 */
static void crash_handler(int sig, siginfo_t *si, void *ctxv) {
    ucontext_t *c = (ucontext_t *)ctxv;
    unsigned long pc = 0, lr = 0, sp = 0, x0 = 0, x8 = 0, x9 = 0, x19 = 0, x20 = 0;
    if (c) {
        pc  = (unsigned long)c->uc_mcontext.pc;
        lr  = (unsigned long)c->uc_mcontext.regs[30];
        sp  = (unsigned long)c->uc_mcontext.sp;
        x0  = (unsigned long)c->uc_mcontext.regs[0];
        x8  = (unsigned long)c->uc_mcontext.regs[8];
        x9  = (unsigned long)c->uc_mcontext.regs[9];
        x19 = (unsigned long)c->uc_mcontext.regs[19];
        x20 = (unsigned long)c->uc_mcontext.regs[20];
    }
    crash_file_open();
    b_init();
    b_head("CRASH");
    b_str("sig="); b_num(sig);
    b_str(" addr=0x"); b_hex((unsigned long)(si ? si->si_addr : 0));
    b_str(" pc=0x"); b_hex(pc);
    b_str(" lr=0x"); b_hex(lr);
    b_str(" sp=0x"); b_hex(sp);
    b_str(" x0=0x"); b_hex(x0);
    b_str(" x8=0x"); b_hex(x8);
    b_str(" x9=0x"); b_hex(x9);
    b_str(" x19=0x"); b_hex(x19);
    b_str(" x20=0x"); b_hex(x20);
    b_nl();
    crash_file_write(tb, (unsigned int)tbi);
    dump_stack_window(sp);
    dump_object("PARCEL", x19, 14);
    dump_object("PROXY ", x0, 8);
    dump_maps_to(g_crash_fd);
    signal(sig, SIG_DFL);
    if (R_raise) R_raise(sig);
}

static void b_head(const char *ev) {
    b_init();
    b_str("[MTRACE] pid="); b_num(getpid());
    b_str(" "); b_str(ev); b_str(" ");
}

/* r298: 读 /proc/<pid>/cmdline（NUL 转空格），定位 waitpid 子进程身份。无 snprintf，
 * 手工拼路径；open/read/close 已是已导入符号。 */
static void b_cmdline(int pid) {
    char p[48]; int k = 0;
    static const char pre[] = "/proc/";
    for (int i = 0; pre[i]; i++) p[k++] = pre[i];
    char dig[12]; int d = 0, t = pid;
    if (t == 0) dig[d++] = '0';
    while (t) { dig[d++] = (char)('0' + t % 10); t /= 10; }
    while (d) p[k++] = dig[--d];
    p[k++] = '/'; p[k++] = 'c'; p[k++] = 'm'; p[k++] = 'd'; p[k++] = 'l'; p[k++] = 'i'; p[k++] = 'n'; p[k] = 0;
    int f = open(p, O_RDONLY);
    if (f < 0) return;
    char buf[64]; int r = read(f, buf, sizeof(buf) - 1);
    close(f);
    if (r <= 0) return;
    buf[r] = 0;
    for (int i = 0; i < r; i++) if (buf[i] == 0) buf[i] = ' ';
    b_str(" cmd="); b_str(buf);
}

static void log_wait(int pid, int *status, int r, const char *ev) {
    if (r <= 0 || !status) return;
    int s = *status;
    b_head(ev); b_str(" pid="); b_num(pid); b_str(" ret="); b_num(r);
    b_cmdline(pid);
    if ((s & 0x7f) == 0) {
        b_str(" EXITED status="); b_num((s >> 8) & 0xff);
    } else if ((s & 0x7f) != 0 && (s & 0x7f) != 0x7f) {
        b_str(" SIGNALED sig="); b_num(s & 0x7f);
    } else {
        b_str(" status="); b_num(s);
    }
    b_nl(); b_flush();
}

/* r301: 拦截 socket/connect，记录 domain 与 family。只记 binder/UNIX/QIPCRTR 等非网络栈。
 * 行为保持原样：记录完转调真实实现，errno 原样返回。 */
static int t_errno(void) { int *e = R_errno_loc ? R_errno_loc() : 0; return e ? *e : 0; }
static int is_ipc_domain(int d) { return d == AF_UNIX || d == AF_LOCAL || d == AF_QIPCRTR || d == 17; }

int socket(int domain, int type, int protocol) {
    int fd = R_socket ? R_socket(domain, type, protocol) : -1;
    if (is_ipc_domain(domain)) {
        b_head("socket"); b_str(" domain="); b_num(domain);
        b_str(" type="); b_num(type); b_str(" ret="); b_num(fd); b_nl(); b_flush();
    }
    return fd;
}

int connect(int fd, const struct sockaddr *addr, socklen_t len) {
    int r;
    int dom = addr ? addr->sa_family : -1;
    if (is_ipc_domain(dom)) {
        const char *u = (dom == AF_UNIX && addr) ? ((const struct sockaddr_un *)addr)->sun_path : 0;
        b_head("connect"); b_str(" fd="); b_num(fd); b_str(" domain="); b_num(dom);
        b_str(" path="); b_str(u); b_nl(); b_flush();
    }
    r = R_connect ? R_connect(fd, addr, len) : -1;
    if (is_ipc_domain(dom)) {
        b_head("connect-RET"); b_str(" fd="); b_num(fd); b_str(" ret="); b_num(r);
        b_str(" errno="); b_num(t_errno()); b_nl(); b_flush();
    }
    return r;
}

int open(const char *path, int flags, ...) {
    int r = R_open ? R_open(path, flags) : -1;
    if (path_interesting(path)) {
        b_head("open"); b_str(path); b_str(" ret="); b_num(r);
        b_str(" errno="); b_num(t_errno()); b_nl(); b_flush();
    }
    return r;
}

int openat(int dirfd, const char *path, int flags, ...) {
    int r = R_openat ? R_openat(dirfd, path, flags) : -1;
    if (path_interesting(path)) {
        b_head("openat"); b_str(path); b_str(" ret="); b_num(r);
        b_str(" errno="); b_num(t_errno()); b_nl(); b_flush();
    }
    return r;
}

void *dlopen(const char *path, int flag) {
    void *h;
    b_head("dlopen"); b_str(path); b_nl(); b_flush();
    h = R_dlopen ? R_dlopen(path, flag) : 0;
    if (!h) {
        b_head("dlopen-FAIL"); b_str(path);
        b_nl(); b_flush();
    }
    return h;
}

char *dlerror(void) {
    char *e = R_dlerror ? R_dlerror() : 0;
    return e ? e : (char *)g_empty_err;
}

int dlclose(void *handle) {
    b_head("dlclose"); b_nl(); b_flush();
    return R_dlclose ? R_dlclose(handle) : 0;
}

void exit(int code) {
    b_head("exit"); b_str("code="); b_num(code); b_nl(); b_flush();
    if (R_exit) R_exit(code);
}

void _exit(int code) {
    b_head("_exit"); b_str("code="); b_num(code); b_nl(); b_flush();
    if (R__exit) R__exit(code);
}

void abort(void) {
    b_head("abort"); b_nl(); b_flush();
    if (R_abort) R_abort();
}

int raise(int sig) {
    b_head("raise"); b_str("sig="); b_num(sig); b_nl(); b_flush();
    return R_raise ? R_raise(sig) : 0;
}

int kill(int pid, int sig) {
    b_head("kill"); b_str("pid="); b_num(pid); b_str(" sig="); b_num(sig); b_nl(); b_flush();
    return R_kill ? R_kill(pid, sig) : 0;
}

int waitpid(int pid, int *status, int options) {
    if (!R_waitpid) return 0;
    int r = R_waitpid(pid, status, options);
    log_wait(pid, status, r, "waitpid");
    return r;
}

int wait4(int pid, int *status, int options, void *ru) {
    if (!R_wait4) return 0;
    int r = R_wait4(pid, status, options, ru);
    log_wait(pid, status, r, "wait4");
    return r;
}

/* r297: 拦截信号注册。记录 signum、新 handler 指针、调用点 lr，用于判断后续框架
 * 是否覆盖了我们的崩溃 handler；记录后原样转调真实实现。 */
int sigaction(int signum, const struct sigaction *act, struct sigaction *oldact) {
    void *lr = __builtin_return_address(0);
    b_head("sigaction"); b_str("sig="); b_num(signum);
    b_str(" act=0x"); b_hex((unsigned long)act);
    b_str(" lr=0x"); b_hex((unsigned long)lr);
    b_nl(); b_flush();
    return R_sigaction ? R_sigaction(signum, act, oldact) : -1;
}

static void __attribute__((constructor)) mtrace_init(void) {
    void *N = (void *)-1;
    R_dlopen  = (fn_dlopen)dlsym(N, "dlopen");
    R_dlclose = (fn_dlclose)dlsym(N, "dlclose");
    R_exit    = (fn_exit)dlsym(N, "exit");
    R__exit   = (fn_exit)dlsym(N, "_exit");
    R_abort   = (fn_abort)dlsym(N, "abort");
    R_raise   = (fn_raise)dlsym(N, "raise");
    R_kill    = (fn_kill)dlsym(N, "kill");
    R_waitpid = (fn_waitpid)dlsym(N, "waitpid");
    R_wait4   = (fn_wait4)dlsym(N, "wait4");
    R_dlerror = (fn_dlerror)dlsym(N, "dlerror");
    R_sigaction = (fn_sigaction)dlsym(N, "sigaction");
    R_open    = (fn_open)dlsym(N, "open");
    R_openat  = (fn_openat)dlsym(N, "openat");
    R_connect = (fn_connect)dlsym(N, "connect");
    R_socket  = (fn_socket)dlsym(N, "socket");
    R_errno_loc = (fn_errno_loc)dlsym(N, "__errno_location");
    {
        struct sigaction sa;
        sa.sa_sigaction = crash_handler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_SIGINFO;
        sigaction(SIGSEGV, &sa, 0);
        sigaction(SIGBUS, &sa, 0);
        sigaction(SIGABRT, &sa, 0);
        sigaction(SIGILL, &sa, 0);
        sigaction(SIGFPE, &sa, 0);
    }
    crash_file_open();
    b_init();
    b_str("[MTRACE] pid="); b_num(getpid());
    b_str(" preload loaded handlers=SEGV/BUS/ABRT/ILL/FPE crashfd=");
    b_num(g_crash_fd);
    b_nl(); b_flush();
}
