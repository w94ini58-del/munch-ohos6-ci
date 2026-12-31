# Route 3 阶段状态 — r476（Redmi K40S / munch）

形态不变：自编 `boot.img` 裸 PID1 启动独立 OpenHarmony 用户态，只复用 Android 4.19.325 内核与
KGSL/ION/msm_drm 驱动；`fastboot boot` 免写盘，原厂 Android 分区未改。

## r297 之后已合并进源码的关键修复

- **系统库/沙箱目录补齐**：root overlay 注入 `libclang_rt.ubsan_minimal.so` 与 HAP NAPI 库；
  `/data/storage/el{1..5}/...`、`/data/app/el*/0/...` 预创建并放开写权限，修复 appspawn
  sandbox bind 失败和 ThemeService/SceneBoard `createDirRecur` EACCES。
- **SettingsData 注入**：cust-full 的 `/system/app` 不含 `SettingsData.hap`，改为由 initramfs 的
  `munchlib/settingsdata.hap` 注入 root overlay 上层，让 BMS 首启扫描安装。
- **Animatronix 注入**：注入 `animatronix.hsp`、`animatronix_minimize.hsp` 与
  `animatronix-default-signed.hsp`，解决 SceneBoard `CheckDependency 8519727`。
- **Hds HSP 注入（r475）**：SceneBoard `SceneBoard_ThemeComponent` 依赖
  `com.huawei.hmos.hdscomponent/HdsAestheticComponent`，cust-full 缺失；从 donor 注入
  `HdsAestheticComponent.hsp`、`HdsComponent.hsp`、`HdsAesthetic.hsp` 到
  `/system/app/appServiceFwk/HdsComponent/`，并注入 `agentKitHsp.hsp` 到 `AIEngineHsp/`。
  donor `app_service_fwk_install_list.json` 已确认会安装这两个目录。
- **RDB 14800017 修复（r476）**：
  - 现场现象：r475/r481 日志里 SettingsData 反复
    `createRdbStoreWithAreaMode catch error, code: 14800017, message: StoreConfig is changed.`，
    对应 native `E_CONFIG_INVALID_CHANGE`。
  - 根因：`SecurityPolicy::SetSecurityLabel()` 调用
    `SecurityLabel::SetSecurityLabel(path, "s1".."s4")`，向数据库文件写 xattr `user.security`。
    munch 4.19.325 内核虽然启用了 `CONFIG_TMPFS_XATTR=y`，但 `mm/shmem.c` 的
    `shmem_xattr_handlers[]` 只注册 `security.*` 与 `trusted.*`，没有 `user.*` handler；
    `/ohos/data` 是 tmpfs，因此 `setxattr("user.security", ...)` 返回 `EOPNOTSUPP`。
  - 修复：新增 `stubbuild/xattr/munch_xattr_stub.c`，导出 `setxattr`/`lsetxattr`：
    `name == "user.security"` 时直接返回 0；其他 name 走 aarch64 原始 syscall（5/6）。
    通过 `route3/patches/initcfg/appspawn.cfg` 的 `LD_PRELOAD` 首项注入所有 app 子进程。
  - 离线确认：donor `system/lib64/platformsdk/libnative_rdb.z.so` 动态导入 `setxattr`/`getxattr`
    且为 `R_AARCH64_JUMP_SL`，可被 `LD_PRELOAD` 拦截；`SecurityLabel::SetSecurityLabel`
    在 `getxattr` 失败后会直接走到 `setxattr`，stub 返回 0 即判定成功。
- **日志上限（r476）**：`stubbuild/hilog/r454/munch_hilog_all.c` 的 host 日志单进程上限从
  4 MiB 提到 16 MiB；init 的 `/raw/host` 为流式整文件返回，不设 4 MiB tailcap，r475 中
  host.log 恰在 4 MiB 截止的问题已处理。
- **SceneBoard 数据库目录（r476）**：预创建并 chmod 0777
  `/data/storage/el1/database/phone_sceneboard` 及其 `rdb` 子目录，同时覆盖 `/data/app/...` 同名目录。

## r476 镜像离线核查结果

- 产物：`boot-route3-r476.img`，115,000,000 B，
  sha256 `72fda2bbaebf671a38cc2938092b1eac9855d8629de578ca74e552f369299d5c`（云主机分支，未推送）。
- ANDROID! 头正常；kernel 与 `build/hybris/kernel.bin` 一致；包内 `init`
  (sha256 `67480bd1678af286…`)、`libmunch_xattr_stub.z.so` (5976 B,
  `8307ba6e3424d903…`)、`libmunch_hilog_all.z.so` (21344 B, `d422ed4a0d13755b…`)、
  `appspawn.cfg` (2923 B, `dbd72c9962f48501…`) 均与工作区一致。
- 包内确认含 `munchlib/settingsdata.hap`、`animatronix*.hsp`、`hds_*.hsp`、`agentkit.hsp`；
  root overlay 挂载发生在上述文件注入之前。
- 包内 `appspawn.cfg` 的 `LD_PRELOAD` 实际值为
  `/data/munchlib/libmunch_xattr_stub.z.so:/data/munchlib/libmunch_hilog_all.z.so:/data/munchlib/libmunch_at_stub.z.so:/data/munchlib/libmunch_crashlog.z.so`，
  并保留 `MUNCH_AT_HAP=1`。

## 已知非阻塞问题

1. `munch_xattr_stub.c` 注释仍写成“缺 CONFIG_TMPFS_XATTR”，实际原因是 4.19 tmpfs 无
   `user.*` xattr handler，应更正说明。
2. xattr stub 对非 `user.security` 的调用直接返回原始 syscall 的负 errno，没有设置 libc
   `errno`；主路径 `user.security` 直接返回 0，不受影响。
3. `rd/patch/initcfg/` 仍带 `.bak` 文件，打包后启动日志会出现几条无害的 `initcfg bind FAIL`。
4. 重要部署错位：Windows 无人值守当时实际在跑的 r476–r483 是另一套 88/96 MB 构建，
   `init` 约 2.27 MB、`appspawn.cfg` 2,883 B，不含本仓库这份 xattr stub 与 Hds HSP 注入；
   云主机 r476 尚未写入 `next.txt` 或上机。推送前需先对齐/停用旧本地镜像，避免无人值守继续
   跑到旧构建。

## 构建与复用

- PID1 静态编译：`aarch64-linux-gnu-gcc -static -O2 -o route3-init.r476 route3-init.c`
- xattr stub：`aarch64-linux-gnu-gcc -shared -fPIC -O2 -nostdlib -fno-stack-protector \
  -Wl,-soname,libmunch_xattr_stub.z.so -o libmunch_xattr_stub.z.so munch_xattr_stub.c`
- hilog stub：同目录 `stubbuild/hilog/r454/munch_hilog_all.c` + `munch_hilog_all.map`
- 打包：`python3 mk-route3-img.py boot-route3-r476.img --kernel <kernel.bin> ...`
- 仓库包含：`route3-init.c`、`munch_oh_gpu_ui.c`、`mk-route3-img.py`、全部当前桩源码、
  `patches/initcfg/*.cfg`（不含任何 WiFi 凭据）、`configs/kernel-r476.config`。

## 完整源码快照

- 包：`K40S_munch_route3_src_r476.tar.gz`（97 项）
- SHA256：`21f409fd3373eff020a01c5e68f5735eca1179dd41f2586690189fb9056dcff7`
- 下载：https://aka.doubaocdn.com/s/Mjezg6tDYv
- 含：`route3/` 当前全部自研源码、桩源码、initcfg、rd/etc 脚本、`configs/kernel-r476.config`、`munch_oh_gpu_ui.c`、`route3-init.c`（大文件不逐字插入仓库 diff）；不含 `route3/README.md` 与仓库文档。