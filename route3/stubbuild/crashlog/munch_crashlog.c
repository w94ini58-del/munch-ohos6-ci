/* r473 crash logger preload for appspawn tree (SceneBoard etc).
 * No libc NEEDED: unresolved symbols resolve against OH Bionic libc in process.
 * Writes signal/backtrace/raw maps to /data/local/tmp/r3_appcrash.log so /raw/appcrash retrieves it.
 */
#define NULL ((void*)0)
#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 0100
#define O_APPEND 02000
#define SIG_DFL ((void (*)(int))0)
#define SIGABRT 6
#define SIGBUS 7
#define SIGFPE 8
#define SIGKILL 9
#define SIGSEGV 11
#define SIGILL 4
#define SIGSYS 31
#define SIGTRAP 5
#define SIGPIPE 13

extern int open(const char *, int, ...);
extern long write(int, const void *, unsigned long);
extern long read(int, void *, unsigned long);
extern int close(int);
extern int getpid(void);
extern int kill(int, int);
extern void (*signal(int, void (*)(int)))(int);
extern int chmod(const char *, unsigned int);
extern int backtrace(void **, int);
extern void _exit(int);
extern int backtrace_symbols_fd(void *const *, int, int);

static int g_fd = -1;
static volatile int g_busy = 0;
static const char *LOGP = "/data/local/tmp/r3_appcrash.log";

static int slen(const char *s){ int n=0; while(s[n]) n++; return n; }
static void wstr(int fd, const char *s){ if(s) write(fd, s, slen(s)); }
static void whex(int fd, unsigned long v){ char b[19]; int i; b[0]='0'; b[1]='x'; for(i=0;i<16;i++){ int x=(v>>(60-4*i))&15; b[2+i]= (x<10)?('0'+x):('a'+x-10); } b[18]=0; write(fd,b,18); }
static void wdec(int fd, unsigned long v){ char b[24]; int i=23; b[i]=0; if(!v){ write(fd,"0",1); return;} while(v && i>0){ b[--i]='0'+(v%10); v/=10;} write(fd,b+i,23-i); }

static void munch_crashlog_handler(int sig);

static void wr_head(int fd, const char *tag){
    wstr(fd, tag); wstr(fd, " pid="); wdec(fd, (unsigned long)getpid()); wstr(fd, "\n");
}

__attribute__((constructor)) static void munch_crashlog_init(void){
    int fd = open(LOGP, O_WRONLY|O_CREAT|O_APPEND, 0666);
    if (fd >= 0) { close(fd); chmod(LOGP, 0666); }
    { int ff = open("/data/local/tmp/r3_fatal.log", O_WRONLY|O_CREAT|O_APPEND, 0666); if (ff >= 0) { close(ff); chmod("/data/local/tmp/r3_fatal.log", 0666); } }
    signal(SIGABRT, munch_crashlog_handler);
    signal(SIGSEGV, munch_crashlog_handler);
    signal(SIGBUS, munch_crashlog_handler);
    signal(SIGILL, munch_crashlog_handler);
    signal(SIGFPE, munch_crashlog_handler);
    signal(SIGTRAP, munch_crashlog_handler);
    signal(SIGSYS, munch_crashlog_handler);
    fd = open(LOGP, O_WRONLY|O_CREAT|O_APPEND, 0666);
    if (fd >= 0) {
        g_fd = fd;
        wstr(fd, "[CRASHLOG] armed pid="); wdec(fd, (unsigned long)getpid());
        wstr(fd, " exe=");
        int cf = open("/proc/self/cmdline", O_RDONLY, 0);
        if (cf >= 0) { char cb[256]; int n = (int)read(cf, cb, sizeof(cb)-1); if (n > 0) { int j; for(j=0;j<n && j<250;j++) if(cb[j]==0) cb[j]=' '; cb[n]=0; write(fd, cb, n); } close(cf); }
        wstr(fd, "\n");
    }
}

static void munch_crashlog_handler(int sig){
    int fd = g_fd;
    if (fd < 0) fd = open(LOGP, O_WRONLY|O_CREAT|O_APPEND, 0666);
    if (fd >= 0) {
        if (!g_busy) {
            g_busy = 1;
            wstr(fd, "\n=== CRASH sig="); wdec(fd, (unsigned long)sig);
            wstr(fd, " pid="); wdec(fd, (unsigned long)getpid());
            wstr(fd, " comm=");
            int cf = open("/proc/self/comm", O_RDONLY, 0);
            if (cf >= 0) { char cb[64]; int n=(int)read(cf, cb, sizeof(cb)); if(n>0) write(fd, cb, n); close(cf); } else wstr(fd,"?");
            wstr(fd, "===\n");
            void *bt[64];
            int n = backtrace(bt, 64);
            wstr(fd, "backtrace n="); wdec(fd, (unsigned long)(n<0?0:n)); wstr(fd, "\n");
            int i;
            for (i = 0; i < n && i < 64; i++) { wstr(fd, "  #"); wdec(fd, (unsigned long)i); wstr(fd, " "); whex(fd, (unsigned long)bt[i]); wstr(fd, "\n"); }
            if (n > 0) { backtrace_symbols_fd(bt, n, fd); }
            wstr(fd, "--- maps ---\n");
            int mf = open("/proc/self/maps", O_RDONLY, 0);
            if (mf >= 0) { char mb[4096]; long r; while ((r = read(mf, mb, sizeof(mb))) > 0) write(fd, mb, (unsigned long)r); close(mf); }
            wstr(fd, "=== END CRASH ===\n");
            close(fd);
        }
    }
    signal(sig, SIG_DFL);
    kill(getpid(), sig);
    _exit(128 + sig);
}
