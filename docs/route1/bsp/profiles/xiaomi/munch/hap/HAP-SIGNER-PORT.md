# HAP 签名工具移植评估（hap-signer，参照 PaeoniaOS/core）

> 状态：**已移植编译进离线闸门**（2026-12-23，r38）。11 个源文件落在
> `bsp-munch/tools/hap-signer/`，主机 x86 gcc 编译产物
> `hap-signer/build/munch_hap_signer`，纳入 `build-bsp-tools.sh` [8/9] 步骤，
> 含空/最小 zip 优雅降级自测。默认证书目录已改为 munch 侧
> `/data/virt_service/hap-certs`。
>
> **签名成功分支离线闭环已跑通**（2026-12-23）：闸门内用 `gen-test-certs.sh`
> 生成自签测试 P-256 链（root→sub→app/prof，仅自测、禁上真机），签出最小 HAP
> 后 `--verify-only` 完整链验真输出 `VERIFY_OK`（profile/app PKCS7 + codesign
> 链到 root CA）；篡改 native lib 一字节负向用例被 codesign 哈希/merkle 拒绝
> （`verify_err`，codesign `-20`）。struct-only 分支 `VERIFY_CS_STRUCT_OK` 仍保留。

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
- 默认证书目录已由上游 O1 路径 `/data/service/el1/public/dijun_hap_installd/certs`
  改为 munch 侧 `/data/virt_service/hap-certs`（`--cert-dir` 可覆盖）。

## 4. 移植步骤（1–3 已完成，4–5 待本地 HAP 打包 / donor 阶段）

1. ✅ 拷贝 11 个文件到 `bsp-munch/tools/hap-signer/`，保留 SPDX 头。
2. ✅ 改默认证书目录为 munch 侧 `/data/virt_service/hap-certs`；`dijun_` 前缀保留（内部一致性，不影响功能）。
3. ✅ 主机 x86 gcc 编译进离线闸门 [8/9]，含空/最小 zip 优雅降级自测；
   并在闸门内跑通测试链→签名→完整链验真→篡改负向闭环（见头部状态）。
4. ✅ 本地 HAP 树字段与 `profile_gen` 解析键核对兼容：`bundleName`（depth0 或
   `app` 下 depth1）、`bundleType`、`module.type=entry`、`requestPermissions` 可选；
   标准 HAP 条目名为 `module.json`（本地 `.json5` 打包时转纯 JSON）。
5. 证书/CA 链来源待补：自测用 `gen-test-certs.sh` 自签测试链；真机侧签证书链
   按 OH 包安装规则另定（测试私钥不得上真机/正式发布）。

## 5. 待核对项（donor/真机阶段）

- [x] codesign block 的 native lib 段扫描 `libs/arm64-v8a/*.z.so`，自测 `cs_libs=1`；
      段偏移(0x0ed2e720)与 fs-verity 覆盖范围待真机 HAP 反推复核。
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
