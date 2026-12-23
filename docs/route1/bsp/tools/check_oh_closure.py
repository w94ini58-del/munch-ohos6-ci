#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""OH 侧原生 .so 依赖闭包审计（G5，离线可跑）。

用途：消费侧 napi 原生库（libmunch_viewport.z.so）在 OH NDK 下链接产出后，
核对未定义符号是否全部落在 OH sysroot 库 / OH libc 基础符号内，
标记疑似 bionic / 宿主 Android 符号泄漏（§5.2 风险 2）。

用法：
  python3 check_oh_closure.py <libmunch_viewport.z.so>
  （不带参数时用相对脚本目录的默认产物路径）

判据：
  - OH 池：NDK sysroot arm64 全部 .so/.z.so 的导出定义符号；
  - libc 基础：OH musl/libc 导出（已在池内）；
  - LEAK：未定义符号既不在 OH 池，也不是 C/pthread 基础符号，需人工核对。
"""
import subprocess
import sys
from pathlib import Path

B = Path("/home/user/harmony-munch")
SYSROOT = B / "ohos-sdk-6.0/native/sysroot/usr/lib/aarch64-linux-ohos"

# C / POSIX / pthread 基础符号（OH musl 提供，即便未在池内导出也视为允许）
BASE_SYMS = {
    "calloc", "malloc", "free", "memcpy", "memset", "memmove", "strlen",
    "strerror", "strncmp", "strcmp", "close", "open", "read", "write",
    "socket", "connect", "bind", "listen", "accept", "sendmsg", "recvmsg",
    "sendto", "recvfrom", "setsockopt", "poll", "dup2", "unlink",
    "pthread_create", "pthread_detach", "pthread_join",
    "__errno_location", "__cxa_finalize", "__register_frame_info",
    "__deregister_frame_info", "__at_fini",
}


def dynsyms(so: Path):
    out = subprocess.run(["readelf", "-Ws", str(so)], capture_output=True,
                          text=True).stdout
    defs, und = set(), set()
    for ln in out.splitlines():
        f = ln.split()
        if len(f) < 8 or not f[0].endswith(":"):
            continue
        name = f[7].split("@")[0]
        if name in ("", "Name"):
            continue
        if f[6] == "UND":
            und.add(name)
        else:
            defs.add(name)
    return defs, und


def needed(so: Path):
    out = subprocess.run(["readelf", "-d", str(so)], capture_output=True,
                          text=True).stdout
    r = []
    for ln in out.splitlines():
        if "(NEEDED)" in ln:
            r.append(ln.split("[")[1].rstrip("]"))
    return r


def main():
    if len(sys.argv) > 1:
        so = Path(sys.argv[1])
    else:
        so = B / "build/bsp-munch/tools/libmunch_viewport.z.so"

    if not so.exists():
        print(f"[skip] 产物不存在: {so}（先按 G5 §8 备查命令链接 OH .so）")
        return 0

    _, und = dynsyms(so)
    neds = needed(so)

    pool = set()
    for lib in SYSROOT.glob("*.so"):
        pool |= dynsyms(lib)[0]
    for lib in SYSROOT.glob("*.z.so"):
        pool |= dynsyms(lib)[0]

    oh_ok = sorted(s for s in und if s in pool)
    base_ok = sorted(s for s in und if s not in pool and s in BASE_SYMS)
    leak = sorted(s for s in und if s not in pool and s not in BASE_SYMS)

    print(f"[1] {so.name}")
    print(f"    NEEDED: {', '.join(neds) if neds else '(无)'}")
    print(f"    未定义 {len(und)}：OH 库可满足 {len(oh_ok)}，C/pthread 基础 {len(base_ok)}，"
          f"疑似泄漏 {len(leak)}")
    for s in leak:
        print(f"    LEAK: {s}")

    return 1 if leak else 0


if __name__ == "__main__":
    sys.exit(main())
