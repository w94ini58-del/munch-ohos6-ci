/* munch_ion_alloc —— munch 上没有 /dev/dma_heap，只有 /dev/ion 的补齐层
 *
 * 为什么必须有这一层（2026-12-22 读 PaeoniaOS/core 得到的结论）：
 *   PaeoniaOS 的 AHardwareBuffer 分配只有两条路：
 *     1) /dev/dma_heap/system + DMA_HEAP_IOCTL_ALLOC   ← munch **没有这个节点**
 *     2) memfd_create 兜底                              ← 不是 dma-buf，GPU/KMS 都导不进去
 *   所以直接搬上游代码到 munch，会静默走 memfd，表现是"能分配、能画、黑屏"。
 *   munch 的正确分配器是 ION（system heap = 25），本文件就是那条路。
 */
#ifndef MUNCH_ION_ALLOC_H
#define MUNCH_ION_ALLOC_H

#include <stddef.h>

/* 分配 len 字节的 ION system-heap 缓冲；成功 0 并把 dma-buf fd 写回 out_fd。
 * 失败返回负 errno。调用方负责 close(out_fd)。 */
int munch_ion_alloc(size_t len, int *out_fd);

/* 与 gralloc 无关的 CPU 映射检查：mmap 整块，写一个像素，再读回同值。1 = 通过 */
int munch_ion_mapcheck(int fd, size_t len);

/* 0 = 有 /dev/dma_heap/system；1 = 只有 /dev/ion（munch 现状）；-1 = 都没有 */
int munch_dmabuf_backend(void);

#endif
