/* r321: guard libutils Parcel::~Parcel against dangling/zeroed allocator vtable.
 * Freestanding (no libc / no NEEDED) preload for OH musl processes.
 */
typedef unsigned long u64;
typedef long s64;

static inline s64 sc4(long n, long a, long b, long c, long d) {
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    register long x8 __asm__("x8") = n;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3), "r"(x8) : "memory");
    return x0;
}

static int str_contains(const char *s, const char *needle) {
    for (; *s; s++) {
        const char *a = s, *b = needle;
        while (*a && *b && *a == *b) { a++; b++; }
        if (!*b) return 1;
    }
    return 0;
}

/* parse first mapping line of libutils.z.so: base = start - file_offset */
static int parse_maps_line(const char *line, u64 *base_out) {
    if (!str_contains(line, "libutils.z.so")) return 0;
    const char *p = line;
    u64 start = 0;
    int any = 0;
    while (1) {
        char c = *p;
        u64 v;
        if (c >= '0' && c <= '9') v = (u64)(c - '0');
        else if (c >= 'a' && c <= 'f') v = (u64)(c - 'a' + 10);
        else break;
        start = (start << 4) | v; any = 1; p++;
    }
    if (!any || *p != '-') return 0;
    /* fields: start-end perms offset dev inode path */
    int field = 0;
    u64 off = 0;
    while (*p && field < 4) {
        while (*p == ' ') p++;
        if (field == 2) {
            while (1) {
                char c = *p;
                u64 v;
                if (c >= '0' && c <= '9') v = (u64)(c - '0');
                else if (c >= 'a' && c <= 'f') v = (u64)(c - 'a' + 10);
                else break;
                off = (off << 4) | v; p++;
            }
        }
        while (*p && *p != ' ') p++;
        field++;
    }
    /* 只接受文件偏移 0 的首个 LOAD 映射：该映射起点即 ELF load bias */
    if (off != 0) return 0;
    *base_out = start;
    return 1;
}

static u64 resolve_real(void) {
    char buf[4096];
    char line[512];
    int li = 0;
    long fd = sc4(56 /*openat*/, -100, (long)"/proc/self/maps", 0 /*O_RDONLY*/, 0);
    if (fd < 0) return 0;
    long n;
    while ((n = sc4(63 /*read*/, fd, (long)buf, (long)sizeof(buf), 0)) > 0) {
        for (long i = 0; i < n; i++) {
            char c = buf[i];
            if (c == '\n') {
                line[li] = 0;
                u64 base = 0;
                if (parse_maps_line(line, &base)) {
                    sc4(57 /*close*/, fd, 0, 0, 0);
                    return base + 0x279ccUL;
                }
                li = 0;
            } else if (li < (int)sizeof(line) - 1) {
                line[li++] = c;
            }
        }
    }
    sc4(57, fd, 0, 0, 0);
    return 0;
}

static void log_guard(void) {
    long fd = sc4(56, -100, (long)"/data/local/tmp/parcel_guard.log",
                  0x441 /*O_WRONLY|O_CREAT|O_APPEND*/, 0666);
    if (fd >= 0) {
        static const char msg[] = "PARCEL_GUARD: dangling allocator vptr cleared\n";
        sc4(64 /*write*/, fd, (long)msg, (long)(sizeof(msg) - 1), 0);
        sc4(57, fd, 0, 0, 0);
    }
}

static u64 g_real;

void _ZN4OHOS6ParcelD2Ev(void *self) {
    if (!self) return;
    u64 *alloc = (u64 *)((char *)self + 88);
    if (*alloc && *(u64 *)(*alloc) == 0) {
        *alloc = 0;
        log_guard();
    }
    if (!g_real) g_real = resolve_real();
    if (g_real) ((void (*)(void *))g_real)(self);
}
