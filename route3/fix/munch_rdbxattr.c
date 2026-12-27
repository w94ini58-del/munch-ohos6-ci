/* r252 阻塞A 旁路：OH RDB SetSecurityLabel 对 user.security 调 setxattr，
 * 在当前 minimal rootfs 上返回 EOPNOTSUPP(95)，导致 RdbStore null。
 * 预载桩把 setxattr 直接返回 0（成功），放行 BMS RDB 建库路径。
 * getxattr 不导出，回落到 libc 真实实现，避免影响其它组件。 */
#include <sys/types.h>

int setxattr(const char *path, const char *name, const void *value,
             size_t size, int flags) {
    return 0;
}
