# PaeoniaOS ril-bridge 可移植性拆解

来源：`PaeoniaOS-Devices/xiaomi-xring-o1-bsp` 的 `common/ril-bridge/`（3.4MB）。
这是目前唯一公开的、成体系的「OpenHarmony telephony ↔ 高通/联发科系 qcril」桥实现。

## 结构（实测）

```
ril-bridge/
├── src/ril/
│   ├── dijun_ril_vendor.c        8375 行  ← OH 侧 musl 插件（libdijun_ril_vendor.z.so）
│   ├── dijun_ril_bridge.cpp     26638 行  ← bionic 侧桥（连 mtkfusionrild）
│   ├── hril_dijun_abi.h          1557 行  ← HRil*Ops 六张表的 ABI
│   └── ril_wire_protocol.h        747 行  ← 线协议 opcode 表
├── src/clatd/                    1077 行  ← 464XLAT，纯网络层，与 SoC 无关
├── tests/                          30 个   ← 每个都是修过的真 bug（VoNR/VoWiFi/5G SA/SMS over IP…）
└── configs/ scripts/ tools/ euicc-lpa/
```

合计 38,394 行，无一行 qcril/qualcomm 字样。

## 架构（关键，可直接抄）

```
OH 用户态（musl）                          Android vendor（bionic）
┌────────────────────────┐                ┌──────────────────────────┐
│ riladapter_host        │                │ dijun_ril_bridge         │
│  └ libhril_hdf.z.so    │                │  ├ dlopen libbinder_ndk  │
│     └ RilInitOps       │  unix socket   │  ├ Bn*Response/Indication│
│        └ 我们的 vendor │◄──SEQPACKET───►│  └ IRadio V3 / IRadioIms │
│          RIL 插件 .so  │  24B 帧头       │        │                 │
│          (实现 HRil*)  │  slotId=0/1    │        ▼                 │
└────────────────────────┘                │  mtkfusionrild (qcril)   │
                                          └──────────────────────────┘
```

## 对 munch 的可移植性

| 部件 | 可移植性 | 说明 |
|---|---|---|
| 线协议 + opcode 表（747 行） | ★★★ 直接抄 | 纯自定义 IPC，与硬件无关 |
| `HRil*Ops` ABI 头（1557 行） | ★★★ 直接抄 | OH 侧 ABI，换设备不用改；这是最难逆向的部分（注释里带 donor `libril_vendor` 偏移 0x31378 等实证） |
| OH 侧插件的表分发骨架 | ★★☆ 改接线 | 以 `HRilModem/Sim/Network/Data/Sms/Call` 六张表为入口，munch 只需换后端调用 |
| bionic 侧桥（26638 行） | ★★☆ 改服务名 | `mtkfusionrild` 出现 13 次、`IRadioIms` 14 次，其余是通用 AIDL + netlink/路由/CLAT 管道；munch 换成自己的 qcril 服务名 + 标准 `IRadio` AIDL |
| MTK AT 引擎（`/dev/wwanD0AT`） | ☆ 弃用 | 高通侧走 QMI，不需要 AT 引擎 |
| VoNR/VoWiFi 的 MTK 扩展 | ☆ 重写 | MTK 的 IRadioIms V2 语义是私有的；高通侧对应 `IQtiRadio` / IMS AIDL |
| `tests/` 30 个用例 | ★★★ 当行为规格 | 每个文件对应一个真实故障（5G SA VoNR 恢复、SMS over IP、PDP IPv6 DNS 回填、双卡压力…） |
| `clatd`（1077 行） | ★★★ 直接抄 | 464XLAT，运营商 IPv6-only 场景必需 |

## 结论

- **不是死结，是工程量。** 框架（协议 + ABI + 桥骨架 + tests + clatd）约 3.2 万行可复用；
  剩下的是把 MTK 后端换成高通：服务名、vendor 扩展、QMI 侧差异。
- **决定性事实**：OH 的 telephony 栈接受厂商 RIL 插件 .so（`libhril_hdf.z.so` → `RilInitOps`），
  插入点和 Android 的 `libril` 同构。munch 侧不需要改 OH 框架，只需要写插件。
- **代价**：他们为此写了 3.9 万行 + 30 个回归用例。按比例估，munch 上做到通话可用是**人月级**，
  不是周级。所以在路线 B 里它排在 M5，前置是 M2（显示）和 M3（用户态挂载）。
- **反面证据**：munch 当前 vendor 是 Android 13 世代（`ro.vendor.build.version.sdk=30`，
  `ro.vendor.build.version.release=13`，与 system 的 sdk 37 互为代差），qcril 侧的 AIDL 版本
  需要先实测确认（`RIL_register: RIL version 15` 是 RIL 常量，不等于 AIDL 版本）。
