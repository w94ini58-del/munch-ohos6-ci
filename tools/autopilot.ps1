# autopilot.ps1 —— 已迁回本机存放（勿用仓库版）

真正的无人值守脚本在：

```
C:\Users\Admin\munch-flash\routeb\autopilot.ps1        # v2，当前在用
C:\Users\Admin\munch-flash\routeb\autopilot.old.ps1    # v1，仅存档
```

为什么不放仓库：v2 的串口自适应、失联自愈、panic 重启等待都是现场调出来的，
两边放会不一致（仓库版曾被 one-liner 拉到本地把闸改回旧逻辑，已踩磨）。

启动（PC 上）：

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File C:\Users\Admin\munch-flash\routeb\autopilot.ps1
```

v2 与 v1 的关键差异：

| 项 | v1 | v2 |
|---|---|---|
| 闸 | 等 `dtb-list.txt`（release 里已无此文件）→ 永远不推 | 认 `status.txt` 首行 OK + `latest.txt` 的 sha256 |
| 串口 | 写死 COM4，不在就整轮白抓 | 自动挑可用里编号最大的口；无口则记一行继续 |
| 失联 | 直接停产等人工 | `adb kill-server` 重枚举 + 等 `panic=300` 自重启，30 分钟内自愈 |
| 重试 | 同 sha 最多 2 次 | 最多 3 次，每次结果写 `logs\<tag>-summary.json` |
| 拿人 | 硬停 | 只落 `routeb\NEEDS-HUMAN.txt`，不阻塞 |
