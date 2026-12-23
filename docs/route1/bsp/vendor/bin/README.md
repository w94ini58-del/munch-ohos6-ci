# 宿主特权服务清单（占位）

参照 dijun 在 `post-fs-data` 阶段拉起 `/vendor/bin/dijun_*`。路线 1 在 munch 的候选服务：

- `munch_ns_init`      —— 容器命名空间启动器（移植 dijun_anco_ns_init.c）
- `munch_sidecar_init` —— Bionic 侧车引导（移植 sidecar-runtime/dijun_sidecar_init.c）
- `munch_viewport_bridge` —— 视口 VSync/DMA-BUF/fence/触摸桥
- `munch_lease_ctl`    —— cgroup2 冻结/解冻租约

服务注册描述见 `profiles/xiaomi/munch/sidecar-services.cfg`（builder 注入 vendor init）。

注意：以上均需特权身份；stock 无 root 下无法由 shell 拉起（见 ROUTE1 计划 G1）。当前 root 通道已通（Magisk），
但特权服务持久拉起位仍需编进 vendor/system 镜像（builder 体系），不能由普通 shell 长期持有。
