# hybris-bridge on Redmi K40S (munch / SM8250-AC / Adreno 650)

把 PaeoniaOS 的 `hybris-bridge` 移植到 munch：用隔离命名空间在宿主进程内直接加载高通
Adreno 厂商图形栈（`libEGL_adreno` / `libGLESv2_adreno` / `libgsl` / `libllvm-glnext`），
目标是在没有 Android 运行时的进程里出图，并接 DRM/KMS 上屏。

## 真机状态（21181a0d，2026-12-22）

```
厂商 DSO 闭包加载（ns_load_live_batch 34 DSO）  闸门 PASS（preflight FAIL=0）
EGL / GLES 入口 + gralloc1 零拷贝出帧           shell 真机 PASS（gfx114/121/122）
DRM/KMS 上屏通路（PRIME→ADDFB2→SETCRTC→flip）   drm8 真机全链路 PASS（屏摄七彩色带）
GPU 出帧 → KMS 上屏 接合探针                    离线构建完成，待手机上线 fastboot boot
```

## 两条已分别跑通的通路

1) **GPU 出帧**（`munch_gfx.c`）：进程内直造 HIDL mapper（不走 binder），gralloc1 分配
   RGBA8888 零拷贝缓冲，EGLImage 先登记纹理再挂 renderbuffer（Adreno 空指针崩的坑），
   FBO 渲染；缓冲第 0 个 fd 即 gralloc dma-buf，可直接交 KMS scan-out。

2) **KMS 上屏**（`munch_drm_present.c`）：裸 DRM ioctl——开 card、选 connector/crtc、
   取模式表、PRIME_FD_TO_HANDLE、ADDFB2 导入、SETCRTC 首帧点亮、page-flip + wait-vblank。
   dma-buf → fb 按 fd 缓存，避免每帧新建 GEM handle 耗尽内核对象。

## 关键坑（已真机踩平，别再踩）

- **TPIDR_EL0 / TCB**：`DIJUN_NO_TCB=1`，不要把线程指针切到 bionic TCB；厂商库回调宿主
  `malloc` 时 glibc 按自己 TCB 布局解析 TLS，会直接踩穿栈。
- **libc++ 全局构造**：`DIJUN_SKIP_INIT=libc++.so`，iostream/locale 全局构造依赖 bionic
  运行时，宿主上必崩；符号照常解析，只跳过 `DT_INIT/INIT_ARRAY`。
- **gralloc1 ABI**：`dlsym("HMI")`；`open(module,"gralloc",&dev)`（只认 `"gralloc"`）；
  函数表全 NULL 时走导出 mangled 名。真 handle：numFds=2、numInts=22。
- **pitch 单位**：`mp_import` 的 pitch 是**字节**；`mp_present` 传**像素** stride（内部 ×4）。
  传像素值进 ADDFB2 必 EINVAL。
- **GETCONNECTOR 二段清零**：第二段必须把 pass1 回填的 count/props/values/encoders 全清零，
  否则内核按原计数 `copy_to_user(0)` → EFAULT(14)。
- **4.19 SETCRTC 老布局**：`set_connectors_ptr` 打头（`mp_crtc_old`）；5.7+ 才是 crtc_id 打头。
- **ION 24 字节布局**：无 `align` 字段；写成 28 字节 → EINVAL(22)。system heap=25，
  失败退 `0xffffffff` 任意堆。
- **无 /dev/fb0、无 /dev/graphics、无 /dev/dma_heap**；shell 上下文 open card0 仍 EACCES(13)，
  上屏只能在自编 boot.img 的 root/无 SELinux init 上下文验证。

## 源码布局

```
hybris/src/
  gfx-selftest.c            真机自检 + --audit/--probe；内含导出入口 gfx_bootstrap()/gfx_host_sym()
  gfx_host.h                自举契约（ns/EGL dpy/cfg/ctx + 两参符号适配器）
  munch_bionic_host_shim.c  bionic→glibc 宿主垫片（~88 项，不兼容 ABI 明确 ENOSYS）
  munch_gfx.c / .h          EGL + gralloc1 零拷贝出帧薄库
  munch_drm_present.c / .h  裸 DRM/KMS 上屏层
  munch_ion_alloc.c / .h    ION 分配层（无 dma_heap 节点；24B 布局坑）
  probe-gfx.c               PID1 接合探针：bind devlibs → DRM 开卡 → gfx_bootstrap → 双缓冲轮流上屏
hybris/tools/
  preflight.py              上机前离线闸门（闭包/符号/垫片/截断/新鲜度分级，FAIL=0 才可打包）
  mk-probe-img.py           newc cpio + gzip + pack-boot.py 打探针 boot.img
  check_closure.py          DSO DT_NEEDED 闭包复核
  gen_gles_syms_munch.py    生成 GLES 符号表
hybris/DEVLIB-MANIFEST.txt  60 个厂商库（20M raw / gz≈6.9M）镜像清单与 bind 约定
```

> 注：体积较大的 `.c` 源（gfx-selftest.c / munch_bionic_host_shim.c / munch_gfx.c /
> munch_drm_present.c / probe-gfx.c）与 preflight/mk 脚本随任务存档包分发，持久卷
> `/home/user/harmony-munch/build/hybris/` 为权威正本；本仓库先入库头文件、契约与清单。

## 复现

- 工具链与产物在持久卷 `/home/user/harmony-munch/`（`toolchain/`、`hdr/include/`、`build/hybris/`）；
  禁止用 `/tmp`、`/usr`（会被周期清空）。
- 探针镜像：`python3 hybris/tools/mk-probe-img.py out.img --kernel ./kernel.bin --init ./probe-gfx --rd ./rd-probe`。
- 回传：NCM gadget `ncm.usb0`，设备 `192.168.42.1/24`，HTTP `:8080 GET /log`。
- 补丁见 `hybris/0001-loader-skip-init-and-no-tcb.patch`。
