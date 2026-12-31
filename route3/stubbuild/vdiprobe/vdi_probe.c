#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static void vlog(const char *fmt, ...) {
  char buf[2048]; va_list ap; va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
  int fd = open("/data/local/tmp/r3_vdi_probe.log", O_WRONLY|O_CREAT|O_APPEND, 0666);
  if (fd >= 0) { if (n > 0) { ssize_t w = write(fd, buf, (size_t)n); (void)w; } close(fd); }
}
__attribute__((constructor)) static void vdi_probe_ctor(void) {
  const char *env = getenv("LD_LIBRARY_PATH");
  vlog("[P] pid=%d LD_LIBRARY_PATH=%s\n", (int)getpid(), env ? env : "(null)");
  struct stat s1 = {0}, s2 = {0};
  int r1 = stat("/vendor/lib64/libdisplay_composer_vdi_impl.z.so", &s1);
  int r2 = stat("/data/munchlib/libdisplay_composer_vdi_impl.z.so", &s2);
  vlog("[P] stat vendor r=%d size=%ld ino=%ld dev=%ld ; munchlib r=%d size=%ld ino=%ld dev=%ld\n",
       r1, (long)s1.st_size, (long)s1.st_ino, (long)s1.st_dev,
       r2, (long)s2.st_size, (long)s2.st_ino, (long)s2.st_dev);
  unsigned char b1[16] = {0}, b2[16] = {0};
  int fd1 = open("/vendor/lib64/libdisplay_composer_vdi_impl.z.so", O_RDONLY);
  if (fd1 >= 0) { ssize_t rr = read(fd1, b1, 16); (void)rr; close(fd1); }
  int fd2 = open("/data/munchlib/libdisplay_composer_vdi_impl.z.so", O_RDONLY);
  if (fd2 >= 0) { ssize_t rr = read(fd2, b2, 16); (void)rr; close(fd2); }
  vlog("[P] vendor magic=%02x%02x%02x%02x munchlib magic=%02x%02x%02x%02x\n", b1[0],b1[1],b1[2],b1[3], b2[0],b2[1],b2[2],b2[3]);
  const char *paths[] = {
    "/vendor/lib64/libdisplay_composer_vdi_impl.z.so",
    "libdisplay_composer_vdi_impl.z.so",
    "/data/munchlib/libdrm.so.2",
    "/system/lib64/libc++.so",
    NULL
  };
  for (int i = 0; paths[i]; i++) {
    dlerror();
    void *h = dlopen(paths[i], RTLD_LAZY);
    const char *e = dlerror();
    vlog("[P] dlopen(%s) = %p err=%s\n", paths[i], h, e ? e : "(null)");
  }
}
