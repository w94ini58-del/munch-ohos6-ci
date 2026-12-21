#!/usr/bin/env python3
"""把 flatten-overlay.py 吐出的 munch-model.dtsi 修成 dtc 能吃的形式，并编出 overlay dtbo。

背景（2026-12-21 实测）：flatten 产物直接用 dtc 编是编不过的，三个坑：
  1. 属性值里的 true / false —— dtc 不认这两个关键字（不是 C）。
     `xxx = true` 变布尔属性 `xxx;`；`xxx = false` 整行删掉。
  2. `#address-cells = true` 这类 —— 名字以 # 开头，单元素属性按 1 处理，改成 `<0x1>`。
  3. `qcom,fv-max-uv = "D\\";` —— flatten 把字节数组当字符串转义了，
     反斜杠不配对直接语法错误。这类行注掉（都是厂商充电调叁，不修不影响编译与面板）。

另外 dtc 原生只认 `/include/`，不认 cpp 的 `#include`，所以先过一个 cpp。

用法：
  python3 tools/fix-flatten.py <in.dtsi> <out-clean.dtsi>
  # 然后：
  printf '/dts-v1/;\n/plugin/;\n#include "out-clean.dtsi"\n' > ov.dts
  cpp -nostdinc -undef -x assembler-with-cpp ov.dts > pre.dts
  dtc -@ -I dts -O dtb -o munch-overlay.dtbo pre.dts
"""
import re
import sys


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    src, dst = sys.argv[1], sys.argv[2]
    lines = open(src, encoding='utf-8').read().splitlines(True)
    out, stats = [], {'bool': 0, 'hash': 0, 'drop': 0, 'esc': 0}
    for l in lines:
        m_hash = re.match(r'^(\s*)(#[A-Za-z0-9_,.\-]+)\s*=\s*true\s*;\s*$', l)
        if m_hash:
            out.append(f'{m_hash.group(1)}{m_hash.group(2)} = <0x1>;\n')
            stats['hash'] += 1
            continue
        m_bool = re.match(r'^(\s*)([A-Za-z0-9_,.\-]+)\s*=\s*true\s*;\s*$', l)
        if m_bool:
            out.append(f'{m_bool.group(1)}{m_bool.group(2)};\n')
            stats['bool'] += 1
            continue
        m_false = re.match(r'^\s*#?[A-Za-z0-9_,.\-]+\s*=\s*false\s*;\s*$', l)
        if m_false:
            stats['drop'] += 1
            continue
        m_esc = re.match(r'^\s*#?[A-Za-z0-9_,.\-]+\s*=\s*"[^"]*\\[^"]*";\s*$', l)
        if m_esc:
            out.append(f'/* 转义异常已注掉: {l.strip()} */\n')
            stats['esc'] += 1
            continue
        out.append(l)
    open(dst, 'w', encoding='utf-8').writelines(out)
    print('修复统计:', stats)
    print('输出:', dst)
    return 0


if __name__ == '__main__':
    sys.exit(main())
