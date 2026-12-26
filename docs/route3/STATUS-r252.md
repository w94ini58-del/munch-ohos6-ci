# Route 3 r252/r253/r254 进展状态（K40S/munch 独立 OpenHarmony）

> 接续 `STATUS-r239-r251.md`。形态不变：自编 boot.img 裸 PID1 启动真实 OH 用户态，仅复用 Android 下游内核与 KGSL/ION/msm_drm 驱动；`fastboot boot` 免写盘，原厂 Android 17 `/boot` 未动。

## r252 真机复核（2026-12-26，OH PID1 在线）
- BMS uid 白名单两闸已放行：`verify calling uid failed` 5→0；`not foundation` 3→0；`QEAIOptimal` 剩 6 条均为正常扩展查询（flag:1062 / want uri empty / no valid extension），拒绝行消失。
- RDB xattr 桩生效：错误码 `27394118(0x1a20046)` 624→0；`RdbStore is null` 330→18（残余全为 `ERMS_RDB_MGR` CreateTable/QueryData/CreateIndex，属 ERMS 模块 DB 目录/权限，非 setxattr 路径）。
- 保持：`permission denied`=0、`verify permission failed`=0；installs `VerifyCallingPermission`=0；`AppSpawnMsg`=0（AMS 尚未请求 appspawn）。
- 残余阻塞（r252 时观察到）：屏幕解锁拦截器 2097253；账号 SA 65926(HWID) 未拉起、active userId=-1；桌面包已入预装扫描但安装结果受 userId 与解锁拦截影响。

## r252 改动（两处 uid NOP + RDB xattr 桩）
### ②类 uid 白名单两处 NOP
bind 覆盖库 `rd/libbms_skipsc.so`（与发布库同布局同尺寸 6,710,080B）内把两处 `b.ne` 拒绝分支改为 AArch64 NOP `0xd503201f`：
- 站点1 `RegisterBundleEventCallback` vaddr 0x27756c / off 0x27656c，原字 `0x54001c41`(B.NE 2778f4) → NOP；
- 站点2 `QueryExtensionAbilityInfoOptimal`(QEAIOptimal) vaddr 0x28cff8 / off 0x28bff8，原字 `0x54001081`(B.NE 28d208) → NOP。
- 两处均为 `bl GetCallingUid@plt` → `mov w?,#0x1593`(5523) → `cmp w0,w?` → `b.ne` 拒绝；改 NOP 后 cmp 落入放行路径。备份 `rd/libbms_skipsc.so.r251.bak`。

### 阻塞A RDB xattr no-op 桩
- 桩 `rd/munchlib/libmunch_rdbxattr.z.so`：`-nostdlib` 共享库，版本脚本无版本号；仅导出 `setxattr` 返回 0；`getxattr` 不导出、回落 libc 真实实现；无 NEEDED 外部依赖。
- 已加到 PRE_FOUND 预载串最前：`/data/munchlib/libmunch_rdbxattr.z.so:...`。

## r253 解锁闸旁路（2026-12-26 上机验证）
### 镜像元数据
| 版本 | 类型 | 大小 | sha256 | CDN |
| --- | --- | --- | --- | --- |
| r252 | boot | 201,326,592B | c54062bd59b502f86094281afd1c6b9bad34c153a950d38db255742820ab85a6 | https://aka.doubaocdn.com/s/C5xVGLmotU |
| r253 | boot | 201,326,592B | 010ccf16b69231e11b78f9af165ce512be4a4bcc5dc298a8d72c8e4db3738fed | https://aka.doubaocdn.com/s/RO2SAYERFl |

### 旁路内容
bind 覆盖 `platformsdk/libabilityms.z.so`（rd 根 `libabilityms_unlock.z.so` 6,485,224B，donor 同尺寸），init 日志 `[C] r253 abilityms screen-unlock skip bind OK`：
- 站点 B `ExtensionControlInterceptor::ProcessInterceptNew` vaddr 0x481f2c：`mov w20,w0(IsScreenLocked)` → `mov w20,#0`（恒解锁，0x481f7c tbz 恒走解锁分支 0x482474）。
- 站点 A `AbilityPermissionUtil::CheckStartUIAbilityByUserLockStatus` vaddr 0x5a8970：`b.ne` 锁定分支 → NOP（恒放行）。

### 真机结果（对比 r252）
- 解锁闸 `2097253(0x200065)`：found 2→0、aa 0；`block uiAbility` 精确命中 0（335 条均为 LoadScreenUnLockAccess 配置串）。
- `10108101`=0；installs 无 permission denied / VerifyCallingPermission 拒绝。
- BMSInstaller GetUserId=0（r252 为 -1/unspecified）；SuperLauncher.hap、SceneBoard 多 HAP/HSP 进入 ProcessBundleInstall；aa 探测 `10104001 specified ability does not exist / Ability is not installed`（桌面包尚未注册）。
- AppSpawnMsg 仍 0（AMS 尚未请求 appspawn）。

## r254 离线定位（HSP 原生库签名校验闸，libbms.z.so / libinstalls.z.so）
- 离线一致性核对：SceneBoard.hap 22 个依赖 HSP 在 stage 目录全部存在；逐个解压 module.json，bundleName 均为 `com.ohos.sceneboard`、versionCode 均 30000226，与主包一致——**8519727 不是离线包名/版本问题**。
- 8519727 首个具体缺失依赖（found.log `shared_bundle_installer.cpp(CheckDependency:112)`）：`{"bundleName":"com.huawei.hmos.animatronix","moduleName":"animatronix","versionCode":10000...}`，该共享包未在 BMS DB 注册，依赖它的应用 CheckDependency 失败。
- 根因链：`inner_shared_bundle_installer.cpp(ProcessNativeLibrary:810)` 对带原生库的 HSP 调 installd 校验签名 → `installd_proxy.cpp:VerifyCodeSignature:1127 TransactInstalldCmd failed` → `8522362 fail to VerifyCodeSignature` → `ExtractSharedBundles:427 ProcessNativeLibrary failed` → `Install:231 extract shared bundles failed`；Animatronix 等带 .so 的共享包整包未注册。Animatronix.hsp 内含原生库 libFAEE/libafanti/libfluidrender 等。
- installd SA 511 已成功拉起（`OnLoadSystemAbilitySuccessInner SA:511`、`installd ready`），但 VerifyCodeSignature 事务在本局部 rootfs 返回失败；stage 内未发现独立 installd 服务二进制，代理/校验逻辑在 `libbms.z.so`、`libinstalls.z.so`。
- 8519719 实因：`CheckApiInfo failed compatibleVersion:20.0.0 systemApiVersion:0.-1.-1`（平台 SDK 版本不匹配），被包装成 `versioncode or bundleName is different in all haps`，非多 hap 包名冲突。
- 候选旁路（待反汇编定位，stoploss 不盲改）：在安装器库内预装 HSP 跳过 installd VerifyCodeSignature 并按成功返回（对齐库内既有串 `not pre-install app, skip verify code signature for native files`）；目标串 vaddr：begin hsp native verify 0x28ac8、fail VerifyCodeSignature 0x51862、ProcessNativeLibrary failed 0x56cd2、skip preinstall 0x28a13。

## 残余新闸（桌面包安装侧，下一步）
- `bms_key_event_mgr.cpp:ProcessMainBundleInstallFailed:58 bundleName:/system/app/SceneBoard install failed, errCode:8519727`（check dependency failed）。
- installs：`VerifyCodeSignature 8522362`×2；`LoadExtensionNeedCreateSandbox: need create sandbox config not existed`×多。
- found 错误码：8522644(Hsp file check failed，appServiceFwk/WeatherService、WalletKitHsp、ReaderKit 等 HSP 文件缺失)×492；8519719×3；8519727×3；8521480/8521217/8521220/8519719 查询/版本类；10027810×1。

## 旁支未处理
- 账号 SA 65926(HWID) 未拉起、active userId=-1。
- 6 个共享包已入 stage 未重打 cust erofs（PickerSheet/PickerSheetV2/FlexibleLayout/UnifiedMediaService/CloudCommon/Animatronix/HarmonyOSPreloadComponent/PhotoBrowser）；机上 PickerSheet/PickerSheetV2/PhotoBrowser/HarmonyOSPreloadComponent/FlexibleLayout/CloudCommon 目录仍报 not existed errno 2。
- 未补丁的残余 foundation(5523) 比较候选见 r251 清点；上机后按报文串再定位实际阻断点。
