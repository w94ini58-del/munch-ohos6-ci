#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""arm64 共享库 16 KB ELF 对齐检查（离线可跑，对标官方 check_elf_alignment.sh）。

判据（Android 官方 16 KB 页大小兼容要求）：
  1. 每个 PT_LOAD 段 p_align >= 0x4000（2**14，16 KB）；
  2. GNU_RELRO 合规三选一：
       a. 程序头中不存在 GNU_RELRO；
       b. RELRO 结束地址 (VirtAddr + MemSiz) 整除 0x4000；
       c. RELRO 占据其所在 LOAD 段的整个 MemSiz（其后无可写 .data/.bss 共享尾页）。

注意：官方合规示例里 LOAD 段 p_offset / p_vaddr 并不强制整除 0x4000，
只要 p_align 达标且 offset/vaddr 低位一致即可；本脚本不做 offset/vaddr 整除判定。

用法：
  python3 check_elf_align.py <lib.so> [more.so ...]
  不带参数时检查默认产物 libmunch_nw.so。
退出码：全部 ALIGNED=0，任一 UNALIGNED=1。
"""
import subprocess
import sys
from pathlib import Path

PAGE = 0x4000
B = Path("/home/user/harmony-munch")
DEFAULT_SO = B / "build/bsp-munch/tools/libmunch_nw.so"


def _parse_lines(out: str):
    loads, relro = [], None
    for ln in out.splitlines():
        toks = ln.split()
        if not toks:
            continue
        if toks[0] == "LOAD":
            # Type Offset VirtAddr PhysAddr FileSiz MemSiz [Flg] Align
            loads.append(dict(
                off=int(toks[1], 16), va=int(toks[2], 16),
                fs=int(toks[4], 16), ms=int(toks[5], 16),
                al=int(toks[-1], 16)))
        elif toks[0] == "GNU_RELRO":
            relro = dict(va=int(toks[2], 16), ms=int(toks[5], 16))
    return loads, relro


def check(so: Path):
    p = subprocess.run(["readelf", "-lW", str(so)], capture_output=True, text=True)
    if p.returncode != 0:
        return False, [f"readelf 失败: {p.stderr.strip() or '非 ELF'}"]
    loads, relro = _parse_lines(p.stdout)
    problems = []
    if not loads:
        return False, ["未解析到 PT_LOAD 段"]
    for i, l in enumerate(loads):
        if l["al"] < PAGE:
            problems.append(f"LOAD #{i} p_align={l['al']:#x} < 0x4000")
    if relro is not None:
        end = relro["va"] + relro["ms"]
        cond_b = (end % PAGE) == 0
        host = next((l for l in loads if l["va"] == relro["va"]), None)
        cond_c = host is not None and host["ms"] == relro["ms"]
        if not (cond_b or cond_c):
            problems.append(
                f"GNU_RELRO 未 16K 收尾: end={end:#x} end%0x4000={end % PAGE:#x}, "
                f"同段后存在可写数据")
    return (len(problems) == 0), problems


def main(argv):
    targets = [Path(a) for a in argv[1:]] or [DEFAULT_SO]
    rc = 0
    for so in targets:
        if not so.exists():
            print(f"[SKIP] {so} 不存在")
            continue
        ok, problems = check(so)
        if ok:
            print(f"[ALIGNED] {so.name}")
        else:
            rc = 1
            print(f"[UNALIGNED] {so.name}")
            for prob in problems:
                print(f"    - {prob}")
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv))
