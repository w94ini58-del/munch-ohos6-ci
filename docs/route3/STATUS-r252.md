# Route 3 r252 进展状态（K40S/munch 独立 OpenHarmony）

> 接续 `STATUS-r239-r251.md`。本文件记录 r251 真机日志回收、②类 uid 白名单两处 NOP 与阻塞A RDB xattr no-op 桩。形态不变：自编 boot.img 裸 PID1 启动真实 OH 用户态，仅复用 Android 下游内核与 KGSL/ION/msm_drm 驱动；`fastboot boot` 免写盘，原厂 Android 17 `/boot` 未动。

## r251 真机闸点计数（Windows `C:\Users\Admin\k40s\r95\r251diag_*`）
- ①类 token 权限闸：`verify permission failed`=0、`permission denied`=0、installs `VerifyCallingPermission`=0（r251 把 VerifyAccessToken 极性改 0 后已放行）。
- ②类 uid 白名单闸实际只命中两类，正是 r252 已 NOP 的两个站点：
  - `RegisterBundleEventCallback:2724` `verify calling uid failed, uid:0` ×5；
  - `BMSQuery| QEAIOptimal flag:1062 userId:0` 查询 ×3 + `QEAIOptimal uid:0 not foundation` 拒绝 ×3。早期记的 “not foundation ×3” 就是 QEAIOptimal 拒绝行本身，**不是**第三个独立闸；其余 1593 比较站点在 r251 未触发。
- `AppSpawnMsg`=0；`aa` `10108101` 在 late 日志=0；`2097253`×3；RDB 标签失败 `27394118`×624、`RdbStore is null`×330。
- 阻塞A 实证在 BMS 自身：`SecurityPolicy| SetSecurityLabel:storeName:bms*** SetSecurityLabel failed ... result:27394118, setLabelErrno:95(EOPNOTSUPP), errno:11` → `rdb_data_manager.cpp(CreateTable:529) RdbStore is null`；已装应用 RDB 库为空，是 10108101 可能根因之一。
- `2097253`：`AMS| ability_interceptor_executer.cpp60 DoProcess err: ScreenUnlock_2097253` ×3，是 AMS 屏幕解锁拦截器挡启动能力，属下游症状，不是 BMS 闸。

## r252 改动（离线已打包 / 上传 / Windows 校验）
### ②类 uid 白名单两处 NOP
在 bind 覆盖库 `rd/libbms_skipsc.so`（与发布库同布局同尺寸 6,710,080B）内把两处 `b.ne` 拒绝分支改为 AArch64 NOP `0xd503201f`：
- 站点1 `RegisterBundleEventCallback` vaddr 0x27756c / off 0x27656c，原字 `0x54001c41`(B.NE 2778f4) → NOP；
- 站点2 `QueryExtensionAbilityInfoOptimal`(QEAIOptimal) vaddr 0x28cff8 / off 0x28bff8，原字 `0x54001081`(B.NE 28d208) → NOP。
- 两处均为 `bl GetCallingUid@plt` → `mov w?,#0x1593`(5523) → `cmp w0,w?` → `b.ne` 拒绝；改 NOP 后 cmp 落入放行路径。备份 `rd/libbms_skipsc.so.r251.bak`。

### 阻塞A RDB xattr no-op 桩
- 桩 `rd/munchlib/libmunch_rdbxattr.z.so`：`-nostdlib` 共享库，版本脚本无版本号；仅导出 `setxattr` 返回 0；`getxattr` 不导出、回落 libc 真实实现；无 NEEDED 外部依赖。
- 已加到 PRE_FOUND 预载串最前：`/data/munchlib/libmunch_rdbxattr.z.so:...`。桩在 foundation 进程级拦截 setxattr，覆盖 BMS 与 SecurityPolicy 两处。

## r252 镜像元数据
| 版本 | 类型 | 大小 | sha256 | CDN |
| --- | --- | --- | --- | --- |
| r252 | boot | 201,326,592B | c54062bd59b502f86094281afd1c6b9bad34c153a950d38db255742820ab85a6 | https://aka.doubaocdn.com/s/C5xVGLmotU |

- Windows 副本 `E:\k40s-r244\boot-route3-r252.img` 已下载校验一致；诊断 watcher `E:\k40s-r244\auto-r252-diag.ps1` 后台待命（pid 13280），等人工进 Fastboot 后自动 `fastboot boot r252` 并回收 early/late 五类日志 + 截图。

## r252 上机后待回看
- found：`verify calling uid failed`/`QEAIOptimal` 是否消失；`27394118` RDB 失败是否归零、`RdbStore is null` 是否消除。
- appspawn 是否出现 AppSpawnMsg；AMS 是否发起 spawn；屏幕是否由自绘 ohui 切到真实 SceneBoard；aa 三目标是否成功。
- BMS/RDB 放行后，ScreenUnlock 拦截器(2097253)是否仍挡桌面 ability 启动；若仍挡，再定位 ability_interceptor_executer 的解锁态判定。

## 未补丁的残余 foundation(5523) 比较候选（离线清点，stoploss 不盲 NOP）
d2.txt 内其余 `GetCallingUid → mov w?,#0x1593 → cmp w0,w? → b.ne` 站点 vaddr：0x266140、0x277cec、0x28fa30、0x29adfc、0x2a33b8、0x2b6d18、0x2b80ac、0x2ba850、0x2c1ec8、0x2c2934、0x431cd4、0x432aac、0x433738、0x436174、0x43b460、0x453cf4(VerifyUninstallPermission)、0x51ef30、0x570778、0x571828、0x5719cc、0x571bd0、0x571dd4、0x571fd8、0x57217c、0x575140。上机后按日志报文串再定位其中实际阻断点。另有大量 `cmp w0` 对 system 1000 / shell 2000 / app 10000 / 9999 等常量的 helper 比较，非 foundation 白名单，未列入。

## 旁支未处理
- 账号 SA 65926(HWID) 未拉起、active userId=-1。
- 6 个共享包已入 stage 未重打 cust erofs（是否必需待 r252 日志判定）。
