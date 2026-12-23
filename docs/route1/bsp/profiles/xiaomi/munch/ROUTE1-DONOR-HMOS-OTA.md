# 纯血鸿蒙 OTA 包 donor 抽取流程（munch 路线 1）

> 用途：从一台纯血鸿蒙（HarmonyOS NEXT / OHOS 标准系统）设备的**全量 OTA 包**离线解包，
> 抽取 `/system/lib64` 内的 OH 运行时视口库作为 sidecar donor。**不需要 root 设备、不刷机**，
> 全程在云主机持久卷离线完成。

## 1. 路径定位与版本约束

- 我们 NDK：OHOS 6.0.0.47 Beta1 / **API-20**（持久卷 `ohos-sdk-6.0/native/`）。
- **硬约束：NDK 头文件 API 级别必须 ≤ donor 运行时级别**。抽到包后先核对系统版本/API
  属性；老系统包（API 低于 20）的库 ABI 可能错配，只能作格式/清单参照，不可直接配 API-20 桩库。
- 版本对应（华为开发者文档）：HarmonyOS 5.0.0 / NEXT Release → OHOS API 12；
  5.0.3 Beta1 → API 15 Beta1；OHOS 6.x 对应更新的 HarmonyOS 5.1/5.2/6.0。
- 优先获取 **API ≥ 20** 的新设备全量包；公开论坛样本为 2024-10 的 API 12 老包。

## 2. 公开渠道现状（2026-12-23 复核）

| 来源 | 设备/版本 | 可获取性 | 备注 |
| :--- | :--- | :--- | :--- |
| dbankcdn 直链 | Pura70 Pro+ HBN-AL10 / 麒麟 9010 / HarmonyOS NEXT（API12，2024-10） | 直链 HTTP 200、支持 range；`update_full_base.zip` 5.4GB | API12 老包，仅作格式/库清单参照，ABI 待实测 |
| 新系统版本全量包 | HarmonyOS 5.1/5.2/6.0 设备 | **无公开直链**；需在一台鸿蒙设备上连热点/路由，抓包取 `update.dbankcdn.com/.../update_full_base.zip` 地址 | API 更接近 20，为首选 donor |
| 板卡镜像 | RK3588 / RK3576 OH 6.1 | 官网联系厂商索取，无直链 | 备选 aarch64 donor |
| GitHub | — | 0 命中公开 aarch64 OH rootfs/系统分区仓 | — |

> 老包直链（备查，可能过期）：
> `http://update.dbankcdn.com/download/data/pub_13/HWHOTA_hota_900_9/a3/v3/3tlkMNeBSxWqNthH3x2tXQ/full/update_full_base.zip`

### 2.1 Pura70 Pro 选型核实（2026-12-23）

- **支持情况**：华为官网 HarmonyOS 6.1 正式版支持名单含 **HUAWEI Pura 70 Pro**（同系列
  70 / 70 Pro / 70 Pro+ / Ultra 均在列）。
- **API 版本链（华为开发者官方）**：
  `6.0.0(20) < 6.0.1(21) < 6.0.2(22) < 6.1.0(23) < 6.1.1(24) < 26.0.0`；
  `5.1.1(19) < 6.0.0(20)`。OpenHarmony 6.0 Release = **API 20**；HarmonyOS 6.0.0 Release
  SDK 基于 Ohos_sdk_public 6.0.0.47（API 20 Release），与我们 NDK 同源基线。
- **对齐判断**：Pura70 Pro 升级到 **HarmonyOS 6.0（API20）/ 6.1（API23/24）** 后的全量包，
  运行时级别 ≥ 我们 NDK API-20，方向正确（NDK 头 ≤ 运行时）。**出厂 NEXT 5.0 / API12 老包
  不可配 API20**。
- **硬件差异**：Pura70 Pro 为骁龙 8 Gen3 / Adreno 750，与 munch（Kona / Adreno 650）不同芯片；
  我们只抽 OH 用户态视口库（napi / native_window / native_buffer / native_fence / ohinput 等），
  GPU 厂商库不抽。
- **获取方式**：6.0/6.1 全量包无公开直链，需在该设备上连热点/路由抓包取 dbankcdn 直链；
  公开论坛 2024-10 那个包是出厂 NEXT（API12），仅作解包链路/格式参照。

### 2.2 推荐机型排序（2026-12-23）

选型准则：aarch64；系统 API ≥ 20（最好 6.1 / API23-24）；标准手机系统（视口库闭包全）；
旗舰存量大、全量包好找。这几代华为旗舰均为麒麟（Maleoon GPU），我们只抽 OH 框架用户态
视口库、不抽 GPU 厂商库，芯片平台不影响 donor 抽取。

| 优先级 | 机型 | 芯片 | 系统/API | 说明 |
| :--- | :--- | :--- | :--- | :--- |
| **首选** | Mate 80（VYG-AL00）/ Mate 80 Pro / Pro Max / RS | 麒麟 9020 / 9030 / 9030 Pro | 出厂 HarmonyOS 6.0.0（API20），6.1 名单内可升 | 2025-11 最新旗舰，系统最干净、OH 库版本最新最全 |
| 次选 | Pura 80 / 80 Pro / Pro+ / Ultra | 麒麟 | 6.1 正式名单 | 新机，系统版本新 |
| 次选 | Mate 70 / 70 Pro / Pro+ / RS / Air | 麒麟 9020 等 | 6.1 正式名单 | 上一代旗舰，包存量大 |
| 再次 | Pura 70 / 70 Pro / Pro+ / Ultra、Mate 60 系列 | 麒麟 9010 / 9000S | 可升 6.1，出厂 NEXT 基线 | 出厂较早，升级后库 API 级别需实测 ≥20 |
| 避开 | 畅享 70X、nova 12-15 低端、Pocket 2 折叠、穿戴/车机/平板 | — | — | 图形栈裁剪或非标准手机系统；平板仅作末选 |

**找包要点**：
- 要该机型**升级到 6.0/6.1 之后**的全量 OTA 包（`update_full_base.zip` / `UPDATE.APP`），
  不要出厂 NEXT 5.0（API12）包。
- 抓包：设备连热点/路由，设置 > 软件更新 > 检查更新/下载完整包，抓 `update.dbankcdn.com`
  下载地址。
- 到手按 §3.4 解 EROFS、§4 审计：aarch64、API ≥ 20、NEEDED 闭包可满足、符号对齐 NDK 桩库。

## 3. 抽取步骤（持久卷，禁 /tmp）

工作目录：`/home/user/harmony-munch/donor-hmos/`

### 3.1 下载全量包（断点续传）
```bash
cd /home/user/harmony-munch/donor-hmos
curl -C - --retry 5 --retry-delay 3 -o update_full_base.zip "<dbankcdn 直链>"
sha256sum update_full_base.zip
```

### 3.2 解 zip 取 UPDATE.APP
```bash
unzip -o update_full_base.zip -d full_base/
# 主包 full_base/UPDATE.APP；另有 META-INF/、build_tools.zip、ptable.img、*.mbn 等元数据
```

### 3.3 拆 UPDATE.APP 得分区镜像
两条工具路线（任选其一，按需在持久卷备一份，不往 /usr 装）：
- `https://github.com/marcominetti/split_updata.pl`（perl，拆 Huawei UPDATE.APP）
- `https://gitcode.com/hu60/update_unpackaging_tools`（python3 `unpack_update_bin.py`，解 update.bin）

拆出 `SYSTEM.IMG`（EROFS）、`VENDOR.IMG`、`SYS_PROD.IMG` 等；**donor 视口库取自 SYSTEM.IMG**。

### 3.4 解 EROFS SYSTEM.IMG（本轮实测链路，2026-12-23）

> 实测环境无 root / 无 loop 设备，`mount -t erofs` 被容器拒绝（Operation not permitted），
> 不能挂载；持久卷旧版 erofs-root 的 dump/fsck 不带文件抽取。改用**上游 erofs-utils 编译出的
> dump.erofs**，用 `--nid=# --cat` 按 inode 解压单个文件落盘，再 `file` / `readelf -d` 审计。

上游源码已 clone 并编译到持久卷：
`/home/user/harmony-munch/toolchain/erofs-new/usr/bin/`（`dump.erofs` / `fsck.erofs` / `mkfs.erofs`），
依赖库隔离在 `erofs-new/lib/`（liblz4/libzstd/libz/libcrypto），`LD_LIBRARY_PATH` 指过去即可。

```bash
export LD_LIBRARY_PATH=/home/user/harmony-munch/toolchain/erofs-new/lib:$LD_LIBRARY_PATH
ER=/home/user/harmony-munch/toolchain/erofs-new/usr/bin
# 1) 看 superblock / 目录树
$ER/dump.erofs -s SYSTEM.img
$ER/dump.erofs --path=/system/lib64 --ls SYSTEM.img
# 2) 按 nid 抽单个库落盘（--cat 走解压路径，symlink 输出目标名）
$ER/dump.erofs --nid=<nid> --cat SYSTEM.img > out/libxxx.z.so
file out/libxxx.z.so
readelf -d out/libxxx.z.so | grep NEEDED
```

四张镜像（SYSTEM / CHIP_PROD / SYS_PROD / VENDOR）均为 EROFS，superblock 在偏移 `0x400`，
块大小 4096；压缩含 lz4/zstd，解压由 dump.erofs 内置完成。

### 3.5 抽视口运行时库（实测分布）

老包 SYSTEM.img `/system/lib64/` 下库按子目录分层（实测 nid 已核）：

| 子目录 | 内容 | 本轮抽到的关键库 |
| :--- | :--- | :--- |
| 顶层 `lib64/` | 框架 / 渲染 / 窗口 / vsync | `librender_service.z.so`、`librender_service_base.z.so`、`librender_service_client.z.so`、`libgraphic_broker_client/proxy/stub.z.so`、`libgraphic_utils.z.so`、`libgraphics_effect.z.so`、`libhyper_graphic_manager(+ext).z.so`、`libwindow_animation.z.so`、`libwindow_extension.z.so`、`libnative_vsync.so`、`libvsync.z.so`、`libdvsync.z.so`、`libchipset_vsync(+proxy_1.0).z.so`、`libnative_image.so`、`libcreate_pixelmap_surface.z.so`、`lib2d_graphics.z.so`、`libnative_drawing_ndk.z.so`、`libace_ndk.z.so` |
| `platformsdk/` | napi 核心栈 | `libace_napi.z.so`、`libnapi_common.z.so`、`libnapi_base_context.z.so`、`libnapi_ability_common.z.so`、`libdrawing_napi_impl.z.so`、`libimage_napi.z.so` 等 |
| `module/` | 业务能力 napi | `libgraphic_broker_native_napi.z.so`、`libwindow_napi.z.so`、`libdisplay_napi.z.so`、`libscreen_napi.z.so` 等 |
| `ndk/` | NDK 接口 | `libnative_window_manager.so`、`libhitrace_ndk.z.so` 等 |
| `chipset-pub-sdk/` | surface / buffer HDI | `libsurface.z.so`（`libnative_window.so`、`libnative_buffer.so` 均为指向它的 symlink）、`libdisplay_buffer_hdi_impl_v1_2.z.so`、`libdisplay_buffer_proxy_1.2.z.so` |

> 本工程 napi 桩 NEEDED 三件套在老包内定位：
> `libace_napi.z.so`（platformsdk）、`libace_ndk.z.so`（顶层）、`libnative_window.so` → `libsurface.z.so`（chipset-pub-sdk）。

### 3.6 老包（API12）实测结论（2026-12-23）

- **样本**：Pura70 Pro+ HBN-AL10，麒麟 9010，构建 2024-10-18，HarmonyOS **NEXT / API12**（出厂老包）。
- **架构**：抽到的 24 个目标库全部 `ELF 64-bit ARM aarch64`，非 arm32 / 3516。
- **闭包样例**：`libnative_vsync.so` NEEDED = libutils.z.so / librender_service_client.z.so / libhilog.so /
  librender_service_base.z.so / libc.so / libc++.so / libclang_rt.ubsan_minimal.so；
  `libsurface.z.so` NEEDED = libsync_fence.z.so / libutils.z.so / libdisplay_buffer_hdi_impl_v1_2.z.so /
  libhilog.so / libhitrace_meter.so / libbegetutil.z.so / libipc_single.z.so / libhicollie.z.so /
  libbeget_proxy.z.so / libc.so / libc++.so / ubsan。
- **错配判定**：老包 API12 比本工程 OH NDK（6.0.0.47 Beta1 / **API20**）低 8 级，头字段/符号/ABI 不可对齐，
  **不可配 API-20 桩**；本轮仅用于验证 OTA→EROFS→库抽取链路与库清单布局，**不入库、不进 GitHub 快照**。
- 审计落盘：`/home/user/harmony-munch/donor-hmos/audit/SYSTEM-lib64/`（aarch64 候选库 + NEEDED 已核）。

### 3.7 首选 donor：VYG-AL00（Mate 80 Pro 系列）实测（2026-12-23）

- **样本**：VYG-AL00 / AL30，dbankcdn 全量 BASE 包；cust `VYG-AL00-CUST 207.0.0.130(C00)`，
  system `207.0.0.070`，versionCode 20700130，OTA FULL；包 2026-12-02 打包。
- **版本 / API 判定**：官方开发者清单 Mate 80（VYG-AL00）基线 `6.0.0.130(SP8…)` 起即
  **HarmonyOS 6 / API 23**；本包 `207.0.0.130` 对应 **HarmonyOS 7.0.0.130**（2026-12-02 推送），
  **运行时 API ≥ 23 ≥ 本工程 NDK API20**，满足“NDK 头 ≤ 运行时”硬约束，**方向正确、可入库**。
- **解包链路（新私有封装，区别于老 McSpoon 包）**：`update.bin` 头部无标准 `0x55AA5AA5` 子块头，
  1024 对齐 EROFS superblock 不直接平铺。用 `SimomYung/unpack_huawei_package`（python3）按
  offset 178 的 component manifest 表解析：65 个组件，名称/大小逐表项读出，数据从 `data_start_offset`
  顺序排列。工具克隆在持久卷 `toolchain/unpack_huawei_package/`；提取脚本 `donor-hmos/vyg/extract-targets.py`。
- **抽出的 EROFS 分区**（superblock 偏移 0x400，块大小 4096，lz4）：`system` 3.91G、`chip_prod` 2.19G、
  `sys_prod` 3.10G、`vendor` 946M、`anco_hmos` 1.17G；`eng_system/eng_chipset` 非 EROFS 不抽。
- **三件套定位（与老包同链路）**：
  - `libace_napi.z.so` → `/system/lib64/platformsdk/`（aarch64，676264B）
  - `libace_ndk.z.so` → `/system/lib64/` 顶层（aarch64，1541608B）
  - `libnative_window.so` / `libnative_buffer.so` → symlink 指向 `libsurface.z.so`；
    真实库在 `/system/lib64/chipset-sdk-sp/libsurface.z.so`（aarch64，BuildID `3d8e3c97…`），
    `chipset-pub-sdk/libsurface.z.so` 是指向 `../chipset-sdk-sp/` 的 symlink。
- **已核 NEEDED 闭包样例**：
  - `libsurface.z.so`：ipc_single / utils / display_buffer_hdi_impl_v1_4 / eventhandler / hilog /
    hitrace_meter / begetutil / buffer_handle / sec_shared / hisysevent / configpolicy_util / cjson /
    libc / libc++ / ubsan。
  - `librender_service_client.z.so`：surface / hilog / render_service_base / 2d_graphics /
    skia_canvaskit / hitrace_meter / utils / ipc_single / image_native / color_manager /
    eventhandler / frame_analyzer / app_manager / appexecfwk_base / ffrt / frame_ui_intf /
    hisysevent / qos / concurrent_task_client / ressched_client / samgr_proxy / libc / libc++。
  - `libnative_vsync.so`：render_service_base / render_service_client / hilog / utils / ipc_single /
    libc / libc++ / ubsan。
- **符号对齐（已核，2026-12-23）**：donor `libace_ndk.z.so` 即导出全套
  `OH_NativeXComponent_*`（44 个，符号带 `@@ACE_NDK` version 后缀），与 NDK 桩
  `libace_ndk.z.so` 的 44 个 XComponent 符号**去掉 version 后缀后一一对应，无缺无余**；
  桩另含 969 个 `OH_ArkUI_*`（RenderNode/Accessibility/Pointer/Animato/…），首期视口桩
  napi 源码未直接调用 ArkUI 组件树/渲染节点 API，首期子集不强依赖。
  - ⚠️ 坑：`readelf --dyn-syms`（非 `-W`）会按列宽截断符号名，把 `OH_NativeXComponent_*`
    截成 `OH_NativeXCompon[…]`，导致 grep 漏判为 0；**符号核对必须用 `readelf --dyn-syms -W`**。
  - 已抽对照库：`libace_compatible_components.z.so`（7.33M）、`libace_engine_pa_ark.z.so`（433K）、
    `libarkruntime.so`（13.67M），三者均 aarch64 stripped，未导出 XComponent/ArkUI 视口符号。
- **闭包可满足性（二级 + 三级均在 system 分区定位，已核）**：首期 5 库二级、三级依赖
  全部可在 system.img 找到，无跨分区缺失。NEEDED SONAME 与实际文件名/子目录映射：
  - `libutils.z.so` → `chipset-sdk-sp/libutils.z.so`
  - `libeventhandler.z.so` → `chipset-sdk-sp/libeventhandler.z.so`
  - `libhilog.so` → `platformsdk/libhilog.so`
  - `libffrt.so` → `ndk/libffrt.so`
  - `libpixelmap.so` → `ndk/libpixelmap.so`
  - 顶层 `lib64/`：`librender_service_base.z.so`、`librender_service_client.z.so`、
    `lib2d_graphics.z.so`、`libskia_canvaskit.z.so`、`libcolor_manager.z.so`、
    `libhistogrammanager.z.so`、`libnative_drawing_ndk.z.so`、`libframe_analyzer.z.so`、
    `libframe_ui_intf.z.so`、`libconcurrent_task_client.z.so`、`libhilog_inner.so`、
    `librender_service.z.so`、`librender_service_proxy.z.so`
  - 其余：ipc_single(platformsdk) / begetutil / buffer_handle / sec_shared / hisysevent /
    configpolicy_util / cjson / image_native / image_napi / image_utils / egl_image /
    app_manager / appexecfwk_base / samgr_proxy / pixelmap_wrapper / udmf / libuv /
    ark_jsruntime / unwinder / hmicuuc / ucollection_client / drawable_descriptor /
    qos / hitrace_meter / hitracechain / backtrace_local / faultloggerd / ressched_client
    均在索引命中。
  - ⚠️ 坑：顶层裸文件名条目无目录前缀，按 ` <名>` 前缀空格 grep 会漏匹配；核对时用
    宽松子串 `grep -i <名>`。
  - 框架服务库（app_manager/appexecfwk_base/samgr_proxy 等）深层递归抽取 +
    `check_oh_closure.py` 全量基线回填为入库前细活；首期侧车只取视口/napi 子集，
    不要求拉全框架闭包。
- 审计落盘：`/home/user/harmony-munch/donor-hmos/audit-vyg/system-lib64/`（含 `system-lib64-INDEX.txt`、
  `closure-libs-INDEX.txt` 目录索引）。

## 4. 入库前审计（必做）

对每个候选库：
1. **架构**：`file` 确认 `ELF 64-bit LSB aarch64`（非 arm32 / 3516 / RISC-V）。
2. **NEEDED 闭包**：`readelf -d` 逐项列 NEEDED，缺失/无法满足的库不得入库；
   对照 `tools/check_oh_closure.py` 跑闭包审计。
3. **符号对齐**：与 OH NDK 桩库（`ohos-sdk-6.0/native/sysroot/usr/lib/aarch64-linux-ohos`）
   导出符号对比，桩库有而 donor 缺的符号标出。
4. **版本/ABI**：核对库内 syscap/API 属性，确认 donor 运行时级别 ≥ NDK 头级别；
   不一致则该包不可配 API-20，另找新包。
5. **libc 隔离**：donor libc 为 OHOS 自研（musl 系）；sidecar 内库必须在自己挂载
   命名空间加载，不得混入宿主 Android bionic lib 路径。

## 5. 合规边界

- 抽取的闭源库**仅用于本机移植研究**，不二次打包、不分发、不随公开仓库上传。
- 公开 core 仓合规要求同此；donor 二进制不进 GitHub 快照。

## 6. 待办 / 不确定项

- [x] 公开 API12 老包下载解包（2026-12-23）：链路已跑通，24 库全 aarch64；API12 < API20 错配，标记老包无用，不重复评估。
- [x] **首选 donor 落位（2026-12-23）**：VYG-AL00（Mate 80 Pro 系列）全量 BASE 包已下载解包，
      48 个库全核 aarch64（0 非架构混入），XComponent 44 符号与 NDK 桩一一对应，版本 API≥23≥NDK20，
      二级+三级闭包在 system 分区全部定位；方向可用，进入供体打包准备阶段。
- [x] **首期闭包分层清单（2026-12-23，r43）**：48 库按 A 入口/B 渲染/C 基础/D 框架/E ArkTS 对照五层
      归档，见 `DONOR-CLOSURE-MANIFEST.md`；A/B/C 为首期必带，D 组按需裁剪，E 组首版不打包。
- [ ] `check_oh_closure.py` 全量基线在新包 48 库上回填：未定义符号 0 泄漏到宿主 bionic 的判定待跑。
- [ ] 库内 syscap/API 级别硬判定（库内级别字符串/符号版本）最终回填 §4 第 4 项。
- [ ] 抽到 donor 后，回填 G5 §3.2 库矩阵的实际 SONAME/NEEDED，更新闭包基线。
