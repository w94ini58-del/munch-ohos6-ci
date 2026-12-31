/* r476: tmpfs (/ohos/data) on munch 4.19 kernel lacks CONFIG_TMPFS_XATTR.
 * OHOS RDB SetSecurityLabel() writes xattr "user.security" (s1..s4); setxattr()
 * returns EOPNOTSUPP on tmpfs, which RdbStoreImpl maps to E_CONFIG_INVALID_CHANGE
 * (JS 14800017 "StoreConfig is changed."). That blocks both SettingsData and
 * SceneBoard RdbStoreHelper (235 retry loops in r475). Pretend user.security
 * label writes succeed; forward all other setxattr calls via raw syscall.
 * Loaded via appspawn LD_PRELOAD so every app child inherits it. */
typedef unsigned long size_t;
static int is_user_security(const char *n) {
    static const char k[] = "user.security";
    int i = 0;
    if (!n) return 0;
    while (k[i]) { if (n[i] != k[i]) return 0; i++; }
    return n[i] == 0;
}
static long raw_setxattr(long nr, long a0, long a1, long a2, long a3, long a4) {
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    register long x3 __asm__("x3") = a3;
    register long x4 __asm__("x4") = a4;
    register long x8 __asm__("x8") = nr;
    __asm__ volatile("svc #0" : "+r"(x0)
                     : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x8) : "memory");
    return x0;
}
int setxattr(const char *path, const char *name, const void *value, size_t size, int flags) {
    if (is_user_security(name)) return 0;
    return (int)raw_setxattr(5, (long)path, (long)name, (long)value, (long)size, (long)flags);
}
int lsetxattr(const char *path, const char *name, const void *value, size_t size, int flags) {
    if (is_user_security(name)) return 0;
    return (int)raw_setxattr(6, (long)path, (long)name, (long)value, (long)size, (long)flags);
}
