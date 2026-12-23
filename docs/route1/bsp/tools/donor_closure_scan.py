#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""donor 库之间 NEEDED 闭包扫描（离线，48 库基线）。

用途：对 audit-vyg 抽出的 aarch64 ELF，逐条列 NEEDED SONAME，核对是否落在已抽集内，
汇总未抽 SONAME（二级/三级深链缺口），供供体打包阶段按未定义符号裁剪。

用法：
  python3 donor_closure_scan.py [audit_dir]
  （默认 audit-vyg/system-lib64）

豁免基础库（OH musl 系，不列入缺口）：
  libc.so / libc++ / libc++.so / libm.so / libdl.so / librt.so / ld-musl /
  clang_rt / libc++_shared / libatomic / libunwind
"""
import subprocess
import sys
from pathlib import Path

B = Path("/home/user/harmony-munch")
DEFAULT = B / "donor-hmos/audit-vyg/system-lib64"

BASE_SONAMES = {
    "libc.so", "libc++.so", "libc++_shared.so", "libm.so", "libdl.so", "librt.so",
    "ld-musl-aarch64.so.1", "libatomic.so", "libunwind.so", "libclang_rt.so",
}


def needed(so: Path):
    out = subprocess.run(["readelf", "-d", str(so)], capture_output=True,
                         text=True).stdout
    r = []
    for ln in out.splitlines():
        if "(NEEDED)" in ln:
            r.append(ln.split("[")[1].rstrip("]"))
    return r


def main():
    audit = Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT
    libs = [p for p in audit.iterdir() if p.is_file()]
    have = {p.name for p in libs}

    missing = {}   # soname -> 引出它的库列表
    rows = []
    for lib in sorted(libs):
        neds = needed(lib)
        miss_here = []
        for n in neds:
            if n in BASE_SONAMES:
                continue
            if n in have:
                continue
            missing.setdefault(n, []).append(lib.name)
            miss_here.append(n)
        rows.append((lib.name, neds, miss_here))

    print(f"# donor 闭包扫描：{len(libs)} 库 @ {audit}\n")
    for name, neds, miss in rows:
        tag = f"  缺口: {', '.join(miss)}" if miss else "  闭环"
        print(f"- {name}\n    NEEDED: {', '.join(neds) if neds else '(无)'}{tag}")

    print("\n## 未抽 SONAME 汇总（去重，按引出次数）")
    for soname, users in sorted(missing.items(), key=lambda kv: -len(kv[1])):
        print(f"- {soname}  ← {len(users)} 库: {', '.join(users[:4])}"
              f"{' ...' if len(users) > 4 else ''}")

    print(f"\n合计未抽 SONAME：{len(missing)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
