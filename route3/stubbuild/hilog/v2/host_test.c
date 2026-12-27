#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "munch_hilog_v2.c"

static void t(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    char m[512];
    render_msg(m, sizeof(m), fmt, ap);
    printf("[%s]\n", m);
    va_end(ap);
}
int main(void) {
    t("[%{public}s:%{public}d]", "com.ohos.sceneboard", 42);
    t("GetEntryHapModuleInfo failed moduleName=%{public}s", "phone_sceneboard");
    t("null ptr=%{public}s", (const char *)0);
    t("hex %{public}p", (void *)0xdeadbeef);
    t("num %{public}u and %{public}ld", 7u, 100L);
    t("unmatched %q and %{public}s", "x");
    return 0;
}
