/* r135: patch OHOS::Rosen::HgmRenderContext::NotifyRpHgmFrameRate(this=nullptr) crash.
 *
 * r133/r134 真机: render 首帧 VSync 时，RSMainThread::OnVsync (librender_service+0x51ff70) 直接调用
 *   NotifyRpHgmFrameRate(this=[RSMainThread+4144]=NULL, ...) -> 入口 ldrb w8,[x19] (x19=this) SIGSEGV。
 * 修复：把 librender_service.z.so 中该函数入口 8 字节改为 `mov w0,wzr; ret`（HGM 帧率上报 no-op）。
 * 本库用 LD_PRELOAD 提前加载，构造函数内全部走裸 svc 系统调用（不依赖任何 libc 符号/线程）：
 *   读 /proc/self/maps -> 找 librender_service.z.so 的 offset==0 映射起点作为 load_bias
 *   -> addr = base + 0x2bb5e4 -> mprotect RWX -> 写两条指令 -> flush icache -> 写标记到 fd2。
 */
typedef unsigned long u64;
typedef unsigned int u32;

#define SYS_close   57
#define SYS_read    63
#define SYS_write   64
#define SYS_openat  56
#define SYS_mprotect 226
#define AT_FDCWD    (-100)
#define O_RDONLY    0
#define PROT_RWX    7
#define PROT_RX     5

static inline long sc4(long n, long a, long b, long c, long d) {
    register long x0 asm("x0") = a;
    register long x1 asm("x1") = b;
    register long x2 asm("x2") = c;
    register long x3 asm("x3") = d;
    register long x8 asm("x8") = n;
    asm volatile("svc #0" : "+r"(x0)
                 : "r"(x1), "r"(x2), "r"(x3), "r"(x8) : "memory");
    return x0;
}
static inline long sc3(long n, long a, long b, long c) {
    register long x0 asm("x0") = a;
    register long x1 asm("x1") = b;
    register long x2 asm("x2") = c;
    register long x8 asm("x8") = n;
    asm volatile("svc #0" : "+r"(x0)
                 : "r"(x1), "r"(x2), "r"(x8) : "memory");
    return x0;
}

static const u64 TARGET_VADDR = 0x2bb5e4UL;
static const u32 INSN_PACIBSP = 0xd503237f;
static const u32 INSN_MOV_W0_WZR = 0x2a1f03e0;
static const u32 INSN_RET = 0xd65f03c0;

static long slen(const char *s) { long n = 0; while (s[n]) n++; return n; }
static void msg(const char *s) { sc3(SYS_write, 2, (long)s, slen(s)); }
static void msg_hex(const char *tag, u64 v) {
    char b[96]; int i = 0;
    while (tag[i] && i < 64) { b[i] = tag[i]; i++; }
    for (int sh = 60; sh >= 0; sh -= 4) {
        int d = (int)((v >> sh) & 0xf);
        b[i++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
    }
    b[i++] = '\n';
    sc3(SYS_write, 2, (long)b, i);
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static u64 parse_hex(const char *p, const char **end) {
    u64 v = 0; int d;
    while ((d = hexval(*p)) >= 0) { v = (v << 4) | (u64)d; p++; }
    *end = p;
    return v;
}
static int contains(const char *line, long len, const char *needle) {
    long nl = slen(needle);
    if (nl == 0 || len < nl) return 0;
    for (long i = 0; i + nl <= len; i++) {
        long j = 0; while (j < nl && line[i + j] == needle[j]) j++;
        if (j == nl) return 1;
    }
    return 0;
}

static void flush_icache(void *start, void *end) {
    u64 ctr;
    asm volatile("mrs %0, ctr_el0" : "=r"(ctr));
    u64 linesz = 4UL << ((ctr >> 16) & 0xf);
    for (char *p = (char *)start; p < (char *)end; p += linesz)
        asm volatile("dc cvau, %0" :: "r"(p) : "memory");
    asm volatile("dsb ish" ::: "memory");
    for (char *p = (char *)start; p < (char *)end; p += linesz)
        asm volatile("ic ivau, %0" :: "r"(p) : "memory");
    asm volatile("dsb ish\n\tisb" ::: "memory");
}

static char maps_buf[262144];

__attribute__((constructor)) static void munch_rspatch_init(void) {
    msg("[RSPATCH] ctor start\n");
    long fd = sc4(SYS_openat, AT_FDCWD, (long)"/proc/self/maps", O_RDONLY, 0);
    if (fd < 0) { msg_hex("[RSPATCH] open maps fail r=", (u64)(-fd)); return; }
    long total = 0;
    while (total < (long)sizeof(maps_buf) - 1) {
        long n = sc3(SYS_read, fd, (long)(maps_buf + total), sizeof(maps_buf) - 1 - total);
        if (n <= 0) break;
        total += n;
    }
    sc3(SYS_close, fd, 0, 0);
    maps_buf[total] = 0;
    if (total <= 0) { msg_hex("[RSPATCH] read maps fail r=", (u64)(-total)); return; }

    u64 base = 0, exec_start = 0, exec_end = 0;
    const char *p = maps_buf, *endbuf = maps_buf + total;
    while (p < endbuf) {
        const char *eol = p;
        while (eol < endbuf && *eol && *eol != '\n') eol++;
        long ll = (long)(eol - p);
        if (contains(p, ll, "librender_service.z.so")) {
            const char *q = p, *ep;
            u64 st = parse_hex(q, &ep);
            if (ep != q && *ep == '-') {
                q = ep + 1;
                u64 en = parse_hex(q, &ep);
                if (ep != q && *ep == ' ' && ep + 6 <= eol) {
                    q = ep + 1; /* perms */
                    int rx = (q[0] == 'r' && q[2] == 'x');
                    q += 5; /* skip perms + space -> offset */
                    u64 off = parse_hex(q, &ep);
                    if (rx) { exec_start = st; exec_end = en; }
                    if (off == 0 && base == 0) base = st;
                }
            }
        }
        p = eol + (*eol ? 1 : 0);
    }
    if (!base) { msg("[RSPATCH] librender_service not in maps\n"); return; }
    msg_hex("[RSPATCH] base=", base);
    u64 addr = base + TARGET_VADDR;
    if (!(addr >= exec_start && addr + 8 <= exec_end)) {
        msg_hex("[RSPATCH] addr outside exec seg ", addr);
        msg_hex("[RSPATCH] exec_start=", exec_start);
        msg_hex("[RSPATCH] exec_end=", exec_end);
        return;
    }
    u32 *code = (u32 *)addr;
    if (code[0] != INSN_PACIBSP) {
        msg_hex("[RSPATCH] unexpected prologue first word=", (u64)code[0]);
        return;
    }
    u64 pg = addr & ~4095UL;
    long mr = sc3(SYS_mprotect, (long)pg, 4096, PROT_RWX);
    if (mr != 0) { msg_hex("[RSPATCH] mprotect rw fail r=", (u64)(-mr)); return; }
    code[0] = INSN_MOV_W0_WZR;
    code[1] = INSN_RET;
    flush_icache((char *)code, (char *)code + 8);
    sc3(SYS_mprotect, (long)pg, 4096, PROT_RX);
    msg("[RSPATCH] NotifyRpHgmFrameRate -> mov w0,wzr; ret OK\n");
}
