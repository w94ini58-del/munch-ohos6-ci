# Route 3 r239–r251 进展状态（K40S/munch 独立 OpenHarmony）

> 配套 `README.md`（r144–r238）。本文件记录 r239–r251：三日预报上屏、真实 SceneBoard 安装链推进、BMS 权限链逐层旁路、阻塞A RDB 定位与共享包备料。形态不变：自编 boot.img 裸 PID1 启动真实 OH 用户态，只复用 Android 下游 4.19.325 内核与 KGSL/ION/msm_drm 驱动；仅 `fastboot boot` 免写盘，原厂 Android 17 `/boot` 未动。

## r239–r241：Open-Meteo 三日预报上 WEATHER 卡片（r241 截图 PASS）
- r239：新增 `json_nth_after()`（跳过 `[` 后按索引取数组第 n 个数值）与 `wx_t10()`；Open-Meteo URL 改 `daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_sum&forecast_days=3`，解析明天/后天高低温、天气码、降水量，fd9 头追加 `wd2max/ wd2min/ wd2code/ wd2prec/ wd3max/ wd3min/ wd3code/ wd3prec`，sb 缓冲扩到 1024。真机日志 `forecast d2 max=10.7C min=-1.0C code=0 prec=0.0mm | d3 max=11.0C min=0.1C code=2 prec=0.0mm`，但 harvest 截图时 12s 自动回桌面已触发。
- r240：天气页自动关闭从 12s 延到 60s；`fmt_t10()` 正确显示负温符号。首次看到完整新卡片；发现页脚 SOURCE 行压在底部 BACK 按钮上且超出右边界。
- r241：页脚缩写为 `SRC KGSL SYSFS + OPEN-METEO 3-DAY` 并上移到 y=2190 避开 BACK（y=2230 起）。真机 harvest 截图目视 PASS：3 日卡片完整可读、页脚与 BACK 无重叠、负号/正温正确。

## r242–r244：真实 SceneBoard 尝试与根因定位
- r242：init 增加 appspawn socket/进程拉起；真机确认 `rootfs 来源=cust-full`，appspawn `AppSpawnRun` 正常但未收到请求；foundation/BMS 扫描后安装系统应用全部报错。
- r243：foundation 拉起后 120s 用 `aa start` 手动请求 SceneBoard/SuperLauncher，三次均 `10108101`；日志定位 BMS 安装 `/system/app/SceneBoard` 报 `bundlePath not existed ... errno 2`。复核 cust 上 erofs 确实没有 `/system/app` 目录（非权限/挂载问题）。
- r244（离线就绪，待刷 cust）：从 donor `system-full/app` 取 `SceneBoard`(156M)、`SuperLauncher`(3.4M)、`SystemResources`(3M)、`HwHmosVAssistantLauncher`(168K)、`shared_bundles/UnifiedMediaService`(5M) 放入 `donor-fw-stage/system/app`；init 将 `aa start com.ohos.sceneboard.MainAbility` 改为每 20s 重试最多 10 次，再试 `DesktopIntentBackgroundUiAbility` 与 `SuperLauncherUIAbility`。

## r244–r248：SceneBoard 安装链推进（真机）
- r244 真机：cust 刷入后 BMS 已解析真实 `/system/app/SceneBoard/SceneBoard.hap`（1100 entries），但 foundation 在 `GetAbiList()` 因参数服务缺失返回空后 SIGSEGV（`strlen` ← `libbms.z.so+0x5eedbc`）。
- r245：新增 LD_PRELOAD 极小覆盖库 `libmunch_bmsfix.z.so` 导出 `GetAbiList()` 返回 `arm64-v8a`，foundation 稳定不再崩溃；SceneBoard 安装报 `FetchPrivilegeCapabilityFromPreConfig ... no has preinstall capability` → `8519888`，rootfs `/system/etc/app` 缺 capability/permission 等 variant 配置。
- r246：把 donor `variant/phone/base/etc/app` 的 5 个 variant JSON 与基础 4 JSON 合并到 initramfs `/etc/app_overlay`，init 在 cust-full 挂载后 bind mount 到 `/ohos/system/etc/app`；日志确认 `[C] BMS cfg overlay bind OK`，能力检查通过；进入依赖检查后报 `8519727`，唯一跨包缺口 `com.huawei.hmos.animatronix`（module `animatronix`/`animatronix_minimize`）。
- r247 根盘：从 donor 补入 `system/app/shared_bundles/Animatronix`（32MB，含 `animatronix.hsp`、`animatronix_minimize.hsp`）并重打 cust erofs。
- r248 启动镜像：init 给 appspawn 同时设置 `OHOS_SOCKET_AppSpawn` 与 `AppSpawn` 两个环境变量，避免 appspawn 因 `get socket form env AppSpawn socketId -1` 自建 socket 绕过继承 fd。

## r249–r251：BMS 权限链逐层旁路
### r249 SysCap 旁路
- 预载 `libbms_skipsc.so`，CheckSysCap 返回 0；预装扫描读到 224 目录，Animatronix HSP 解析成功，SceneBoard/SuperLauncher 进入预装 profile 安装流程。

### r250 阻塞B：installd SA511 uid 白名单（已真机验证解除）
- 根因：installd SA511 按 uid 5523（foundation）白名单拒绝 root uid 0 调用。补丁 `libinstalls_skipperm.z.so` 的 `VerifyCallingPermission` 实现体入口改为 `mov w0,#1; ret`（`20 00 80 52 c0 03 5f d6`），init.c bind 覆盖 `/ohos/system/lib64/libinstalls.z.so`。真机验证 Mkdir/ScanDir/IsExistDir/GetExtensionSandboxTypeList 全部放行，`VerifyCallingPermission failed`/`permission denied` 不再出现。
- r250 残留：真实桌面仍未拉起，appspawn 无 AppSpawnMsg，`aa start` 三目标均 `10108101`。BMS 宿主层两类校验闸：
  - **① token 权限闸**：QueryAbilityInfo:1247 verify permission failed / GetAppClonePreference verify permission failed。
  - **② 调用方 uid 白名单闸**：GetDualModeBundleInfo permission denied 0 709、QEAIOptimal uid:0 not foundation、RegisterBundleEventCallback verify calling uid failed uid:0。

### 反汇编结论（①类闸根因）
- `VerifyCallingPermissionForAll`(0x452904) 内部仅尾调 `VerifyAccessToken`(PLT 0x60ce70)，无内联 uid 比较。OH 约定 **0=PERMISSION_GRANTED，1=PERMISSION_DENIED**（`cbnz w0,denied`；`cmp w20,#0; cset w0,eq`）。
- 既有预载桩 `libmunch_at_stub.z.so` 的 VerifyAccessToken（vaddr 0x1c7c / 文件偏移 0xc7c）原写 `mov w0,#1; ret`（=DENIED），极性与 OH 约定相反，是①类闸的直接原因。

### r251：①类 token 极性修正（离线就绪，待上机）
- 备份旧桩 `libmunch_at_stub.z.so.r250.bak`；0xc7c 首条指令 `20 00 80 52`(mov w0,#1) → `00 00 80 52`(mov w0,#0)，返回放行；其余导出（GetTokenType=1 NATIVE、GetTokenTypeFlag=1、GetNativeTokenInfo=0）保持不变。init.c 版本号 R250→R251。
- 产物 `boot-route3-r251.img`，201,326,592B；Windows 副本 `E:\k40s-r244\boot-route3-r251.img`；诊断 watcher `E:\k40s-r244\auto-r251-diag.ps1` 后台待命，等进 Fastboot 后自动 `fastboot boot` 并回收 early/late 日志 + 截图。

### ②类 uid 白名单闸（未补，待 r251 日志判定）
- 按 stoploss 不盲补，待 r251 上机日志确认是否仍阻断。候选反汇编点：
  - `IsCallingUidValid` 0x453c24：GetCallingUid 与入参比相等返回 bool，**非** foundation 白名单。
  - `VerifyUninstallPermission` 0x453ccc：GetCallingUid 与 `0x1593`(5523) 比，属卸载路径，非 QueryAbilityInfo 闸。
  - `IsSystemApp` 0x4534b4：先 GetCallingFullTokenID → IsSystemAppByFullTokenID，属 token 类型闸，非 uid 闸。
  - `CheckIsSystemAppByUid` 0x256c60：首调 IsSystemApp，再 VerifyCallingPermissionForAll；uid 入参只做记录。
  - QueryAbilityInfo 链：宿主 2579ec；取 caller uid 点 2591bc（`bl GetCallingUid`，uid 存 w23）→ helper 21f268(x0=bundle,w1=uid,x2) → 内层 211b90（先 `cmp w1,#0x270f`(9999)，`b.le` 211cdc；uid 0(root) ≤9999 命中；随后 45e194(uid) map 查找）；第二宿主 25d9ac。
  - Foundation uid=5523（0x1593）；成功语义串 rodata 0x25862 `caller is root or foundation`、0x25977 `root or foundation or BMS_UID`；QEAIOptimal 0x335a5 单独要求 foundation（root 0 被拒）。
- 若 r251 后该闸仍阻断，在 2579ec/25d9ac 内定位 GetCallingUid 与 5523 的直接比较点，参照阻塞B 模式补丁。

## 阻塞A：RDB SetSecurityLabel EOPNOTSUPP（未修，待定性）
- 库 `platformsdk/libnative_rdb.z.so`（aarch64, 1.33MB, stripped, BuildID faaac0cf...）。`setxattr@plt` vaddr 0x12bc40；调用点 0xcaf18（`bl 12bc40`）；xattr 名 rodata 0x2fc3b = `user.security`。
- 返回后 `cmp w0,#0; csel w20, wzr, w8, ge`：setxattr ≥0 → w20=0 成功，否则 w20=`0x1a20046`(27394118)。实测 EOPNOTSUPP(95) → RdbStore null。
- 候选修法（未实施）：① LD_PRELOAD 桩 no-op 拦截 setxattr/getxattr 返回 0，加入 PRE_FOUND 预载串；② 二进制 patch：0xcaf18 处 `bl setxattr` NOP 并置 w0=0 走成功分支。致命性待 r251 日志确认（r250 中 GetAppClonePreference 已能回答 sceneboard，内存 map 部分有数据）。

## 共享包 HSP 补齐（离线备料完成，未重打 cust）
- donor 全量包 `donor-hmos/update_full_base.zip`（5.4GB），解包树 `donor-hmos/vyg/system-full/app/shared_bundles`。stage 装配根 `build/donor-fw-stage/system/app/shared_bundles` 原有 Animatronix、UnifiedMediaService；本轮补拷 6 个（PK zip 头有效 HSP）：
  - CloudCommon → com.huawei.hms.cloudcommon（11.6MB）
  - FlexibleLayout → com.huawei.hmsapp.flexiblelayout / FLayoutCore.hsp（1.45MB）
  - HarmonyOSPreloadComponent → com.huawei.hms.hpc（71.3MB）
  - PhotoBrowser → com.huawei.hmos.photobrowser（105.8MB）
  - PickerSheet → com.huawei.hmos.security.pickersheet（485KB）
  - PickerSheetV2 → com.huawei.hmos.security.pickersheetv2（490KB）
- shared_bundles 合计 218MB；新 cust erofs 预估 ~2.13GB（r247=1.937GB），重打前先核 cust 分区容量。打包工具 `donor-hmos/tools/erofs-utils/mkfs/mkfs.erofs`(1.7.1)。本轮只拷入 stage，未重打 erofs、未上机（cust 重刷属另一次 fastboot flash 跳转）。
- SceneBoard.hap 依赖按 moduleName 声明，与上述 bundleName 不一一对应；6 包属间接/传递依赖，是否必需待 r251 真机日志再定。

## 账号 SA 旁支（未处理）
- BMS `wait for account started`、active userId=-1、SA:65926(HWID) not exist；accountmgr SA200 已拉起但 active account 仍 -1；ERMS/HWID 失败属旁支。缺失 HWID SA `65926`（profile/huawei_id_svc.json，libhuaweiid_svc.z.so）未在 init.c 拉起。

## 关键镜像 sha256 / CDN
| 版本 | 类型 | sha256 | CDN |
| --- | --- | --- | --- |
| r239 | boot | 8540627078c1c6fd4ca5aefebd7d10c4967e97de88318f77c5e30e7264e4c1a1 | https://aka.doubaocdn.com/s/6o8Y9JyP6M |
| r240 | boot | dec1fae77c4bb7049923ee7bf1283add82e0567bfee816a3f479a8405cbf609c | https://aka.doubaocdn.com/s/EAalbNTnkh |
| r241 | boot | fd1adfb48ddeae86b0d44ee32d48de1262572ffb28cbd383b6791fc91479191f | https://aka.doubaocdn.com/s/uveYFS2zSu |
| r244 | cust erofs | d52ac9122953c394d07d92d43397d0bf9c7b2b6a82cab1f89fd68db8f8346422 | https://aka.doubaocdn.com/s/aq4DoA4R0Z |
| r244 | boot | cbbcee7bed9ac6585a5eccb134b5b1e3ccb1647ea5919f9319c20052f01c2fdd | https://aka.doubaocdn.com/s/yoN6bQ6imX |
| r247 | cust erofs | c18c91a6fe5fc4e8897b3bda9b1536d668e40a4533c4e1c90e97f98f7070dd6f | https://aka.doubaocdn.com/s/RR3z9sQF1d |
| r248 | boot | 4d6444e2a7ca94317862c7b7df9487381d53f67ab1a043c3920d3a85b46f2493 | https://aka.doubaocdn.com/s/aMDrDIO1js |
| r251 | boot | 21d409d26e362ad63026f153a2c4f264f2d83d11e9f87f4b6c0946db5f7fe716 | https://aka.doubaocdn.com/s/LywUQyWZU3 |

## 当前状态 / 下一步
- 真机当前运行 r250 OH（RNDIS 192.168.42.1:8080 在线）；r251 已备齐待上机。只换 boot 需进 Fastboot，由 watcher 自动 `fastboot boot r251` 并回收 found/installs/appspawn/aa 四类 raw 日志 + 截图。
- 上机后重点回看：found 日志里 `verify permission failed`/`verify calling uid failed`/`permission denied`/`not foundation` 是否消失，appspawn 是否出现 AppSpawnMsg，AMS 是否发起 spawn，屏幕是否由自绘 ohui 切到真实 SceneBoard。
- 待 r251 日志判定：②类 uid 闸是否仍阻断（是则补 2579ec/25d9ac 比较点）；阻塞A RDB null 是否阻断 QueryAbilityInfo（是则上 setxattr no-op 桩或二进制 NOP）；6 个共享包是否必需（必需则重打 cust erofs 再 flash）。
- 旁支：补 HWID SA65926 拉起 / 账号 active -1；写盘常驻 `/boot` 与回滚方案；视条件转 6.6 内核线并行。
