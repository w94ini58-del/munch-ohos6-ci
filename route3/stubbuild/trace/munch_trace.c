/* r281 MTRACE diagnostic trace stub (LD_PRELOAD, safe, no va_list, no wild deref).
 *
 * 背景：r280 真机上 sceneboard 子进程被 appspawn fork 成功(OnAppStarted state 0)，
 * 但在加载 Ark/ACE/NAPI、AttachAbilityThread 回挂 AAFwk 之前退出；AA 日志零
 * AceEngine/Napi/attach 痕迹。退出信号号、dlopen 成败、dlerror 被 hilog tee 桩的
 * 变参遮蔽，现有 /raw 流看不到。
 *
 * 本桩通过 PRELOAD 的 U-GOT 拦截，在 appspawn 进程及其 fork 出的 ability host 子进程
 * 里记录以下事件到 stderr(fd2)，随 r3_appspawn.log(/raw/appspawn) 一起被收割：
 *   - dlopen(path) 成败 + dlerror()
 *   - exit/_exit/abort/raise/kill 的参数
 *   - waitpid/wait4 回收结果：WEXITSTATUS / WTERMSIG（真正的死亡信号号在这里看到）
 *
 * 安全约束：
 *   - 不消费任何 C 变参；不构造 std 对象；不经过 hilog。
 *   - 字符串入缓冲前判空；绝不解引用未知 handle/指针。
 *   - 只记录，行为保持原样：记录完一律转调真实实现。
 *   - 真实实现指针在构造函数里用 bionic dlsym(RTLD_NEXT, ...) 解析一次，避免递归。
 *   - 注意：本桩不导出 dlsym，否则构造函数里取真实 dlsym 会自指递归。
 */

#include <signal.h>
#include <ucontext.h>
#include <fcntl.h>

extern int write(int fd, const void *buf, unsigned int len);
extern int getpid(void);
extern void *dlsym(void *, const char *);
extern int open(const char *path, int flags, ...);
extern int close(int fd);
extern int read(int fd, void *buf, unsigned int len);

typedef void *(*fn_dlopen)(const char *, int);
typedef int (*fn_dlclose)(void *);
typedef void (*fn_exit)(int);
typedef void (*fn_abort)(void);
typedef int (*fn_raise)(int);
typedef int (*fn_kill)(int, int);
typedef int (*fn_waitpid)(int, int *, int);
typedef int (*fn_wait4)(int, int *, int, void *);
typedef char *(*fn_dlerror)(void);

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

/* r282: dlerror 兜底。bionic/musl 在“无待处理错误”时返回 NULL，Ark
 * (libark_jsruntime.so GetDeviceValidSize 区域) 紧接着 strlen(dlerror()) 不做
 * 判空，NULL 直接 SIG11。这里把 NULL 替换成静态空串，避免下游 strlen/strdup
 * 解引用空指针；有真实错误时原样返回真实错误串。 */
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

/* r284: fatal signal dump. Async-signal-safe: no malloc/lock/printf, only
 * write/read/open/close. Records fault addr, PC/LR/SP and dumps maps so the
 * faulting module/offset can be mapped offline. Then restores default and
 * re-raises so the normal 139 exit proceeds. */
static void dump_maps(void) {
    int fd = open("/proc/self/maps", O_RDONLY);
    if (fd < 0) return;
    char b[256]; int n;
    while ((n = read(fd, b, sizeof(b))) > 0) write(2, b, (unsigned)n);
    close(fd);
}

static void crash_handler(int sig, siginfo_t *si, void *ctxv) {
    ucontext_t *c = (ucontext_t *)ctxv;
    b_init();
    b_head("CRASH");
    b_str("sig="); b_num(sig);
    b_str(" addr=0x"); b_hex((unsigned long)(si ? si->si_addr : 0));
    b_str(" pc=0x"); b_hex((unsigned long)c->uc_mcontext.pc);
    b_str(" lr=0x"); b_hex((unsigned long)c->uc_mcontext.regs[30]);
    b_str(" sp=0x"); b_hex((unsigned long)c->uc_mcontext.sp);
    b_str(" x0=0x"); b_hex((unsigned long)c->uc_mcontext.regs[0]);
    b_str(" x8=0x"); b_hex((unsigned long)c->uc_mcontext.regs[8]);
    b_str(" x9=0x"); b_hex((unsigned long)c->uc_mcontext.regs[9]);
    b_str(" x19=0x"); b_hex((unsigned long)c->uc_mcontext.regs[19]);
    b_str(" x20=0x"); b_hex((unsigned long)c->uc_mcontext.regs[20]);
    b_nl(); b_flush();
    dump_maps();
    signal(sig, SIG_DFL);
    if (R_raise) R_raise(sig);
}

static void b_head(const char *ev) {
    b_init();
    b_str("[MTRACE] pid="); b_num(getpid());
    b_str(" "); b_str(ev); b_str(" ");
}

static void log_wait(int pid, int *status, int r, const char *ev) {
    if (r <= 0 || !status) return;
    int s = *status;
    b_head(ev); b_str(" pid="); b_num(pid); b_str(" ret="); b_num(r);
    if ((s & 0x7f) == 0) {
        b_str(" EXITED status="); b_num((s >> 8) & 0xff);
    } else if ((s & 0x7f) != 0 && (s & 0x7f) != 0x7f) {
        b_str(" SIGNALED sig="); b_num(s & 0x7f);
    } else {
        b_str(" status="); b_num(s);
    }
    b_nl(); b_flush();
}

void *dlopen(const char *path, int flag) {
    void *h;
    b_head("dlopen"); b_str(path); b_nl(); b_flush();
    h = R_dlopen ? R_dlopen(path, flag) : 0;
    if (!h) {
        /* r282: 不再主动读 dlerror()——读会清空待处理错误，导致下游 Ark 再读
         * 拿到 NULL。这里只记路径与失败，错误文本由 dlerror 兜底桩保留给调用方。 */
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
    {
        struct sigaction sa;
        sa.sa_sigaction = crash_handler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_SIGINFO;
        sigaction(SIGSEGV, &sa, 0);
        sigaction(SIGBUS, &sa, 0);
        sigaction(SIGABRT, &sa, 0);
    }
    b_init();
    b_str("[MTRACE] pid="); b_num(getpid());
    b_str(" preload loaded");
    b_nl(); b_flush();
}
