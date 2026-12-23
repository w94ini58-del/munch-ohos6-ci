#include "munch_ion_alloc.h"

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

/* ION ABI（已真机验证）：ION_IOC_ALLOC = _IOWR('I',0,struct ion_allocation_data) */
/* munch 内核（4.19 msm）的真实布局：24 字节，没有 align 字段！
 * 写成 size_t align 会让 _IOWR 尺寸变 28 → EINVAL(22)。已在真机验证。 */
struct ion_allocation_data {
    uint64_t len;
    uint32_t heap_id_mask;
    uint32_t flags;
    uint32_t fd;        /* 返回的 dma-buf fd */
    uint32_t unused;
};

#define ION_IOC_MAGIC  'I'
#define ION_IOC_ALLOC  _IOWR(ION_IOC_MAGIC, 0, struct ion_allocation_data)

#define ION_HEAP_SYSTEM_ID 25      /* munch 实测 */

int munch_ion_alloc(size_t len, int *out_fd)
{
    int fd = open("/dev/ion", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;

    struct ion_allocation_data req;
    memset(&req, 0, sizeof req);
    req.len = (uint64_t)len;
    req.heap_id_mask = 1u << ION_HEAP_SYSTEM_ID;
    req.flags = 0;

    if (ioctl(fd, ION_IOC_ALLOC, &req) < 0) {
        /* 系统堆号可能被 OEM 改过：退化成"任意堆"再试一次 */
        memset(&req, 0, sizeof req);
        req.len = (uint64_t)len;
        req.heap_id_mask = 0xffffffffu;
        req.flags = 0;
        if (ioctl(fd, ION_IOC_ALLOC, &req) < 0) {
            int e = errno;
            close(fd);
            return -e;
        }
    }
    close(fd);

    /* ion 返回的 fd 就是可用的 dma-buf：gralloc / DRM / EGL 都按 fd 用 */
    if (out_fd) *out_fd = (int)req.fd;
    return 0;
}

int munch_ion_mapcheck(int fd, size_t len)
{
    if (fd < 0 || len == 0) return 0;
    unsigned char *p = (unsigned char *)mmap(NULL, len, PROT_READ | PROT_WRITE,
                                             MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) return 0;
    uint32_t v = 0x11223344u;
    memcpy(p, &v, sizeof v);
    msync(p, 4096, MS_SYNC);
    __sync_synchronize();
    int ok = (memcmp(p, &v, sizeof v) == 0);
    munmap(p, len);
    return ok;
}

int munch_dmabuf_backend(void)
{
    if (access("/dev/dma_heap/system", R_OK) == 0) return 0;
    if (access("/dev/ion", R_OK) == 0) return 1;
    return -1;
}
