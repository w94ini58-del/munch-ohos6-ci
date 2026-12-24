# HYBRIS-MUNCH Route3 状态 r119–r133 (2026-12-25)

## r119–r126 路线3：EGL 配置修复 + GameAware 同步 IPC 死锁
- r118 注入 graphics_game.json/igraphics_config_cust.xml 后 EGL `LoadLayers failed` 缓解，但 foundation 拉起 RenderService 时卡在 GameAware / `BundleManagerHelper::InitBundleInfo` 同步 IPC 死锁。
- r126 有效：`libmunch_game_stub.z.so`（`munch_game_stub.S`）用双指令指纹 `[x30]=0xf9400fe8 && [x30+4]=0xf9000268` 匹配调用点，`BrokerRegistration::NewInstance` 返回空 sptr，foundation 接上 RenderService。

## r127–r130 路线3：启动顺序 + patched samgr/installs + /diag
- r127 PID1 顺序：`hilogd → samgr → hdf_devmgr → hdf_composer(SA:5100) → devmgr → at → acct → installs → render(wait SA:10) → foundation → touchtest/ohui`。
- r128 patched samgr offset `0x9800c` 写 `c0035fd6`(ret) 跳过 `AddDMListener`。
- r129 patched `installs.json` 置 `run-on-create:true`，SA:511(installs) 可 Publish。
- r130 新增 HTTP `/diag`（ptrace+unwind 把线程栈写主日志，HTTP 返回 OK）。

## r131：去 wlog/bilog/ablog preload，定位 Configuration 空桩遮蔽
- 去掉三插桩 preload 后 SA:185(398ms)、SA:4607(244ms)、SA:401(384ms) 成功 Publish；仍卡 SA:501(appms)/SA:3299(cesfwk)。
- `/diag` 现场：foundation 26 线程除 tid=699 `OS_FFRT_2_0` 外全部 `futex_wait_queue_me`；tid=699 pc=`ld-musl+0xb9e08` free 路径，栈 `libappms.z.so+0x164028(InitGlobalConfiguration)`。日志 `AMSI8290 InitGlobalConfiguration Config:` 后乱码。
- 根因：`libmunch_oh_stub.z.so`（14000B）在 LD_PRELOAD 排在 donor `libconfiguration.z.so`（74336B，platformsdk 真实现）之前，27 个裸 C 空函数遮蔽 `OHOS::AppExecFwk::Configuration` 构造/析构/GetName 等 → GetName 返回未初始化 std::string → 析构 free 垃圾指针 → musl 堆锁活锁。

## r132：删除 27 个 Configuration 空桩 → foundation 全绿 ✅
- 删除 `munch_oh_stub.c` A 组全部 Configuration/Convert 空桩，新 `libmunch_oh_stub.z.so` 7072B / 18 符号 / 0 Configuration；旧库 `.r131.bak`。
- 真机（Redmi K40S munch 21181a0d，fastboot boot 临时启动）结果：
  - 日志 banner `ROUTE3 R132 PID1`；`R132 结果：主链全 PASS`；常驻 tick 2750+（18 分钟）存活。
  - `InitGlobalConfiguration Config:` 为干净 JSON（`0#const.build.characteristics:phone ...`）。
  - Publish SA result:0 共 28 条；SA:3299(cesfwk)、SA:501(appms)、SA:3203(ANS)、SA:180(abilityms)、SA:403(fms)、SA:3704(screenlock)、SA:4005、SA:4009、SA:6105、SA:66568、SA:6200、SA:401(BMS)、SA:4607、SA:182、SA:185 等全部 result:0；`start tasks proc:foundation end, spend 6115ms`（r131 为 100001ms timeout）。
  - /raw 日志：r132_found.log 2.59MB、r132_samgr.log 1.30MB、r132_render.log 112KB；/shot 486015B。
- 镜像：boot-route3-r132.img sha256 `9f65cabe36c5d58d4b8c1f6ecde554591406ae6c4415d33764262664095d3dd3` CDN https://aka.doubaocdn.com/s/OMXJ7ujO2i

## r133（已构建并上机中）：/dev/ashmem 节点修 display composer SharedMemQueue
- r132 render 日志：`DISP_HDI_COMP| create SharedMemQueue, count=32768, size=131100` → `failed to create ashmem` → `DisplayCmdRequester failed 56` → `IDisplayComposerInterface::Get return nullptr` → `Composer InitDevice Get HdiDevice failed` → `Failed to register OnHotPlug Func` → 但 `AddSystemAbility called, SA:10` 仍注册成功。
- 离线定位：`libdisplay_composer_hdi_impl_1.5.z.so` 的 `OHOS::AshmemCreate` 打开 `/dev/ashmem`（O_RDWR|O_CLOEXEC，字符串 `/dev/ashmem` 在 libutils.z.so），chroot 的 /ohos/dev 无 ashmem 节点（errno=2）。内核配置 `CONFIG_ASHMEM=y`、`CONFIG_MEMFD_ASHMEM_SHIM=y`。
- 修复：route3-init.c 在挂载 tmpfs /ohos/dev 后读取 `/sys/class/misc/ashmem/dev` 取 major:minor（失败兜底 10:55），mknod `/ohos/dev/ashmem` c 0666，打印 `[C] /dev/ashmem node maj=%d min=%d mknod r=%d errno=%d`。
- 镜像：boot-route3-r133.img 201326592B sha256 `b813987c0dd50493f939b39c356460e534ae5b9f9b83c073bf096647f6c00e64` CDN https://aka.doubaocdn.com/s/HZBAN9cpKK ；Windows `C:\Users\Admin\k40s\r95\boot-route3-r133.img` 已下载校验。上机脚本 `C:\Users\Admin\k40s\r95\watch_r133.ps1`（自动 adb reboot bootloader → fastboot boot）。
- r133 结果待记录。

## 当前仍存在的非致命告警
- SecurityPolicy SetSecurityLabel result:27394118 setLabelErrno:95（tmpfs /data 无 xattr/SELinux 标签支持），BMS RDB `WaitAfterOpen timeout` 曾出现，但 BMS SA:401 仍 Publish 成功。
- `/dev/unix/socket/hisysevent` 缺失（hiview/hisysevent 服务未起）→ HISYSEVENT_TRANSPORT write failed errno=2、SA_LOAD_DURATION ret:-5；未阻塞。
- donor libEGL/GPU 为 Huawei HM_GPU（找 /dev/hvgr0），Qualcomm munch 上必失败；真实 OH render_service 画面仍需替换 GPU/EGL 栈或后续软件后端。
- 原厂 Android 17 boot_a 未刷写（备份 C:\Users\Admin\k40s\r95\boot_a_stock_android17.img sha256 ae123e8f76b1cd9248be22e062605528551fd47b590cc8325e70d03714757a5f）；全部 fastboot boot 临时启动。
