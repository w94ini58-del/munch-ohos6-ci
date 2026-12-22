# hybris-bridge 在 munch 上的 4 个 ABI 坑（2026-12-22 定位）

全部在真机 Redmi K40S（munch / SM8250-AC / Adreno 650 / Android 17，无 root）上复现并修好。
每个都曾表现为「偶发崩溃」或「神秘 errno」，浪费过整整几版实验（gfx101–gfx113）。

## 1. `glGenFramebuffers` 不是无参函数（「偶发 SIGSEGV」的真凶）

错：`typedef unsigned (*fn_cfb)(void); fbo = gen();`
对：`typedef void (*fn_cfb)(int, unsigned *); gen(1, &fbo);`

无参调用时驱动读到的是寄存器残留垃圾：垃圾 `n` + 垃圾 `ids`，于是往任意地址写 FBO id。
`ids == NULL` 时命中 `libGLESv2_adreno.so@0x2604b0` 的 `str w21,[x23],#4`（x23=NULL）。
随机性来自寄存器残留，**不来自驱动** —— 同一份代码 gfx108 过 / gfx110 崩 / gfx111 过就是这么来的。

## 2. `android_native_base_t.reserved[4]` 是 4 个指针（32B），不是 4 个 u32（16B）

写窄了 → `sizeof(ANativeWindowBuffer) == 88`（真值 104）→ `handle` 落在 `0x58` 而不是 `0x60`
→ `eglCreateImageKHR(EGL_NATIVE_BUFFER_ANDROID=0x3140)` 稳定返回 `0x300C EGL_BAD_PARAMETER`。

真布局：`magic 0x00 / version 0x04 / reserved[4] 0x08..0x28 / incRef 0x28 / decRef 0x30 /
width 0x38 / height 0x3c / stride 0x40 / format 0x44 / usage_deprecated 0x48 / pad 0x4c /
usage(u64) 0x50 / reserved1 0x58 / handle 0x60`，`sizeof = 104`。
**自查口径：打印出来的 `version`（= sizeof）必须是 104，88 一定是错的。**

## 3. `ns_sym_raw` 是 `main()` 里的局部函数指针，不是全局符号

`extern void *ns_sym_raw(void*,void*,const char*) __attribute__((weak))` 会解析成 NULL
（弱符号没定义 → `mgfx_sym_adapter` 恒返回 NULL → 薄库报「没有 eglGetProcAddress」）。
要用文件作用域的 `static void *(*g_ns_sym_raw)(void*,void*,const char*)` 在拿到桥 API 后赋值中转。

## 4. 销毁 EGLImage 前先 `glBindTexture(GL_TEXTURE_2D, 0)`

厂商只维护一份 native-buffer image 状态：image 必须先当纹理登记（`glEGLImageTargetTexture2DOES`）
再挂 Renderbuffer，挂完解绑纹理再 `eglDestroyImageKHR`，且同一时刻只让一个 image 存活。

## 附带：为什么必须「连续跑 N 次都绿」

上面 4 条里有 2 条表现为「偶发」。任何一次 139/134 都按真 FAIL 处理，不许当偶发糊过去。
当前基线：**连续 6 次 EXIT=0**，3 缓冲零拷贝轮转 1.48–1.66 ms/帧（≈600–675 fps）。

## 上屏（scanout）的硬边界

- munch 没有 `/dev/fb0`、没有 `/dev/graphics`，只有 msm DRM。
- `/dev/dri/card0` 权限位看着是全开（crw-rw-rw-），但 shell 的 SELinux 域 `u:r:shell:s0`
  下 `open` 仍然 EACCES 13。
- 所以 page-flip 只能在自编 boot.img 起来的 OH 内核/init（uid 0、无 SELinux）里做。
  `munch_drm_present.c` 已把那套 ioctl（PRIME_FD_TO_HANDLE → ADDFB2 → PAGE_FLIP → WAIT_VBLANK）
  写好并做成自检项：进到 OH 上下文它会自动 PASS，在 Android shell 下是 XFAIL。
