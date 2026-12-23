# VYG donor 首期视口/napi 子集闭包清单（2026-12-23，r44）

> 供体：VYG-AL00（Mate 80 Pro 系列）全量 BASE，HarmonyOS 7.0 / API≥23 ≥ NDK API20。
> 审计落盘：`/home/user/harmony-munch/donor-hmos/audit-vyg/system-lib64/`（48 个 aarch64 ELF，0 非架构）。
> 本清单按依赖分层裁剪；**首期 sidecar 只取视口/napi 桩子集**，ArkTS 运行时与 ArkUI 组件树不进第一版供体。
> 合规：donor 闭源库仅本机移植研究，不二次打包、不分发、不随公开仓库上传。

## A. 入口层（首期必带，napi/视口桩直接链接）

| 库 | 分区路径 | 大小(B) | 说明 |
| :--- | :--- | ---: | :--- |
| `libace_ndk.z.so` | `/system/lib64/` | 1541608 | OH_NativeXComponent_* 44 符号（与桩一一对应）+ OH_ArkUI_* |
| `libace_napi.z.so` | `/system/lib64/platformsdk/` | 676264 | napi 模块注册 |
| `libsurface.z.so` | `/system/lib64/chipset-sdk-sp/` | 672624 | NativeWindow（native_window/native_buffer 符号落点） |
| `libnative_vsync.so` | `/system/lib64/` | 31336 | OH_NativeVSync（宿主桥已去 OH 化，留供体侧备用） |

## B. 渲染 / 窗口闭包（首期必带）

| 库 | 分区路径 | 大小(B) |
| :--- | :--- | ---: |
| `librender_service_client.z.so` | `/system/lib64/` | 4291776 |
| `librender_service_base.z.so` | `/system/lib64/` | 10599344 |
| `lib2d_graphics.z.so` | `/system/lib64/` | 2720040 |
| `libskia_canvaskit.z.so` | `/system/lib64/` | 11673632 |
| `libcolor_manager.z.so` | `/system/lib64/` | 25416 |
| `libbuffer_handle.z.so` | `/system/lib64/chipset-sdk-sp/` | 12184 |
| `libdisplay_buffer_hdi_impl_v1_4.z.so` | `/system/lib64/chipset-sdk-sp/` | 103304 |
| `libimage_native.z.so` | `/system/lib64/platformsdk/` | 1573384 |
| `libpixelmap.so` | `/system/lib64/ndk/` | 79512 |
| `libpixelmap_wrapper.z.so` | `/system/lib64/platformsdk/` | 12856 |
| `libframe_analyzer.z.so` | `/system/lib64/` | 49720 |
| `libframe_ui_intf.z.so` | `/system/lib64/` | 21696 |

## C. 基础工具闭包（首期必带）

| 库 | 分区路径 | 大小(B) |
| :--- | :--- | ---: |
| `libutils.z.so` | `/system/lib64/chipset-sdk-sp/` | 246360 |
| `libipc_single.z.so` | `/system/lib64/platformsdk/` | 566688 |
| `libeventhandler.z.so` | `/system/lib64/chipset-sdk-sp/` | 320248 |
| `libhilog.so` | `/system/lib64/platformsdk/` | 24656 |
| `libhilog_inner.so` | `/system/lib64/` | 296640 |
| `libffrt.so` | `/system/lib64/ndk/` | 869064 |
| `libhitrace_meter.so` | `/system/lib64/chipset-sdk-sp/` | 80936 |
| `libhitracechain.so` | `/system/lib64/chipset-sdk-sp/` | 29992 |
| `libbegetutil.z.so` | `/system/lib64/chipset-sdk-sp/` | 158944 |
| `libhisysevent.z.so` | `/system/lib64/chipset-sdk-sp/` | 80496 |
| `libconfigpolicy_util.z.so` | `/system/lib64/chipset-sdk-sp/` | 11808 |
| `libcjson.z.so` | `/system/lib64/chipset-sdk-sp/` | 34080 |
| `libsec_shared.z.so` | `/system/lib64/chipset-sdk-sp/` | 63048 |
| `libunwinder.z.so` | `/system/lib64/chipset-sdk-sp/` | 300672 |
| `libucollection_client.z.so` | `/system/lib64/chipset-sdk-sp/` | 87160 |
| `libhmicuuc.z.so` | `/system/lib64/platformsdk/` | 2490296 |
| `libuv.so` | `/system/lib64/platformsdk/` | 226088 |
| `libhistogrammanager.z.so` | `/system/lib64/` | 27648 |
| `libnative_drawing_ndk.z.so` | `/system/lib64/` | 571176 |
| `libdrawable_descriptor.z.so` | `/system/lib64/platformsdk/` | 87504 |
| `libqos.so` | `/system/lib64/ndk/` | 9160 |
| `libconcurrent_task_client.z.so` | `/system/lib64/` | 77352 |
| `libudmf.so` | `/system/lib64/ndk/` | 287472 |
| `libudmf_client.z.so` | `/system/lib64/platformsdk/` | 1039360 |

## D. 框架服务深层（首期可选，rs_client 栈按需；真机供体打包时按未定义符号裁剪）

| 库 | 分区路径 | 大小(B) |
| :--- | :--- | ---: |
| `libapp_manager.z.so` | `/system/lib64/platformsdk/` | 1195512 |
| `libappexecfwk_base.z.so` | `/system/lib64/platformsdk/` | 2033232 |
| `libsamgr_proxy.z.so` | `/system/lib64/chipset-sdk-sp/` | 213568 |
| `libressched_client.z.so` | `/system/lib64/chipset-sdk-sp/` | 245096 |

## E. ArkTS 运行时 / ArkUI 对照（首期不带，仅审计对照，不进第一版供体）

| 库 | 分区路径 | 大小(B) | 说明 |
| :--- | :--- | ---: | :--- |
| `libarkruntime.so` | `/system/lib64/` | 13671800 | ArkTS 运行时，首版桩不加载 |
| `libark_jsruntime.so` | `/system/lib64/platformsdk/` | 13878344 | JS 运行时，首版桩不加载 |
| `libace_compatible_components.z.so` | `/system/lib64/` | 7328880 | ArkUI 兼容组件 |
| `libace_engine_pa_ark.z.so` | `/system/lib64/` | 433224 | Ark 引擎 PA |

## 闭包基线（2026-12-23，r43 实测，48 库）

- **入口库直接 NEEDED 全部闭环**：`libace_ndk / libace_napi / libsurface / libnative_vsync` 的一级
  NEEDED 均落在已抽集内（libc/libc++/clang_rt 为基础豁免）。
- **桩库方向**：`libmunch_viewport.z.so` 未定义 39，OH 池满足 36、C/pthread 基础 3，疑似泄漏 **0**。
- **二级/三级缺口（未抽，首版不直接加载，记录备查）**：`tools/donor_closure_scan.py` 实测 48 库
  引出 **99 个未抽 SONAME**（rs_base/skia/2d/image_native/udmf_client 为主），含 HDI proxy、
  image/codec、dfx、分布式、密码学、vulkan/ffmpeg/media 重链；完整清单见
  `donor-hmos/audit-vyg/closure-scan-r47.txt`。首版帧由宿主 compositor 合成，不进这条深链。
  真机供体打包时按未定义符号二次裁剪。
- **⚠ 级联风险（r48 核清，打包阶段必须决策）**：`libace_napi.z.so` 直接 NEEDED
  `libark_jsruntime.so`（E 组重运行时）。实测核对：桩若以 **napi/HAP 模块**入口，注册链路本身
  就要链 `libace_napi.z.so`，库链接级联会被强制拉起 jsruntime，**无法在链接层绕开**。可规避的
  唯一路径是改用**原生桩**（不做 napi 模块，直接 ace_ndk + native_window 走 XComponent/native
  window），不链 ace_napi；否则保留 napi 入口就得随 jsruntime 一并带上其三级缺口
  （arkaotmanager/arktsbase/arktsziparchive/arktscompiler 等）。两条路线待真机运行时验证。

## 版本 / API 级别判定（r47 回填）

- 48 个库 `strings` 内**无显式 apilevel / syscap 整数字符串**；ArkUI 符号后缀（`NativeAnimateAPI_1` 等）
  是组件树 API 版本，不是系统 API level，不能用作级别判定。
- 系统级别以包元数据为准：cust `VERSION.mbn` = `VYG-LGRP1-CHN 207.0.0.130(SP8)`，versionCode
  20700130，对应 HarmonyOS 7.0.0.130，运行时 API≥23。
- 本工程 OH NDK 6.0.0.47 Beta1 / API-20；满足 **NDK 头 ≤ 运行时**硬约束（20 ≤ 23），方向可用。
- 遗留：供体实际 API 编号未在库内留痕；成批上侧车后以真机 `check_oh_closure.py` 未定义符号复核为准。

## 待办（供体打包阶段）

- [ ] 按 A/B/C 清单在侧树根盘建 OH lib64 目录，loaderconfig 指向；D 组按真机未定义符号裁剪。
- [ ] 隔离：donor OH libc（musl 系）仅在 sidecar 自己挂载命名空间加载，不得混入宿主 Android bionic 路径。
- [ ] 成批抽取后跑 `tools/check_oh_closure.py` 全量基线，核对未定义符号 0 泄漏到宿主 bionic。
- [ ] 决策 ace_napi→ark_jsruntime 级联：改原生桩不链 ace_napi 规避 jsruntime，还是保留 napi 入口并带 E 组运行时及其三级缺口。
- [ ] E 组 ArkTS/ArkUI 库留作后续应用渲染阶段再评估，首版不打包。

## 闭包收敛与 NDK 符号覆盖（r59，2026-12-23 复核）

- 补抽后审计库：merged **414**（基线 48 + extra 365 aarch64 ELF），`donor_closure_scan.py` 复核
  **0 未抽 SONAME**，extra 目录 0 非 ELF 文本。
- 补抽 NDK 封装/对齐库（system.img，regular ELF）：`libnative_drm.so`、`libnative_window_manager.so`、
  `libnative_color_space_manager.so`、`libohinput.so`、`libsync_fence.z.so`；软链别名
  `libnative_window.so`/`libnative_buffer.so` → `libsurface.z.so`（基线），
  `libnative_fence.so` → `libsync_fence.z.so`。
- NDK 桩导出符号在 donor 真机实现中覆盖核对（桩 FUNC / 真机 FUNC，桩有真机缺）：

| NDK 桩 | donor 实现 | 桩 | 真机 | 缺 |
|---|---|---:|---:|---:|
| libnative_drm.so | libnative_drm.so | 36 | 212 | 0 |
| libnative_window_manager.so | libnative_window_manager.so | 54 | 207 | 0 |
| libnative_color_space_manager.so | libnative_color_space_manager.so | 9 | 17 | 0 |
| libnative_window.so | libsurface.z.so | 35 | 1033 | 0 |
| libnative_buffer.so | libsurface.z.so | 16 | 1033 | 0 |
| libnative_fence.so | libsync_fence.z.so | 7 | 133 | 0 |

- 结论：图形/窗口面 OH NDK C 桩导出符号在 donor 实现中**全部覆盖（0 缺失）**，真机导出为超集；
  链接期用桩符号、运行期由 donor 实现解析。遗留：`libnative_drawing` 桩名 → 真机
  `libnative_drawing_ndk.z.so` 别名映射需在 ld/loaderconfig 登记；fence 所有权随帧泵对接再验。
