# munch viewport HAP 占位目录（G5）

> 状态：**骨架占位，未编译、未签名、未上机**。OH NDK 头文件与 donor 运行时库到位前，
> 本目录只固化 HAP 包布局与命名映射；缺口边界见 `../viewport/ROUTE1-G5-OHNATIVE.md`。

## 布局（对照 reference `paeonia-core/device-parts/control-center/app/hap/`）

```
hap/
├── AppScope/
│   ├── app.json5                         # 包名 com.munch.viewport / API-20
│   └── resources/base/element/string.json
├── entry/src/main/
│   ├── module.json5                       # EntryAbility + XComponent 页面
│   ├── ets/entryability/EntryAbility.ets
│   └── ets/pages/Index.ets               # XComponent(id=munchViewportXc, libraryname=munch_viewport)
└── pack.info                             # 打包清单 / API 版本
```

## 命名映射（napi 侧必须一致）

| 侧 | 名称 | 说明 |
|----|------|------|
| HAP XComponent `libraryname` | `munch_viewport` | 对应原生库 `libmunch_viewport.z.so` |
| napi `nm_modname` | `munch_viewport` | `tools/munch_viewport_napi.c` `__OHOS__` 段注册 |
| XComponent id | `munchViewportXc` | napi 侧 `napi_unwrap` 取 `OH_NativeXComponent` |
| bundleName | `com.munch.viewport` | direct-install 链路识别用 |

## G5 待补

- [ ] `resources/base/media/app_icon`、`start_window_background` 等媒体资源（打包期补占位图）
- [ ] `main_pages.json` 路由 profile（pages 目录就位后补）
- [ ] ETS → napi 方法桥接（connectViewport / disconnectViewport / 状态 JSON）
- [ ] 原生 .so 编译链接进 HAP `libs/arm64-v8a`
- [ ] 签名链路：参照 `pkg-direct-install/hap-signer/`（CMS/PKCS7 + codesign block）
