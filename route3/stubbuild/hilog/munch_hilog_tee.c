/* r276 hilog tee stub.
 *
 * Two layers of OH hilog entry points are intercepted and redirected to the
 * child's stderr (r3_appspawn.log) instead of the missing /dev/unix/socket/hilog:
 *
 *  A. C++ static methods on OHOS::HiviewDFX::HiLog (used by libarkruntime.so):
 *       HiLog::{Info,Warn,Debug,Error,Fatal}(const HiLogLabel&, const char* fmt, ...)
 *
 *  B. inner C++ writers resolved via GOT from libhilog.so wrappers:
 *       HiLogPrintArgsInner(LogType, LogLevel, uint domain, const char* tag, const char* fmt, va_list)
 *       HiLogPrintNoDictArgs(HilogMsg&, uint domain, const char* tag, const char* fmt, va_list)
 *       HiLogPrintDictArgs(HilogMsg&, uint domain, const char* tag, const FmtId*, const char*?, va_list)
 *
 *  C. plain-C HiLogPrintDictNew. Upstream ABI (hilog_inner.h):
 *       HiLogPrintDictNew(LogType type, LogLevel level, uint32_t domain, const char* tag,
 *                         unsigned int fmtIdA, unsigned int fmtIdB, const char* fmt, ...)
 *     The body does va_start(ap, fmt) and forwards ap to HiLogPrintArgs, so the
 *     varargs are a standard C vararg list (first vararg in x7, then stack).
 *
 * We do NOT open the hilog socket, do NOT build a HilogMsg, and return 0 (success)
 * so the caller proceeds as if logging worked. r276: the DictNew varargs are now
 * rendered locally with a minimal formatter so the real path/SA id/error string
 * appears instead of a bare %{public}s placeholder.
 *
 * Symbols are bound to their exact Itanium mangled names via inline asm.
 */

#include <stdarg.h>

extern int write(int fd, const void *buf, unsigned int len);

struct hlabel { int logType; unsigned int domain; const char *tag; };

static void hex8(unsigned int v, char out[8]) {
    static const char h[] = "0123456789abcdef";
    int i;
    for (i = 7; i >= 0; i--) { out[i] = h[v & 0xf]; v >>= 4; }
}

static int put_uint(char *buf, int n, int cap, unsigned int v) {
    char dg[12]; int k = 0;
    if (v == 0) { dg[k++] = '0'; }
    while (v) { dg[k++] = '0' + (v % 10); v /= 10; }
    while (k && n < cap) buf[n++] = dg[--k];
    return n;
}

static int put_int(char *buf, int n, int cap, int v) {
    if (v < 0) { if (n < cap) buf[n++] = '-'; n = put_uint(buf, n, cap, (unsigned int)(-v)); return n; }
    return put_uint(buf, n, cap, (unsigned int)v);
}

static int copy_str(char *buf, int n, int cap, const char *s) {
    int i = 0;
    if (!s) { if (n < cap) buf[n++] = '-'; return n; }
    for (i = 0; s[i] && n < cap - 1; i++) buf[n++] = s[i];
    if (i == 0 && n < cap) buf[n++] = '-';
    return n;
}

static void emit(const char *level, const struct hlabel *l, const char *fmt) {
    char buf[256];
    unsigned int n = 0, i;
    const char *tag = l ? l->tag : 0;
    unsigned int dom = l ? l->domain : 0;
    char hx[8];
    hex8(dom, hx);
    const char p0[] = "HLOG:";
    const char p1[] = " domain=0x";
    for (i = 0; i < sizeof(p0) - 1 && n < sizeof(buf); i++) buf[n++] = p0[i];
    for (i = 0; level[i] && n < sizeof(buf); i++) buf[n++] = level[i];
    for (i = 0; i < sizeof(p1) - 1 && n < sizeof(buf); i++) buf[n++] = p1[i];
    for (i = 0; i < 8 && n < sizeof(buf); i++) buf[n++] = hx[i];
    buf[n++] = ' ';
    buf[n++] = 't'; buf[n++] = '=';
    n = copy_str(buf, n, sizeof(buf), tag);
    if (fmt) {
        buf[n++] = ' '; buf[n++] = 'f'; buf[n++] = '=';
        n = copy_str(buf, n, sizeof(buf), fmt);
    }
    buf[n++] = '\n';
    write(2, buf, n);
}

/* ---------- A. C++ HiLog:: methods ---------- */

void tee_info(const struct hlabel *l, const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX5HiLog4InfoERKNS0_10HiLogLabelEPKcz");
void tee_info(const struct hlabel *l, const char *fmt, ...) { emit("I", l, fmt); }

void tee_warn(const struct hlabel *l, const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX5HiLog4WarnERKNS0_10HiLogLabelEPKcz");
void tee_warn(const struct hlabel *l, const char *fmt, ...) { emit("W", l, fmt); }

void tee_debug(const struct hlabel *l, const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX5HiLog5DebugERKNS0_10HiLogLabelEPKcz");
void tee_debug(const struct hlabel *l, const char *fmt, ...) { emit("D", l, fmt); }

void tee_error(const struct hlabel *l, const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX5HiLog5ErrorERKNS0_10HiLogLabelEPKcz");
void tee_error(const struct hlabel *l, const char *fmt, ...) { emit("E", l, fmt); }

void tee_fatal(const struct hlabel *l, const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX5HiLog5FatalERKNS0_10HiLogLabelEPKcz");
void tee_fatal(const struct hlabel *l, const char *fmt, ...) { emit("F", l, fmt); }

/* ---------- B. inner C++ writers ---------- */

static void emit_plain(const char *level, unsigned int domain, const char *tag,
                       const char *fmt) {
    struct hlabel l;
    l.logType = 0; l.domain = domain; l.tag = tag;
    emit(level, &l, fmt);
}

int h_args_inner(int type, int level, unsigned int domain, const char *tag,
                 const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX19HiLogPrintArgsInnerE7LogType8LogLeveljPKcS4_St9__va_list");
int h_args_inner(int type, int level, unsigned int domain, const char *tag,
                 const char *fmt, ...) {
    (void)type; (void)level;
    emit_plain("AI", domain, tag, fmt);
    return 0;
}

int h_nodict_args(void *msg, unsigned int domain, const char *tag, const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX20HiLogPrintNoDictArgsER8HilogMsgjPKcS4_St9__va_list");
int h_nodict_args(void *msg, unsigned int domain, const char *tag, const char *fmt, ...) {
    (void)msg;
    emit_plain("ND", domain, tag, fmt);
    return 0;
}

int h_dict_args(void *msg, unsigned int domain, const char *tag,
                void *fmtId, const char *fmt, ...)
    __asm__("_ZN4OHOS9HiviewDFX18HiLogPrintDictArgsER8HilogMsgjPKcPK5FmtIdS4_St9__va_list");
int h_dict_args(void *msg, unsigned int domain, const char *tag,
                void *fmtId, const char *fmt, ...) {
    (void)msg; (void)fmtId;
    emit_plain("D", domain, tag, fmt);
    return 0;
}

/* ---------- C. plain-C HiLogPrintDictNew ----------
 * ABI: w0=type, w1=level, w2=domain, x3=tag, w4=fmtIdA, w5=fmtIdB, x6=fmt,
 * varargs start in x7. fmtIdA/fmtIdB are opaque and dropped. We render the
 * format with the local minimal formatter and emit the resolved message. */
static void emit_dn(unsigned int type, unsigned int level, unsigned int domain,
                    const char *tag, const char *fmt) {
    char buf[512]; unsigned n = 0, i;
    char hx[8];
    char msg[384];
    int mlen;
    hex8(domain, hx);
    const char p0[] = "HLOG:DN t=";
    const char p1[] = " lvl=";
    const char p2[] = " dom=0x";
    const char p3[] = " tg=";
    const char p4[] = " f=";
    for (i = 0; i < sizeof(p0) - 1 && n < sizeof(buf); i++) buf[n++] = p0[i];
    n = put_uint(buf, n, sizeof(buf), type);
    for (i = 0; i < sizeof(p1) - 1 && n < sizeof(buf); i++) buf[n++] = p1[i];
    n = put_uint(buf, n, sizeof(buf), level);
    for (i = 0; i < sizeof(p2) - 1 && n < sizeof(buf); i++) buf[n++] = p2[i];
    for (i = 0; i < 8 && n < sizeof(buf); i++) buf[n++] = hx[i];
    buf[n++] = ' ';
    for (i = 0; i < sizeof(p3) - 1 && n < sizeof(buf); i++) buf[n++] = p3[i];
    n = copy_str(buf, n, sizeof(buf), tag);
    buf[n++] = ' ';
    for (i = 0; i < sizeof(p4) - 1 && n < sizeof(buf); i++) buf[n++] = p4[i];
    /* r277: do NOT consume / dereference the C varargs here. The minimal
     * formatter could read a wild pointer from a misaligned va_list (unsupported
     * %p/%zu/%ld/width cause desync) and dereference it in copy_str, SIG11
     * inside the samgr registry and killing it. Emit the bare format string;
     * the original args stay untouched. */
    mlen = copy_str(msg, 0, sizeof(msg), fmt);
    for (i = 0; i < (unsigned)mlen && n < sizeof(buf); i++) buf[n++] = msg[i];
    buf[n++] = '\n';
    write(2, buf, n);
}

int HiLogPrintDictNew(unsigned int type, unsigned int level, unsigned int domain,
                      const char *tag, unsigned int fmtIdA, unsigned int fmtIdB,
                      const char *fmt, ...) {
    (void)fmtIdA; (void)fmtIdB;
    emit_dn(type, level, domain, tag, fmt);
    return 0;
}
