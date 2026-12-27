#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <errno.h>
#include <sys/time.h>
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: wifictl CMD...\n"); return 2; }
    const char *path = "/var/run/wpa_supplicant/wlan0";
    int fd = -1;
    for (int i = 0; i < 30; i++) {
        fd = socket(AF_UNIX, SOCK_DGRAM, 0);
        if (fd >= 0) {
            struct sockaddr_un a; memset(&a, 0, sizeof a); a.sun_family = AF_UNIX;
            snprintf(a.sun_path, sizeof a.sun_path, "%s", path);
            struct sockaddr_un l; memset(&l, 0, sizeof l); l.sun_family = AF_UNIX;
            snprintf(l.sun_path, sizeof l.sun_path, "%s", "/tmp/wifictl.sock");
            unlink(l.sun_path);
            bind(fd, (struct sockaddr *)&l, sizeof l);
            if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) break;
            close(fd); fd = -1;
        }
        usleep(250000);
    }
    if (fd < 0) { fprintf(stderr, "connect %s failed: %s\n", path, strerror(errno)); return 1; }
    struct timeval tv; tv.tv_sec = 2; tv.tv_usec = 0; setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    char cmd[512]; int n = 0;
    for (int i = 1; i < argc && n < (int)sizeof cmd - 2; i++) { n += snprintf(cmd + n, sizeof cmd - n, "%s%s", i > 1 ? " " : "", argv[i]); }
    char req[600]; int rn = snprintf(req, sizeof req, "%s", cmd);
    if (send(fd, req, rn, 0) < 0) { perror("send"); return 1; }
    for (;;) {
        char b[4096]; ssize_t r = recv(fd, b, sizeof b - 1, 0);
        if (r <= 0) break;
        b[r] = 0; fputs(b, stdout);
        if (r >= 3 && strncmp(b, "OK\n", 3) == 0) break;
        if (r >= 5 && strncmp(b, "FAIL\n", 5) == 0) break;
    }
    close(fd);
    return 0;
}
