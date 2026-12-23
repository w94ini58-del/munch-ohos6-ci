# HAP 签名工具移植评估（hap-signer，参照 PaeoniaOS/core）

> 状态：**离线评估，未移植编译**。上游源码在持久卷
> `paeonia-core/device-parts/control-center/pkg-direct-install/hap-signer/`。
> 对应 G5 HAP 工具链项；donor 运行时与 OH 编译环境到位后移植。

## 1. 上游模块拆分（11 个文件，4856 行）

| 文件 | 行数 | 职责 |
| :--- | ---: | :--- |
| `sha256_p256.c/.h` | 922/56 | 自研 SHA-256 / HMAC-SHA256；X.509 证书 DER tbsCertificate 元数据解析（issuer/serial/公钥） |
| `cms_pkcs7.c/.h` | 642/57 | 构建 DER CMS SignedData（包裹/ detached 两种），签名证书+证书链+私钥+签名时间 |
| `codesign_block.c/.h` | 894/92 | codesign block TLV（magic `0xe046c8c65389fccd`）；fs-verity SHA-256 Merkle root（4096B 块）、HAP info 段、native lib 段 |
| `profile_gen.c/.h` | 439/45 | 解析 `module.json5` / provision profile 元数据；生成 OHOS `.p7b` JSON 载荷（release/debug） |
| `zip_inflate_hap.c/.h` | 1104/140 | HAP zip 布局解析：子块描述（app sig 0x20000000 / property 0x20000001 / profile 0x20000002 / codesign 0x20000003），有界读取 |
| `dijun_hap_signer.c` | 465 | 入口 main：参数解析、读 HAP、签名/校验编排、证书目录、APL、profile 类型 |

## 2. 依赖结论（关键）

- **自包含，仅依赖 libc**：`errno/fcntl/limits/stdio/stdlib/string/sys/stat/sys/types/time/unistd`；
  **不链 OpenSSL / mbedTLS**，哈希与证书解析均自研。
- 移植到我们工具链（aarch64 gcc 或主机 x86 gcc）无需补外部加密库；编译风险低。
- 无 OH NDK 依赖，可作为**主机侧离线打包/签名工具**先编译自测，不必等 donor。

## 3. 命令行能力（上游 main）

```
--in <hap> [--out <hap>] [--cert-dir <dir>]
--apl <normal|system_basic|system_core>
--profile-type <release|debug>
--dist-type <str>
--bundle-name <str>
--signing-time <YYMMDDHHMMSSZ>   # 13 字符 UTC
--no-codesign
--verify-only
--verify-codesign-struct-only
```

- 校验模式：`--verify-only` 验 profile/app sig/codesign 子块；
  `--verify-codesign-struct-only` 只做 codesign block 结构检查（输出 `VERIFY_CS_STRUCT_OK`）。
- 上游默认证书目录 `/data/service/el1/public/dijun_hap_installd/certs`（O1 设备路径），
  **移植时改为 munch 侧目录**。

## 4. 移植步骤（待 donor/编译环境到位后执行）

1. 拷贝 11 个文件到 `bsp-munch/tools/hap-signer/`（或 `hap/` 旁），保留 SPDX 头。
2. 改默认证书目录为 munch 侧路径；去除 `dijun_` 符号前缀或保留别名（不影响功能）。
3. 先用主机 x86 gcc 编译（离线闸门内加一个签名工具构建目标），跑
   `--verify-codesign-struct-only` 对构造的样例 HAP 做结构自测。
4. 对接本地 HAP 树：`hap/entry/src/main/module.json5`、`AppScope/app.json5` 的
   bundleName/versionCode/API 与 `profile_gen` 解析字段对齐。
5. 证书/CA 链来源待补：自测可用自签测试证书；真机侧签证书链按 OH 包安装规则另定。

## 5. 待核对项（donor/真机阶段）

- [ ] codesign block 的 native lib 段（0x0ed2e720）是否覆盖我们 `libs/arm64-v8a/libmunch_viewport.z.so`。
- [ ] APL 级别（normal / system_basic / system_core）与 sidecar 特权服务声明一致。
- [ ] `--dist-type` 取值（app_gallery / os_integration 等）与 direct-install 链路匹配。
- [ ] fs-verity Merkle 段与 OH 安装器校验规则一致；必要时对照真机 HAP 反推子块布局。
- [ ] 签名时间/证书有效期策略；调试包（debug profile）与发布包区分。

## 6. 与本地现状对接

- 本地 HAP 树：`hap/AppScope/app.json5`（bundleName `com.munch.viewport`，API-20）、
  `hap/entry/src/main/module.json5`、`hap/entry/src/main/ets/...`、
  `hap/entry/src/main/types/ohos.munch_viewport_napi.d.ts`、`hap/pack.info`。
- napi 模块名 `munch_viewport`，XComponent libraryname `munch_viewport`，id `munchViewportXc`；
  签名工具不改动这些映射，只在 HAP 尾部写签名/profile/codesign 子块。
