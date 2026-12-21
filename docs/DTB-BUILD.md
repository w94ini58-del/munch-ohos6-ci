# munch 设备树：从摊平片段到可编译 overlay（实测通）

目标：把 `flatten-overlay.py` 从 `dtbo.img` 反推出的 `munch-model.dtsi`（814KB、135 个顶层片段）
变成 dtc 能编的东西。**2026-12-21 已跑通，产物 `munch-overlay.dtbo` 388KB。**

## 三个必须修的坑

| # | 现象 | 原因 | 处理 |
|---|---|---|---|
| 1 | `syntax error` 抇在 `bias-disable = true;` | dtc 没有 `true`/`false` 关键字 | `= true` 变布尔属性；`= false` 删行（48 处） |
| 2 | `#size-cells = true` | 同上，但名字带 `#` 不能当布尔 | 改成 `<0x1>`（5 处） |
| 3 | `qcom,fv-max-uv = "D\";` | flatten 把字节数组当字符串转义，反斜杠不配对 | 注掉（1 处，充电调叁，不影响编译） |

还有一个容易踩的：**dtc 不认 cpp 的 `#include`**，只认它自己的 `/include/`，
而 `/include/` 又要求被包含文件是完整 dts（头标志冲突）。所以 Fragment 文件必须先过 cpp。

## 完整命令

```bash
python3 tools/fix-flatten.py munch-model.dtsi munch-model.clean.dtsi
printf '/dts-v1/;\n/plugin/;\n#include "munch-model.clean.dtsi"\n' > munch-overlay.dts
cpp -nostdinc -undef -x assembler-with-cpp munch-overlay.dts > pre.dts
dtc -@ -I dts -O dtb -o munch-overlay.dtbo pre.dts
```

## 跑通后的实测数据

- `munch-overlay.dtbo` = 388,330 B，186 个 fragment
- 带 `mi,panel-id` 的面板节点 13 个，名字形如
  `qcom,mdss_dsi_j2_p2_1_42_02_0b_dsc_cmd`、`qcom,mdss_dsi_j1s_42_02_0a_dsc_cmd`
- 带 `compression-mode = "dsc"` 的节点 88 个 → **DSC 是硬要求**，去掉就点不亮
- 473 条 dtc Warning，全是 `reg_format`（overlay 里的 `reg` 长度和父节点 cells 不匹配），
  对 overlay 无意义，不影响产物

## 对路线 B 的含义（重要）

`fastboot boot` 用的是 boot.img header v3，**头部里没有 dtb 字段**；
内核最终拿到的设备树是 bootloader 从 `dtbo_a` 分区挑的**原厂 munch dtb**。
所以：

- M1（内核起来 + 串口出日志 + init 跑完）**不需要**上面这个 dtb，靠 earlycon 硬地址就能验证
- 要让面板/GPU 真起来，得换 `dtbo` 分区内容 —— 这已经越过了“不动分区”的硬约束，
  属于 M2 的一次写操作，必须先 `lpdump` 存档 + 演练回滚
- 上游 sm8250 的 base dts（如 `sm8250-xiaomi-umi.dts`）里没有 `sde_dsi_active`、`spmi_bus`
  这些厂商 label，所以这份 overlay **不能**直接用 `fdtoverlay` 合到上游 dtb 上，
  只能当“参数源”（拿面板时序/DSC 参数/regulator 配置）
