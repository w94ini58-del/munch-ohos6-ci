# 实测面板节点：`qcom,mdss_dsi_j3s_37_02_0a_dsc_video`

来源：`munch-model.dtsi` 摊平后第 8113～8233 行（121 行），已用 cpp+dtc 实测可编译（见 `DTB-BUILD.md`）。
设备侧实测的 panel 串是 `xiaomi 37 02 0a VIDEO PANEL`，与这个节点完全对应。

## 关键参数（直接引原文，未换算）

| 属性 | 值 | 含义 |
|---|---|---|
| panel-name | `xiaomi 37 02 0a video mode dsc dsi panel` | 与设备上报一致 |
| panel-type | `dsi_video_mode` | **视频模式**，不是 cmd 模式 |
| bpp | `0x18` | 24bpp |
| width × height | `0x438` × `0x960` | 1080 × 2400 |
| framerate | `0x90` | 144 Hz |
| h-pulse / h-back / h-front | `0xc` / `0x2b` / `0x28` | 12 / 43 / 40 |
| v-pulse / v-back / v-front | `0x2` / `0x1a` / `0x1c` | 2 / 26 / 28 |
| dsc-version | `0x11` | DSC 1.1 |
| phy-timings | `[00 21 08 08 25 22 09 08 06 02 04 00 1b 18]` | DSI PHY 时序（14 字节）|
| bl-pmic-control-type | `bl_ctrl_wled` | 背光走 WLED，不是 PMIC |

## 两个需要注意的点

1. **144Hz**：归档 `PANEL-FACTS.md` 里写的是设备侧支持 60/90/120Hz。节点里 `0x90` = 144。两者不矛盾：
   `0x90` 是这个 timing 块的目标帧率，设备侧 mode 列表是另一回事。M2 自己搭 DRM 时以 **节点里的 timing 为准**，
   因为它才是厂商实际下发到面板的那一套。
2. **video 模式 + DSC**：路由 B 早期“先关 DSC 跑 60Hz”的方案对这个面板直接作废（video 模式下 DSC 是硬绑的）。

## 另：48 个面板节点里哪些是小米自己的

总计 48 个 `qcom,mdss_dsi_*` 节点，其中厂商模拟/参考面板（sim / nt35597 / sharp / sw43404 / trinity 等）占了大部分，
真正属于 munch 的变体是 `j*/k*/l*` 这一组，带 `mi,panel-id` 的有 13 个，例如：

- `j2_p2_1_42_02_0b_dsc_cmd`（panel-id `0x4a32 0x420201`）
- `j1s_42_02_0a_dsc_cmd`（`0x4a3153 0x420201`）
- `j3s_37_02_0a_dsc_video` ← **本机这片**

选屏逻辑仍是 vendor `dsi_display.c` 里 `request_firmware("dsi_prop")`，读不到就静默回落到 sim 面板（→ 黑屏不报错）。
