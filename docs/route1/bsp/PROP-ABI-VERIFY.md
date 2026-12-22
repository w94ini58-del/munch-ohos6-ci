# bionic 属性区 ABI 复核（本机 A17 libc.so）

> 目的：dijun 参照的 `dijun_prop_area.c` 常量原先按 OS4.0.5.0 bionic 复刻；本表在**本机 A17（SDK 37）**
> devlibs libc.so 上反汇编复核，确认 magic/version 等 ABI 常量是否与本机一致，避免照搬旧常量。

## 被测 libc

| 项 | 值 |
|---|---|
| 路径 | `build/hybris/devlibs/system/lib64/libc.so`（rd-probe 副本同 BuildID） |
| 架构 | ELF 64-bit aarch64，`not stripped`，1332472B |
| BuildID | `48c4b18304acf519b26457ccbc3d435f` |
| 出厂指纹 | `Redmi/munch/munch:17/CP2A.260605.016/OS4.0.31.0.XEOCNXM:user/release-keys` |

## 入口与调用链

- `__system_property_area_init` @ `0x998c0` → `SystemProperties::AreaInit(const char*, bool*)` @ `0x7a8c8`。
- `prop_area::map_prop_area` @ `0x79fb4`；只读映射校验 `prop_area::map_fd_ro` @ `0x79e04` 起。
- 公开符号齐全：`__system_property_area_init/serial/find/get/read/...`，无 dijun 私有 `__properties__` 符号。

## 已复核常量（与本机 libc 一致 ✓）

反汇编 `prop_area::map_fd_ro`（`0x79f7c–0x79fa0`）：

| 常量 | dijun 头文件值 | 本机 libc 反汇编 | 结论 |
|---|---|---|---|
| magic | `0x504f5250`（"PROP"） | `mov w9,#0x5250; movk w9,#0x504f,lsl#16`，@ header+8 比较 | ✓ 一致 |
| version | `0xfc6ed0ab` | `mov w9,#0xd0ab; movk w9,#0xfc6e,lsl#16`，@ header+12 比较 | ✓ 一致 |

头布局：`+0` serial/保留，`+8` magic(uint32)，`+12` version(uint32)，其余字段在 AreaInit 构造器内写。

## 待构造合成属性区时再确认

- `DIJUN_PROP_AREA_SIZE` 512K、`HEADER_SIZE` 128、`VALUE_MAX` 92、`INIT_USED` 0x70（root prop_bt 20B + dirty_backup 92B）。
- 这些是 dijun 合成属性区**内部仿真布局**（trie 根节点/PropertyEntry/脏备份），由 sidecar 自身的
  property_service 处理器内部消费，不是 bionic 读取的外部盘头；落地合成区时按 `dijun_prop_area.c` 注释偏移自检即可。

## 结论

本机 A17 bionic 校验属性区所认的 **magic/version 与 dijun 参照常量一致**（`0x504f5250 / 0xfc6ed0ab`），
可沿用 `dijun_prop_area.h`；面积/头长/值长/初始占用属 dijun 内部仿真布局，随合成区构造按源码偏移自检。
