# SELinux delta 占位

参照 dijun：独立最小权限域（如 `dijun_anco_ns_init` / `dijun_sidecar_init` / `dijun_ddgr_seed`），
零 capability、不并入宽泛 domain；用 `.cil` 片段随镜像编译。占位骨架见 `munch_sidecar.cil`。
munch 需先在线采集现有域与 neverallow 约束，再生成最小授权（socket/节点/目录/cgroup）。
