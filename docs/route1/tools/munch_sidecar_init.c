/* SPDX-License-Identifier: Apache-2.0
 * munch_sidecar_init.c — munch 路线1 sidecar 引导骨架（按真机实测约束裁剪）
 *
 * 对照 dijun sidecar_init，按 munch 内核实测结果去除不可用项：
 *   - 共享宿主 PID/USER 命名空间（CONFIG_PID_NS/CONFIG_USER_NS 关闭，不可 unshare）
 *   - 仅独立挂载命名空间 unshare(CLONE_NEWNS) + MS_REC|MS_SLAVE
 *   - cgroup2 freezer 入组；不移植 BPF_CGROUP_DEVICE（CONFIG_CGROUP_DEVICE 未置）
 *   - 不挂 v1 /dev/frz、/dev/pids（munch 无此层级）
 *   - 存储桥后续接 MS_BIND / 普通 fuse；本骨架只建运行目录与 socket 目录
 *
 * 编译（离线 aarch64 工具链）：
 *   $CROSS-gcc -static -O2 -Wall -Wextra -Wno-format-truncation -o munch_sidecar_init munch_sidecar_init.c
 * 真机（root）：
 *   ./munch_sidecar_init --selftest        # 自测，不写系统目录
 *   ./munch_sidecar_init                   # 正式引导
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/syscall.h>
#include <unistd.h>

static const char *RUN_DIR   = "/data/virt_service/ipc_run";
static const char *CG2_ROOT  = "/sys/fs/cgroup";
static const char *CG2_GROUP = "munch-sidecar";

static void log_json(const char *op, int rc) {
    int e = errno;
    printf("{\"op\":\"%s\",\"rc\":%d,\"errno\":%d,\"err\":\"%s\"}\n",
           op, rc, e, rc == 0 ? "ok" : strerror(e));
    fflush(stdout);
}

/* 只对已存在的伪文件写，不带 O_CREAT/O_TRUNC（Enforcing 下避免 create/setattr DENY） */
static int write_pseudo(const char *path, const char *val, size_t len) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    int rc = write(fd, val, len);
    close(fd);
    return rc == (ssize_t)len ? 0 : -errno;
}

/* 步骤 1：独立挂载命名空间 + 私有 slave 挂载表 */
static int step_mount_ns(void) {
    int rc = unshare(CLONE_NEWNS);
    if (rc != 0) { log_json("unshare_NEWNS", -1); return -1; }
    log_json("unshare_NEWNS", 0);
    rc = mount(NULL, "/", NULL, MS_REC | MS_SLAVE, NULL);
    log_json("mount_slave", rc);
    return rc == 0 ? 0 : -1;
}

/* 步骤 2：入 cgroup2 freezer 组，保持解冻（熄屏冻结由 lease_ctl 后续写 freeze=1） */
static int step_cgroup2(void) {
    char grp[320], procs[320], freeze[320];
    snprintf(grp, sizeof(grp), "%s/%s", CG2_ROOT, CG2_GROUP);
    snprintf(procs, sizeof(procs), "%s/cgroup.procs", grp);
    snprintf(freeze, sizeof(freeze), "%s/cgroup.freeze", grp);

    int rc = mkdir(grp, 0755);
    if (rc != 0 && errno != EEXIST) { log_json("cgroup_mkdir", -1); return -1; }

    char pidbuf[32];
    int n = snprintf(pidbuf, sizeof(pidbuf), "%d\n", getpid());
    rc = write_pseudo(procs, pidbuf, (size_t)n);
    log_json("cgroup_procs", rc);
    if (rc != 0) return -1;

    rc = write_pseudo(freeze, "0\n", 2);
    log_json("cgroup_freeze_thaw", rc);
    return rc == 0 ? 0 : -1;
}

/* 步骤 3：运行目录 / socket 目录（后续 viewport/ime/相机 socket 落点） */
static int step_run_dirs(void) {
    struct stat st;
    if (stat(RUN_DIR, &st) != 0) {
        if (mkdir(RUN_DIR, 0755) != 0 && errno != EEXIST) {
            log_json("mkdir_run_dir", -1); return -1;
        }
    }
    log_json("run_dir", 0);
    return 0;
}

int main(int argc, char **argv) {
    int selftest = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--selftest") == 0) selftest = 1;
    }
    printf("{\"svc\":\"munch_sidecar_init\",\"pid\":%d,\"selftest\":%d}\n", getpid(), selftest);

    if (selftest) {
        /* 自测：不进真实 cgroup/目录，仅验证二进制可加载与参数解析 */
        printf("{\"selftest\":\"PASS\"}\n");
        return 0;
    }

    int fail = 0;
    if (step_mount_ns() != 0) fail = 1;
    if (step_cgroup2() != 0) fail = 1;
    if (step_run_dirs() != 0) fail = 1;

    printf("{\"sidecar\":\"ready\",\"fail\":%d}\n", fail);
    return fail ? 1 : 0;
}
