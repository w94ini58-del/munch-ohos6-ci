# munch 与 PaeoniaOS/xring 的两个硬差异（2026-12-22 实测）

## 1. AHardwareBuffer 分配器：上游在 munch 上会「静默黑屏」

`PaeoniaOS/core/hybris-bridge/src/bridge/dijun_ohos_wsi_bridge.c` 的 `dijun_ahb_allocate()`：

1. 首选 `/dev/dma_heap/system` + `DMA_HEAP_IOCTL_ALLOC`
2. 失败退 `memfd_create()`

munch 的实际情况：

- **没有 `/dev/dma_heap`**（4.19 msm 走 ION）
- `memfd` 不是 dma-buf → GPU / KMS 都导不进去

结果：分配成功、渲染成功、**屏幕黑**，且日志里全是 PASS。

修法：补 `munch_dmabuf_backend()` + `munch_ion_alloc()`（`/dev/ion`，heap 25），
先按 heap 25 试，失败再退 mask=0xffffffff。

## 2. ION ioctl 结构体没有 align 字段

munch 内核真实布局 **24 字节**：

```c
struct ion_allocation_data { uint64_t len; uint32_t heap_id_mask; uint32_t flags; uint32_t fd; uint32_t unused; };
```

通用写法若带 `size_t align` → 28 字节 → `_IOWR` 尺寸不匹配 → **EINVAL(22)**。
这跟 `android_native_base_t.reserved[4]` 写窄成 u32[4] 是同一类错误：
结构体宽度错了，报错却指向别处。

## 3. 结论：不要抄上游的 WSI 捷径

上游把 OH native window 包成 bionic `ANativeWindow` 再交给厂商 EGL；
在 munch 上这条路会踩已确认的死路（`eglCreateWindowSurface` 内部两套分配器混用，
`free(): invalid pointer` SIGABRT）。

munch 上通的链是：

```
ION 分配 → 厂商 gralloc1 建 handle → eglCreateImageKHR(NATIVE_BUFFER, ctx=NULL, 0x3140)
        → 渲染进 FBO → munch_gfx 出 dma-buf fd → munch_drm_present: PRIME_FD_TO_HANDLE
        → ADDFB2 → PAGE_FLIP → WAIT_VBLANK
```

最后一步在现网 Android 的 shell 里做不到（`/dev/dri/card0` open = EACCES 13，SELinux `u:r:shell:s0`），
必须在自编 boot.img 起的 OH 内核/init 上下文里做。
