/* svcpatch_t.c - raw svc test program for PRX_SVCPATCH (driven by tests/svcpatch-e2e.sh).
 *
 * The path syscalls below are inline "svc #0" instructions in this executable, not libc calls, so
 * only a translation of the main program's own code (svcpatch) can map their guest paths.
 * Controls that must behave the same with or without svcpatch: a non-path raw call (getppid), an
 * app SIGTRAP handler that receives a foreign brk, a raw clone, and the same raw path calls in a
 * fork child.
 *
 * Output: one line per case, "PASS <case>" or "FAIL <case> <what>=<value>", then
 * "TRACERPID <n>" (read from /proc/self/status) and "SUMMARY pass=N fail=M".
 * Exit status 0 only when every case passes.
 *
 * usage: svcpatch_t DIR
 *   DIR: an existing guest directory given as an absolute path, e.g. /tmp/prxfe/wb-svcpatch-1234
 * build: tests/svcpatch-e2e.sh (aarch64 glibc, PT_INTERP /lib/ld-linux-aarch64.so.1, no crt files)
 */

typedef unsigned long u64;
typedef long i64;
typedef unsigned char u8;

#define AT_FDCWD (-100L)
#define O_RDONLY 0
#define O_WRONLY 01
#define O_CREAT 0100
#define O_TRUNC 01000
#define SIGTRAP_N 5
#define SA_SIGINFO 4
#define NCASES 7

/* aarch64 syscall numbers */
#define SYS_close 57
#define SYS_openat 56
#define SYS_read 63
#define SYS_unlinkat 35
#define SYS_renameat 38
#define SYS_newfstatat 79
#define SYS_getppid 173
#define SYS_clone 220
#define SYS_exit 93

extern int sigaction(int, const void *, void *);
extern int getppid(void);
extern int fork(void);
extern int waitpid(int, int *, int);
extern long write(int, const void *, unsigned long);
extern int open(const char *, int, ...);
extern long read(int, void *, unsigned long);
extern int close(int);
extern void _exit(int) __attribute__((noreturn));
extern int __libc_start_main(int (*)(int, char **, char **), int, char **, void (*)(void),
                             void (*)(void), void (*)(void), void *);

static inline __attribute__((always_inline)) long sc6(long nr, long a0, long a1, long a2, long a3,
                                                      long a4, long a5) {
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    register long x3 __asm__("x3") = a3;
    register long x4 __asm__("x4") = a4;
    register long x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                     : "memory", "cc");
    return x0;
}

static void ws(const char *s) {
    u64 n = 0;
    while (s[n]) n++;
    write(1, s, n);
}

static void wn(long v) {
    char b[24], o[24];
    int i = 0, j = 0, neg = v < 0;
    u64 u = neg ? (u64)-v : (u64)v;
    if (!u) b[i++] = '0';
    while (u) {
        b[i++] = (char)('0' + u % 10);
        u /= 10;
    }
    if (neg) o[j++] = '-';
    while (i) o[j++] = b[--i];
    write(1, o, (u64)j);
}

static char g_dir[200];
static int g_dirlen;
static volatile int g_hits;
static const char *g_what;
static long g_val;

/* a failing case sets what/val and returns 0 */
#define FAILW(w, v)              \
    do {                         \
        g_what = (w);            \
        g_val = (long)(v);       \
        return 0;                \
    } while (0)

/* out = DIR "/" name (name is short and ASCII) */
static void mkp(char *out, const char *name) {
    int i = 0, j = 0;
    while (i < g_dirlen) out[j++] = g_dir[i++];
    out[j++] = '/';
    while (*name) out[j++] = *name++;
    out[j] = 0;
}

/* 1. raw openat of an absolute guest-only path, then raw read */
static int c_openat_abs(void) {
    static const char p[] = "/etc/debian_version";
    u8 buf[64];
    long fd = sc6(SYS_openat, AT_FDCWD, (long)p, O_RDONLY, 0, 0, 0);
    long n;
    if (fd < 0) FAILW("openat", fd);
    n = sc6(SYS_read, fd, (long)buf, sizeof buf, 0, 0, 0);
    sc6(SYS_close, fd, 0, 0, 0, 0, 0);
    if (n <= 0) FAILW("read", n);
    return 1;
}

/* 2. raw create, renameat and unlink inside the test directory (a /tmp path) */
static int c_renameat_tmp(void) {
    char a[320], b[320];
    long fd, r;
    u64 st[32];
    mkp(a, "rn-a");
    mkp(b, "rn-b");
    fd = sc6(SYS_openat, AT_FDCWD, (long)a, O_WRONLY | O_CREAT | O_TRUNC, 0644, 0, 0);
    if (fd < 0) FAILW("create", fd);
    sc6(SYS_close, fd, 0, 0, 0, 0, 0);
    r = sc6(SYS_renameat, AT_FDCWD, (long)a, AT_FDCWD, (long)b, 0, 0);
    if (r) {
        sc6(SYS_unlinkat, AT_FDCWD, (long)a, 0, 0, 0, 0);
        FAILW("renameat", r);
    }
    r = sc6(SYS_newfstatat, AT_FDCWD, (long)b, (long)st, 0, 0, 0);
    sc6(SYS_unlinkat, AT_FDCWD, (long)b, 0, 0, 0, 0);
    if (r) FAILW("stat-new-name", r);
    return 1;
}

/* 3. raw newfstatat of an absolute guest-only path; st_size is at byte offset 48 */
static int c_newfstatat_abs(void) {
    static const char p[] = "/etc/debian_version";
    u64 st[32];
    long r = sc6(SYS_newfstatat, AT_FDCWD, (long)p, (long)st, 0, 0, 0);
    if (r) FAILW("newfstatat", r);
    if (st[6] == 0) FAILW("st_size", 0);
    return 1;
}

/* 4. raw non-path syscall: must work with or without svcpatch */
static int c_getppid_raw(void) {
    long v = sc6(SYS_getppid, 0, 0, 0, 0, 0, 0);
    if (v <= 0) FAILW("getppid", v);
    if (v != getppid()) FAILW("getppid-mismatch", v);
    return 1;
}

/* 5. the app's own SIGTRAP handler gets a foreign brk and resumes after it */
static void app_handler(int sig, void *info, void *ucv) {
    (void)sig;
    (void)info;
    g_hits++;
    /* ucontext on aarch64: uc_mcontext at 176, pc at +264 in the sigcontext */
    *(u64 *)((u8 *)ucv + 440) += 4;
}

static int c_sigtrap_app(void) {
    struct {
        void *h;
        u64 mask[16];
        int flags;
        void *rst;
    } sa;
    u8 *p = (u8 *)&sa;
    unsigned long i;
    for (i = 0; i < sizeof sa; i++) p[i] = 0;
    sa.h = (void *)app_handler;
    sa.flags = SA_SIGINFO;
    if (sigaction(SIGTRAP_N, &sa, 0)) FAILW("sigaction", -1);
    g_hits = 0;
    __asm__ volatile("brk #1" ::: "memory");
    if (g_hits != 1) FAILW("app-handler-hits", g_hits);
    return 1;
}

/* 6. raw clone in the main image; the child exits 7 through a raw exit */
static int c_raw_clone(void) {
    long res;
    int st = 0;
    __asm__ volatile(
        "mov x0, #17\n"
        "mov x1, xzr\n"
        "mov x2, xzr\n"
        "mov x3, xzr\n"
        "mov x4, xzr\n"
        "mov x8, #220\n"
        "svc #0\n"
        "cbnz x0, 1f\n"
        "mov x0, #7\n"
        "mov x8, #93\n"
        "svc #0\n"
        "1:\n"
        "mov %0, x0\n"
        : "=r"(res)
        :
        : "x0", "x1", "x2", "x3", "x4", "x8", "memory", "cc");
    if (res <= 0) FAILW("clone", res);
    waitpid((int)res, &st, 0);
    if (((st >> 8) & 0xff) != 7) FAILW("child-status", (st >> 8) & 0xff);
    return 1;
}

/* 7. raw path calls in a fork child (the patch and the translation survive fork) */
static int c_fork_raw_path(void) {
    char a[320];
    int st = 0;
    long pid = fork();
    if (pid == 0) {
        long fd;
        mkp(a, "fk-c");
        fd = sc6(SYS_openat, AT_FDCWD, (long)a, O_WRONLY | O_CREAT | O_TRUNC, 0644, 0, 0);
        if (fd < 0) _exit(2);
        sc6(SYS_close, fd, 0, 0, 0, 0, 0);
        if (sc6(SYS_unlinkat, AT_FDCWD, (long)a, 0, 0, 0, 0)) _exit(3);
        _exit(0);
    }
    if (pid < 0) FAILW("fork", pid);
    waitpid((int)pid, &st, 0);
    if (((st >> 8) & 0xff) != 0 || (st & 0x7f)) FAILW("child-status", (st >> 8) & 0xff);
    return 1;
}

/* TracerPid from /proc/self/status (libc calls, not raw) */
static long tracerpid(void) {
    static const char key[] = "TracerPid:";
    char buf[1024];
    long n, i, j;
    int fd = open("/proc/self/status", O_RDONLY);
    if (fd < 0) return -1;
    n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    for (i = 0; i + 10 <= n; i++) {
        for (j = 0; j < 10 && buf[i + j] == key[j]; j++) {
        }
        if (j == 10) {
            long v = 0;
            for (j = i + 10; buf[j] == ' ' || buf[j] == '\t'; j++) {
            }
            while (buf[j] >= '0' && buf[j] <= '9') v = v * 10 + (buf[j++] - '0');
            return v;
        }
    }
    return -1;
}

static int test_main(int argc, char **argv) {
    static const struct {
        const char *name;
        int (*fn)(void);
    } cases[NCASES] = {
        {"openat-abs", c_openat_abs},     {"renameat-tmp", c_renameat_tmp},
        {"newfstatat-abs", c_newfstatat_abs}, {"getppid-raw", c_getppid_raw},
        {"sigtrap-app", c_sigtrap_app},   {"raw-clone", c_raw_clone},
        {"fork-raw-path", c_fork_raw_path},
    };
    int pass = 0, fail = 0, i;
    if (argc < 2) {
        ws("usage: svcpatch_t DIR\n");
        return 2;
    }
    for (i = 0; argv[1][i] && i < (int)sizeof g_dir - 1; i++) g_dir[i] = argv[1][i];
    g_dir[i] = 0;
    g_dirlen = i;
    for (i = 0; i < NCASES; i++) {
        g_what = 0;
        g_val = 0;
        if (cases[i].fn()) {
            ws("PASS ");
            ws(cases[i].name);
            ws("\n");
            pass++;
        } else {
            ws("FAIL ");
            ws(cases[i].name);
            ws(" ");
            ws(g_what ? g_what : "unknown");
            ws("=");
            wn(g_val);
            ws("\n");
            fail++;
        }
    }
    ws("TRACERPID ");
    wn(tracerpid());
    ws("\n");
    ws("SUMMARY pass=");
    wn(pass);
    ws(" fail=");
    wn(fail);
    ws("\n");
    return fail ? 1 : 0;
}

int main_wrap(int argc, char **argv, char **envp) {
    (void)envp;
    return test_main(argc, argv);
}

/* minimal aarch64 entry (no crt files on the rootfs):
 * __libc_start_main(main, argc, argv, init, fini, rtld_fini, stack_end) */
__asm__(
    ".global _start\n"
    ".type _start,%function\n"
    "_start:\n"
    "  mov x29, #0\n"
    "  mov x30, #0\n"
    "  mov x5, x0\n"
    "  ldr x1, [sp]\n"
    "  add x2, sp, #8\n"
    "  mov x6, sp\n"
    "  adrp x0, main_wrap\n"
    "  add x0, x0, :lo12:main_wrap\n"
    "  mov x3, #0\n"
    "  mov x4, #0\n"
    "  and x7, x6, #-16\n"
    "  mov sp, x7\n"
    "  bl __libc_start_main\n"
    "  brk #0\n");
