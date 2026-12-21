# M1c 实测结论（2026-12-21 夜）

## 一、已经跑通的（不要再怀疑、不要再重验）
1. **`fastboot boot` + header v3 是通的，内核确实被执行了。**
   - 探针 init 自己调 `reboot(2)`，上机后 `Booting OKAY` → +5s USB 掉 → +49s 自己回 ADB。
   - 44s 间隔 ≈ 30s Android 冷启动 + init 里 10s 档延迟，归因闭合。
2. **ramdisk 必须 `cpio -o -H newc`（tools/mk-initramfs.sh）打包。**
   - 手写 newc 归档（即便 `cpio -it` 能正常列出）会让 ABL 报
     `Failed to load/authenticate boot image: Load Error`，传输阶段已 OKAY，是装载/校验阶段拒的。
   - 对照组：同一内核、同一 cmdline，只换 ramdisk 打包方式 → 官方打包 OKAY，手搓被拒。
3. **ABL 拒镜像时会把设备安全留在 fastboot**（不黑屏、不用按电源键）。
   只有“被接受但内核挂死”才会彻底失联 —— 所以迭代时优先推“最坏只报错”的镜像。

## 二、已证实不通的（别再试）
- **header v3 的 cmdline 不被 ABL 使用**：`console=`、`panic=30`、`earlycon=` 全部无效。
  判定逻辑必须写在 init 里（自杀重启 / 写文件），不能指望 cmdline。
- **`fastboot boot` 的镜像是 ABL 直接跳转的**，跳转后 ABL 不再持有 USB：
  内核一旦卡死就同时失去 adb / fastboot / 串口，只能人工长按电源键。
- **gadget CDC-ACM 控制台在厂商 DT 下起不来**：`+49s` 那次没有任何新串口，
  高度指向 `/sys/class/udc` 为空 —— mainline dwc3 不匹配厂商 DT 的 `qcom,dwc3`。
- PC 侧只有 `COM1`（主板口），手机没有可用的硬件 UART。

## 三、当前主通道（M1c）
init（`init/probe-v5.c`）直接把证据写成文件：

```
userdata 分区（/sys/class/block/*/uevent 按 PARTNAME=userdata 找）
  -> mount f2fs/ext4 至 /mnt
  -> 写 /mnt/local/tmp/munch-probe.txt
     （cmdline / uname / model / devices_deferred / udc / drm / tty
      / 整个 /sys/firmware/devicetree/base 递归 dump
      / raw /sys/firmware/fdt 十六进制 / /dev/kmsg 全量 dmesg）
  -> umount -> reboot(2)
主机：adb pull /data/local/tmp/munch-probe.txt
```

为什么这条路：不依赖串口、不依赖 gadget、不碰分区表、不需要 root。
它要求内核带 `F2FS_FS` + `FS_ENCRYPTION`（否则挂不上 userdata），已在 workflow S3 里打开。

## 四、下一步顺序
1. 拿到 munch-probe.txt → 看 `devices_deferred` 与 dmesg，定位 dwc3/PHY 为何不 probe。
2. 拿 dump 里的 **raw fdt** 当真实 munch 设备树基座，在这一份上改，而不是拿 elish 猜。
   （Android 侧 `/proc/device-tree` 是 root 600，shell 读不了，所以只能从我们自己内核里 dump。）
3. 有可用 DT 后：USB2 只跑 dwc3 + hsphy → gadget 控制台 → 再上 M2（显示/OH 用户态）。

## 五、纪律
- 改 `init/**` 或 workflow 会 cancel 正在跑的编译（`concurrency.cancel-in-progress: true`），只能在空档推。
- 固定下载：`/releases/download/latest/boot-munch.img`；状态看 `status.txt`（会说谎，以 Actions API 为准）。
