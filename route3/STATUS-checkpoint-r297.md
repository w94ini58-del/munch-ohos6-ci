# 路线3 独立 OH 移植 — 进度存档 / 复工节点（截至 r296，2026-12-27）

> 用途：下次开工先读本文件，再看 `doc-route3-README.md` 的 r295/r296 节。所有命令/路径/哈希沿用本文件。不盲写分区、免写盘 `fastboot boot`，原厂 boot 已备份可回滚。

## 0. 一句话状态
真机仍在跑已收割的 **r296**（OH PID1 在线，TICK 1553+）。真实桌面包 `com.ohos.sceneboard` 子进程能被 appspawn 拉起（pid 837），但拿不到 samgr/501(AppMgr) 代理，未 AttachApplication，11s `LIFECYCLE_TIMEOUT` 被 SIGKILL(9)。两道串行闸门：① 宿主侧代理为 null；② 次生：foundation 析构期 delete 空对象 SIGSEGV。

## 1. 环境与硬约束（复工前先核对）
- VM `env_id=vm`（linux 持久卷 `/home/user/harmony-munch/{toolchain,hdr,build}`；**禁 /tmp、/usr 易失路径**）；Windows `env_id=client:582478:885578422049760`（PC-20261024PYGH，PowerShell；内联 `-Command` 吞 `$`/`$_`，复杂逻辑写 `.ps1 -File`；Bash 工具在 Windows 被禁用）。
- VM 不能直连手机 RNDIS IP `192.168.42.1`，HTTP 探查必须走 Windows；VM 不能 loop mount erofs。
- 手机序列号 `21181a0d`，机型 22021211RC（K40S/SM8250）。工具 `C:\Users\Admin\platform-tools\fastboot.exe`/`adb.exe`。
- OH HTTP `http://192.168.42.1:8080/{info,log,raw/<name>,procs,shot,fs?path=,reboot,bootloader,diag}`；探活必须 `curl.exe --noproxy '*'`。本机侧 IP 192.168.42.2。
- 日志通道（Windows `C:\Users\Admin\autopilot\devices\munch-k40s\logs\latest\`）：`info.txt`/`log.txt`/`found.log`(foundation stderr)/`appspawn.log`(含宿主子进程继承 stderr)/`aa.log`/`installs.log`/`shot.ppm`。
- 守护：`autopilot2.ps1` + `profiles\munch-k40s.psd1`；`next.txt` 单行 `<version>|<url>|<sha256>`；本地 `images\<ver>.img` 哈希匹配可免下载。旧 pid 勿引用；`net_watch.ps1` 是独立进程，别误停。守护对"引导成功但 OH 未上线"不自动重试。

## 2. 已完成 / 已收割版本
| 版本 | sha256（前缀…） | CDN | 结论 |
|---|---|---|---|
| r296 | `11895523…b829c` | https://aka.doubaocdn.com/s/rnfJ3zSUeE | 已上机已收割。宿主 837 binder_fds=0/os_ipc=0；foundation 710 析构期 SIGSEGV |
| r295 | `6212a527…c4244` | https://aka.doubaocdn.com/s/1PVFiJVcVJ | 501 已注册通告 samgr；宿主 binder_fds=0/os_ipc=0 |
| r294 | `dc399d72…b92c2e47` | https://aka.doubaocdn.com/s/FVB3g7EVOK | PPid 兜底扫描宿主 |
| r293 | `a4d4cdc9…dbbef8` | https://aka.doubaocdn.com/s/sufX9hmTsC | 修 osacct 静态 vector free 堆损坏；foundation 一度存活 |
| r288 健康对照 | `aefc5ebf…c82bd9` | https://aka.doubaocdn.com/s/h8QtDY6vce | OnAppStarted=6、无 139/AMC818 |
- 原厂兜底：`C:\Users\Admin\k40s\r95\boot_a_stock_android17.img`（201,326,592B，完好未写分区，不可删）。

## 3. 当前卡点证据（r296 真机）
- 存活：samgr 588、at 627、acct 645、installs 660、hilogd 578、appspawn 父 675、render 681、ohui 847、touchtest 846；**foundation 710 已死**、宿主 837 已死。
- 对照：render 681 `binder_fds=1`（fd7→`/ohos/dev/binderfs/binder`）、`os_ipc=5` 停 binder_thread_read → **binder 节点/权限正常，不要回到"节点缺失/权限"假设**。
- 宿主 837：`binder_fds=0`、`socket_fds=3`、`threads=5`、`os_ipc=0`；28 个 IPC/SA 库已 mapped（libipc_single/libsamgr_proxy/libappkit_native/libappspawn_ace/libappexecfwk_* 等）。
- foundation 710 崩溃帧（found.log ≈47775 行）：`sig=11 addr=0x8 pc=0x7fb5827a5c lr=0x7fb5af7854 x0=0x7f18df7168 x8=0x0 x19=0x7f1f69de40 x20=0x7f1f69de78`。
  - pc → `chipset-sdk-sp/libutils.z.so` vaddr `0x26a5c`（r-xp file off 0x16000，`ldr x8,[x0]` 虚表/字段 null+8）。
  - lr → `platformsdk/libipc_single.z.so` vaddr `0x36854`（r-xp file off 0x2e000，`DBinderCallbackStub::SaveDBinderData` 内 `bl _ZdlPv@plt` 删空对象）。
  - **时序纠正**：foundation 拉起宿主时是活的；崩溃在宿主超时回收后的析构清理期（WantAgent death cleanup → ERMS RDB 关库 → ~BinderInvoker → IPCThreadSkeleton 退出 → waitpid 856/859 状态0）。次生 bug，不是启动期就死。
- 上游源码链（已核，VM `upstream/`）：
  - `appkit/app/sys_mgr_client.cpp`：`GetSystemAbility(id)` 先取 `SystemAbilityManagerClient::GetInstance().GetSystemAbilityManager()`；为 null 打 `null abilityManager_` 直接返回；拿到后 `abilityManager_->GetSystemAbility(id)`，null 才打 `null object`。
  - `appkit/app/main_thread.cpp`：`Start→Init→Attach→ConnectToAppMgr`(418)；proxy null 早退，runner 空事件循环 futex 空等。
- 未采到的关键日志：宿主自己的 AppKit LOGE（`null abilityManager_` 还是 `null object`）没进 `appspawn.log`。v2 hilog tee 已 hook Info/Warn/Debug/Error/Fatal + 三个 inner writer + `HiLogPrintDictNew`，写 stderr=fd2；宿主子进程继承 appspawn daemon 的 stderr → r3_appspawn.log。**待确认：是子进程 hilog 未初始化导致 LOGE 丢失，还是 tee 漏 hook 了某入口。**

## 4. 三选一战略方向（上次讨论遗留，待拍板）
1. **继续 route3 独立开机（当前路线）**：手工复刻整套 OH 启动链，最慢；但可复用前序成果。短期提速靠"一镜多探针 + donor 差分"，把往返压到最少。
2. **现成包 DSU/session 路线**：引导社区已构建好的系统（参照 lmi 那条 hmos2tapas，不写分区），不用自拼闭源用户态；最快进桌面，但偏离"独立开机"目标。
3. **先跑通现成包、独立开机后置**：先借现成包把桌面/应用跑通，再回头收 route3。
- 注：本地 `paeonia-core`/`ref-paeonia` 是社区 sidecar/容器路线自研工作中代码，无可开机参考根盘，也没有现成可抄的 ability/samgr 桥；`ohos-min/ohos17–22.erofs` 各 12–13M 是切片不是完整根盘。不要在缺库闭包方向反复打转（见 §7 止损）。

## 5. 下次开工的离线动作（不碰手机、不重启）
1. **donor 差分复核**：donor `build/donor-fw-stage/system/lib64`（2677 顶层 / 递归 5375 文件）对部署清单 `erofs-lib64-full.txt`(510，扁平文件名，未含子目录 basename)。重点复核 `appspawn/{common,appspawn,nativespawn,nwebspawn}`、`extensionability/` 子目录与 IPC/ability 桥库是否在 erofs。判缺以 live 日志 dlopen 成败为准，probe-root 不完整清单会误判。
2. **补 r297 多探针（任务 #115）**：
   - 子进程 banner 探针（constructor 写 stderr，先验证宿主 stderr 通道通）；
   - 采宿主全量 fds/maps/线程栈/OS_IPC 线程（现有 `[MK]/[FD]` 已具备，复核覆盖度）；
   - 区分 samgr 代理 null 与 501 返回 null；必要时补 hook 漏掉的 hilog 入口。
3. **编 r297**：先 `export PATH=/home/user/harmony-munch/toolchain/root/usr/bin:$PATH`、`LD_LIBRARY_PATH=…/root/usr/lib/x86_64-linux-gnu`；`aarch64-linux-gnu-gcc -O2 -static -w -I …/hdr/include -o route3-init route3-init.c munch_drm_present.c`。桩重建用 clang-14 `--target=aarch64-linux-gnu -nostdlib -fuse-ld=lld`（GNU ld 不认 map 版本节点）。打包 `mk-route3-img.py`；改 `rd/` 后必须 fresh LZMA-alone，`--reuse-gz` 才复用旧 gz。
4. VM→Windows 二进制唯一通道：`present_files`（env_id=vm）→ aka.doubaocdn.com 短链，供守护 `next.txt` 拉取。

## 6. 在线动作（手机在线、确认有电后）
- 探针包就绪后让守护自动引导 r297，收割后优先在 `appspawn.log` 找宿主 AppKit `null abilityManager_` / `null object`，定位断在哪一级。
- 不需要时回 stock Android 充电；不要为采集反复重启。
- 平台执行层限制：助手不能直接触发设备重启/进 bootloader；需用户手动进 Fastboot，后续由助手自动完成。

## 7. 止损 / 已验证死路（勿重复）
- 不要再按"libappms/libmeminfo 缺库"排查：erofs 内在库，foundation.json 含 501。
- 不要回到"/dev/binder 权限/节点缺失"：render fd7 已证可开。
- probe-root `build/dl/probe-root/system/lib64/` 418 条不完整，不能作在库依据；以 erofs + `erofs-lib64-full.txt` + live dlopen 为准。
- 宿主卡在代理 null，不是缺库打不开 binder；别在闭包清单上盲烧算力。
- 次要旁支（非阻断，记录即可）：SA:65926(HWID)/3702/3521/1301 缺失反复 GetSystemAbilityWrapper is not exist；ERMS QueryHuaweiIdState/InitOsAccountLoginStatus failed；hisysevent socket errno=2；tokenID=0 致 BMS 权限枚举 "not in ATM"；cgroup `/dev/pids/0/<app>/cgroup.procs` errno=2；ffrt_acc DevFFTSOpen fd=-1 errno=2；GaussPD binlog errno=25；foundation 已知 libwms.z.so FAIL 旁支。
- 未决观察点：SCREEN_UNLOCKED 公共事件只见 USER_UNLOCKED（需两者到齐）；`persist.sys.abilityms.if_startup_ready` 启动就绪标志未翻转；`invalid userId, userId:-1`；22 个 HSP 依赖链；resident_process_in_extreme_memory.json 缺失；r294 token linked/HSP errno2 待跟踪；`read_ppid` 仍返回 -1（次要遗留）。

## 8. 关键产物路径
- init 源码：`build/route3/route3-init.c`（g_p_apps、dump_app_maps `[MK]`、dump_app_fds `[FD]` 全进程、os_ipc 统计、PID1 binder open 探针 `[B]`）。
- 桩源码：`build/route3/stubbuild/`（osaccount/、trace/、hilog/v2/、fallback/）。
- 上游源码：`build/route3/upstream/{ability_ability_runtime,communication_ipc,systemabilitymgr_samgr}`。
- donor 二进制：`build/donor-fw-stage/system/lib64/`；profile `…/system/profile/foundation.json`(5035B 含 501)。
- 打包：`build/route3/mk-route3-img.py`；kernel `build/hybris/kernel.bin`(51,433,480B)；BOOT_SRC `build/dl/boot-v56.img`；FOOTER_SRC `build/dl/boot-probe-drm8.img`。
- 任务：#114 in_progress（宿主 OnAppStarted 后 SIGKILL 定位）；#115 in_progress（r297 多探针）。
- 远端：GitHub `w94ini58-del/munch-ohos6-ci`，本地文档 r253–r297 尚未同步；VM git push 无 token，GitHub mcp 不可用。
