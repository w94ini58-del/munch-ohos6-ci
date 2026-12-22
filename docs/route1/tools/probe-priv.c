/* SPDX-License-Identifier: Apache-2.0
 * probe-priv.c — munch 路线1 特权/命名空间能力探针（stock Android shell, uid 2000）
 *
 * 目的：在不改动系统分区的前提下，逐项界定路线 1 容器启动器所需特权在 stock 机上到底卡在哪一层。
 * 每个检查在独立子进程内执行，失败不影响父进程与 shell；结果以 JSON 行打印：
 *   {"op":"<name>","rc":<0|-1>,"errno":<n>,"err":"<strerror>"}
 *
 * 编译（离线，aarch64 工具链）：
 *   $CROSS-gcc -static -O2 -Wall -Wextra -o probe-priv probe-priv.c
 * 上机（shell 或 fastboot boot 临时盘）：
 *   ./probe-priv > /data/local/tmp/probe-priv.json
 *
 * 注意：本探针只探测能力，不做任何持久化改动；创建的临时目录在子进程退出前清理。
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <sys/xattr.h>
#include <linux/capability.h>
#include <unistd.h>

static const char *g_tmpdir = "/data/local/tmp/munch-probe";

static void report(const char *op, int rc) {
    int e = errno;
    printf("{\"op\":\"%s\",\"rc\":%d,\"errno\":%d,\"err\":\"%s\"}\n",
           op, rc, e, rc == 0 ? "ok" : strerror(e));
    fflush(stdout);
}

/* 1) 当前 capability 位（CAP_SYS_ADMIN / CHROOT / CHOWN / MKNOD / SETUID / SYS_PTRACE） */
static int check_caps(void) {
    struct __user_cap_header_struct hdr = {.version = _LINUX_CAPABILITY_VERSION_3, .pid = 0};
    struct __user_cap_data_struct data[2] = {{0}};
    int rc = syscall(SYS_capget, &hdr, data);
    if (rc != 0) { report("capget", -1); return -1; }
    unsigned long eff = (unsigned long)data[0].effective | ((unsigned long)data[1].effective << 32);
    static const struct { const char *name; int bit; } caps[] = {
        {"CAP_SYS_ADMIN", CAP_SYS_ADMIN}, {"CAP_SYS_CHROOT", CAP_SYS_CHROOT},
        {"CAP_CHOWN", CAP_CHOWN},         {"CAP_MKNOD", CAP_MKNOD},
        {"CAP_SETUID", CAP_SETUID},       {"CAP_SYS_PTRACE", CAP_SYS_PTRACE},
    };
    for (size_t i = 0; i < sizeof(caps) / sizeof(caps[0]); ++i) {
        int on = (eff >> caps[i].bit) & 1UL;
        printf("{\"op\":\"%s\",\"effective\":%d}\n", caps[i].name, on);
    }
    fflush(stdout);
    return 0;
}

/* 2) unshare 各命名空间 */
static int check_unshare(const char *name, int flags) {
    int rc = unshare(flags);
    report(name, rc);
    return rc == 0 ? 0 : -1;
}

/* 3) binderfs 挂载（binderfs 内核支持 + 特权） */
static int check_binderfs(void) {
    mkdir(g_tmpdir, 0755);
    char mp[256]; snprintf(mp, sizeof(mp), "%s/binder", g_tmpdir);
    mkdir(mp, 0755);
    int rc = mount("binder", mp, "binder", 0, NULL);
    report("mount_binderfs", rc);
    if (rc == 0) umount2(mp, UMOUNT_NOFOLLOW);
    return rc == 0 ? 0 : -1;
}

/* 3b) 私有 binderfs 节点枚举：rdev / 权限位 / SELinux 类型（getxattr security.selinux） */
static int check_binderfs_nodes(void) {
    char mp[256]; snprintf(mp, sizeof(mp), "%s/binderp", g_tmpdir);
    mkdir(g_tmpdir, 0755); mkdir(mp, 0755);
    int rc = mount("binder", mp, "binder", 0, NULL);
    report("mount_binderfs_private", rc);
    if (rc != 0) return -1;
    DIR *d = opendir(mp);
    if (d == NULL) { umount2(mp, UMOUNT_NOFOLLOW); rmdir(mp); return -1; }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char path[320]; snprintf(path, sizeof(path), "%s/%s", mp, de->d_name);
        struct stat st;
        if (lstat(path, &st) != 0) continue;
        char ctx[128];
        ssize_t cx = getxattr(path, "security.selinux", ctx, sizeof(ctx) - 1);
        if (cx > 0) ctx[cx - 1] = 0; else ctx[0] = 0;
        printf("{\"op\":\"binderfs_node\",\"name\":\"%s\",\"rdev\":%u,%u,\"mode\":%o,\"selinux\":\"%s\"}\n",
               de->d_name, major(st.st_rdev), minor(st.st_rdev), st.st_mode & 0777, ctx);
    }
    closedir(d);
    fflush(stdout);
    umount2(mp, UMOUNT_NOFOLLOW);
    rmdir(mp);
    return 0;
}

/* 4) bind-mount + pivot_root 可行性 */
static int check_bind_pivot(void) {
    char src[256], dst[256], oldroot[256];
    snprintf(src, sizeof(src), "%s/src", g_tmpdir);
    snprintf(dst, sizeof(dst), "%s/dst", g_tmpdir);
    snprintf(oldroot, sizeof(oldroot), "%s/oldroot", g_tmpdir);
    mkdir(src, 0755); mkdir(dst, 0755); mkdir(oldroot, 0755);
    int rc = mount(src, dst, NULL, MS_BIND | MS_REC, NULL);
    report("mount_bind", rc);
    if (rc != 0) return -1;
    rc = syscall(SYS_pivot_root, dst, oldroot);
    report("pivot_root", rc);
    umount2(oldroot, UMOUNT_NOFOLLOW);
    return rc == 0 ? 0 : -1;
}

/* 5) cgroup2 freezer 写权限 */
static int check_cgroup2(void) {
    const char *base = "/sys/fs/cgroup";
    char dir[320], freeze[320];
    snprintf(dir, sizeof(dir), "%s/munch-probe", base);
    snprintf(freeze, sizeof(freeze), "%s/cgroup.freeze", dir);
    int rc = mkdir(dir, 0755);
    if (rc != 0 && errno != EEXIST) { report("cgroup_mkdir", -1); return -1; }
    int fd = open(freeze, O_WRONLY | O_CLOEXEC);
    if (fd < 0) { report("cgroup_freeze_open", -1); return -1; }
    rc = write(fd, "1", 1);
    close(fd);
    report("cgroup_freeze_write", rc == 1 ? 0 : -1);
    rmdir(dir);
    return rc == 1 ? 0 : -1;
}

/* 6) chown 到 root:1000（容器隔离目录要求） */
static int check_chown(void) {
    char d[256]; snprintf(d, sizeof(d), "%s/chown", g_tmpdir);
    mkdir(d, 0755);
    int rc = chown(d, 1000, 1000);
    report("chown_root_graphics", rc);
    return rc == 0 ? 0 : -1;
}

/* 7) /dev/fuse 打开（FUSE passthrough 存储前置） */
static int check_dev_fuse(void) {
    int fd = open("/dev/fuse", O_RDWR | O_CLOEXEC);
    int rc = fd < 0 ? -1 : 0;
    report("open_dev_fuse", rc);
    if (fd >= 0) close(fd);
    return rc == 0 ? 0 : -1;
}

/* 8) 已知 GPU 节点（对照裸 PID1 超时结论） */
static int check_dev_kgsl(void) {
    int fd = open("/dev/kgsl-3d0", O_RDWR | O_CLOEXEC);
    int rc = fd < 0 ? -1 : 0;
    report("open_kgsl", rc);
    if (fd >= 0) close(fd);
    return rc == 0 ? 0 : -1;
}

static int f_newns(void)  { return check_unshare("unshare_NEWNS", CLONE_NEWNS); }
static int f_newnet(void) { return check_unshare("unshare_NEWNET", CLONE_NEWNET); }
static int f_newpid(void) { return check_unshare("unshare_NEWPID", CLONE_NEWPID); }
static int f_newuser(void){ return check_unshare("unshare_NEWUSER", CLONE_NEWUSER); }

typedef int (*check_fn)(void);
static const struct { const char *tag; check_fn fn; } checks[] = {
    {"caps",          check_caps},
    {"unshare_newns", f_newns},
    {"unshare_newnet",f_newnet},
    {"unshare_newpid",f_newpid},
    {"unshare_newuser",f_newuser},
    {"binderfs",      check_binderfs},
    {"binderfs_nodes",check_binderfs_nodes},
    {"bind_pivot",    check_bind_pivot},
    {"cgroup2",       check_cgroup2},
    {"chown",         check_chown},
    {"dev_fuse",      check_dev_fuse},
    {"dev_kgsl",      check_dev_kgsl},
};

int main(void) {
    mkdir(g_tmpdir, 0755);
    printf("{\"probe\":\"munch-priv\",\"pid\":%d}\n", getpid());
    for (size_t i = 0; i < sizeof(checks) / sizeof(checks[0]); ++i) {
        pid_t pid = fork();
        if (pid == 0) { checks[i].fn(); _exit(0); }
        if (pid > 0) { int st; waitpid(pid, &st, 0); }
    }
    rmdir(g_tmpdir);
    return 0;
}
