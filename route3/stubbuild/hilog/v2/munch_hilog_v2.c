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
    write(2, buf, n);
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
    write(2, buf, n);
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
