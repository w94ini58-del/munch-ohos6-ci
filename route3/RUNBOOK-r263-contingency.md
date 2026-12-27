# r263 兜底桩应急装配 runbook（离线预备，未上机）

## 触发条件
r262 真机收割 verdict.txt 出现下列任一情况，再装配 r263；未出现则不动 r262。
- foundation/BMS 再次崩溃，回溯落在 UpdateHapToken / DeleteToken 符号；
- 落库或卸载链路返回令牌相关拒权，且日志命中 UpdateHapToken / DeleteToken；
- 已确认 VerifyAccessToken / InitHapToken 桩生效，仍卡在令牌变更/删除步骤。

## 已预备产物（VM 持久卷）
- 源码：`stubbuild/fallback/munch_at_stub_ext.c`、`munch_at_stub_ext.map`
- 产物：`stubbuild/fallback/libmunch_at_stub_ext.z.so`，16 个 `@@1.0` 导出，无 NEEDED/未定义符号
- 相对 r262 增量：UpdateHapToken 3 参/4 参、DeleteToken 1 参/2 参，零值成功桩；
  GetHapTokenInfo 属查询类，**未拦截**，待真机日志确认后再定。

## 装配步骤（VM，持久卷路径）
```
cd /home/user/harmony-munch/build/route3
# 1. 备份 r262 桩
cp rd/munchlib/libmunch_at_stub.z.so baks/libmunch_at_stub.z.so.r262.bak
# 2. 覆盖为扩展桩
cp stubbuild/fallback/libmunch_at_stub_ext.z.so rd/munchlib/libmunch_at_stub.z.so
# 3. 核验导出 16 个 @@1.0、无 NEEDED
/home/user/harmony-munch/toolchain/bin/aarch64-linux-gnu-nm -D --defined-only rd/munchlib/libmunch_at_stub.z.so | grep -c '@@1.0'
/home/user/harmony-munch/toolchain/bin/aarch64-linux-gnu-readelf -d rd/munchlib/libmunch_at_stub.z.so | grep -i needed
# 4. fresh cpio 重打包（不要 --reuse-gz）
python3 mk-route3-img.py boot-route3-r263.img
# 5. 算哈希
sha256sum boot-route3-r263.img
```

## 上机挂链
1. FileBatchUpload 上传镜像 → 得到 CDN url；
2. Windows 下载到 `C:\Users\Admin\autopilot\devices\munch-k40s\images\r263.img`，比对 SHA256；
3. 写 `next.txt` 单行：`r263|<CDN url>|<sha256hex64>`；
4. 守护 5s 轮询，设备出 fastboot/adb/OH 即自动 `fastboot boot`（免写盘，可回滚）。

## 回滚
- r263 异常：删 next.txt，设备回上一可用镜像；原厂兜底 `k40s\r95\boot_a_stock_android17.img` 未写分区。
- 桩回退：`cp baks/libmunch_at_stub.z.so.r262.bak rd/munchlib/libmunch_at_stub.z.so` 后重打包。

## 不做的事
- 不在 r262 日志未证实前预打包 r263；
- 不拦截 GetHapTokenInfo（查询返回错误数据比不返回更难定位）；
- 不改 rd/init，除非 r262 收割暴露 init 侧问题。
