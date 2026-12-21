# munch-ohos6-ci

Redmi K40S（`munch` / SM8250-AC）跑 OpenHarmony 6.x 的**路线 B** 构建骨架。

路线 A（LineageOS 4.19.325 + 逆向华为 donor 固件）已在 `munch-hmos-kernel` / STAGE1 归档中封存：
内核启动、点屏、触控、串口、最小用户态、loop+erofs、华为 init 当 PID1、hilogd 全部拿到，
**断点是 samgr 常驻失败**（`set context fail!` → exit 255），根因是 OH 标准系统四分区模型
（system 1.6GB 挂 `/usr` + vendor 512MB）塞不进 128MB 单 boot 镜像，且 4.19 低于 OH 基线。

本仓只做路线 B：**不动分区表、Android 不废、只用 `fastboot boot`**。

## 已核实的硬件事实（2026-12-21 实测）

| 项 | 值 | 来源 |
|---|---|---|
| bootloader | `unlocked:yes`，`variant:SM8 UFS`，`current-slot:a`，`slot-count:2` | `fastboot getvar all` |
| `fastboot boot` | **可用**（12-18~12-19 已推 56 个镜像，靠 COM4 串口 115200 枚举判定内核起来） | `munch-flash/auto.ps1` 实测 |
| boot / vendor_boot / dtbo | 192MB / 96MB / 32MB | `fastboot getvar partition-size` |
| super | 8.50 GiB 总，已用 5.90 GiB，**空闲 2,787,160,064 B = 2.60 GiB** | `lpdump` |
| 面板 | DSI-1、1080×2400、60/90/120Hz、OLED、`dtbo_idx=1`；12 个变体靠 OTP 选，`panel-id` 首字段 ASCII `J2` | `dumpsys display` + dtbo 反解 |
| 选屏机制 | 不靠 `qcom,dsi-default-panel`（那是 `sim_video`），靠 `CONFIG_DSI_PARSER` → `request_firmware("dsi_prop")`；读不到则**静默回落仿真面板 → 黑屏不报错** | `dsi_display.c:5567`、`konadispconf.h:12` |
| 块设备 | `/dev/block/by-name/` 不存在；真实路径 `/dev/block/platform/soc/1d84000.ufshc/by-name/`；shell 无权限 `dd` 读取 | 实测 |

## 铁律

1. **只用 `fastboot boot`，永远不 `fastboot flash`。** 分区一个字节都不写，回滚 = 长按电源。
2. 每轮 boot 失败可能吃一次人工长按（历史 6 次），批量试错按 2~3 轮一检查设计。
3. 工具链/内核头/产物全落持久卷 `/home/user/harmony-munch/{toolchain,hdr,build}`，不许 `/tmp`。
4. 面板 dtsi 不重写：12 个 `qcom,mdss_dsi_*_dsc_*` 节点全带进 dtb，交给 `dsi_prop` 自己认。

## 路线 B 技术栈

```
OpenHarmony 6.x 标准系统（system/vendor 走 erofs，loop 挂 super 空闲区）
  + Linux 6.6 / 6.12（mainline + qcom sm8250 DTS）
  + Mesa freedreno（Adreno 650，上游支持良好）
  + OH 官方 display HDI（不自己写驱动）
  + cmdline: ohos.required_mount.* 指向 loop 设备
```

## CI 边界（重要）

- **能编**：arm64 内核（mainline qcom / 4.19 基线）、dtb、boot 镜像打包、erofs 打包。
- **不编**：OpenHarmony 全量源码（需要 ~100GB 磁盘 + 16 核 + 数小时，免费 runner 跑不动）。
  OH 用户态走预编译镜像（donor 提取或 OpenHarmony 官方 release）。

## 工作流

| 文件 | 作用 |
|---|---|
| `.github/workflows/kernel.yml` | mainline 6.6 qcom + 4.19 kona 基线，一天两次/手动，出 Image + dtbs |
| `tools/mk-loop-image.sh` | 把 stage2 用户态树打成可挂 super 空闲区的 erofs loop 镜像 |
| `docs/ROUTE-B-PLAN.md` | 决策、开放问题、里程碑 |
| `docs/RIL-BRIDGE-NOTES.md` | PaeoniaOS `ril-bridge`（3.9 万行）可移植性拆解 |

## 关联材料

- 路线 A 归档：`munch-hmos-STAGE1-20261219.tar.gz`（126MB / 1280 文件）
- 上机现场：`C:\Users\Admin\munch-flash\`（56 个 boot-vNN.img、autopilot.log、judge.ps1）
- 旧 4.19 CI：`w94ini58-del/munch-hmos-kernel`
