/* kill_guard.h - kill(), killpg() and libc syscall(SYS_kill): a guest may signal only groups it owns.
 * Part of the prx shim (unity build: included by src/prx.c, not a standalone header).
 *
 * Why: kill(-1, sig) from a guest signalled every process of the Termux uid (the Termux app, Claude Code,
 * tmux). Rules, with pid = the kill() argument (killpg(g, s) is kill(-g, s)):
 *   pid == -1          blocked, signal 0 included (EPERM)
 *   pid == 0, pid > 0  allowed, as before
 *   pid < -1           group -pid is allowed when it is the caller's own process group, or when its leader
 *                      process has PRX_ROOTFS or PRX_SESSION in /proc/<leader>/environ (a guest group).
 *                      A group whose leader cannot be read (gone, zombie, other uid) is blocked.
 * PRX_ALLOW_KILL_ALL=1 turns the guard off. Each block writes one line to stderr and appends it to KG_LOG.
 * The log is written with raw syscalls, so KG_LOG is a host path and is not translated.
 * Not covered: raw svc kill sites (svcpatch.h patches only path calls and sigaction/sigprocmask). */
#define KG_LOG "/data/data/com.termux/files/usr/tmp/prx-kill-guard.log"

extern long time(long*);

static size_t kg_put(char*o, const char*s) {
    size_t n = strlen(s);
    memcpy(o, s, n);
    return n;
}

static size_t kg_num(char*o, long v) {
    char t[24];
    size_t k = 0, n = 0;
    unsigned long u;
    if (v < 0) {
        o[n++] = '-';
        u = (unsigned long) (-(v + 1)) + 1;
    } else u = (unsigned long) v;
    do {
        t[k++] = (char) ('0' + u % 10);
        u /= 10;
    } while (u);
    while (k) o[n++] = t[--k];
    return n;
}

static size_t kg_pad(char*o, long v) {
    o[0] = (char) ('0' + v / 10 % 10);
    o[1] = (char) ('0' + v % 10);
    return 2;
}

/* UTC wall clock, e.g. 2026-12-10T07:32:59Z */
static size_t kg_time(char*o) {
    long t = time(0), days = t / 86400, sod = t % 86400;
    long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long mp = (5 * doy + 2) / 153;
    long d = doy - (153 * mp + 2) / 5 + 1;
    long m = mp < 10 ? mp + 3 : mp - 9;
    long y = yoe + era * 400 + (m <= 2);
    size_t n = 0;
    n += kg_num(o + n, y);
    o[n++] = '-';
    n += kg_pad(o + n, m);
    o[n++] = '-';
    n += kg_pad(o + n, d);
    o[n++] = 'T';
    n += kg_pad(o + n, sod / 3600);
    o[n++] = ':';
    n += kg_pad(o + n, sod / 60 % 60);
    o[n++] = ':';
    n += kg_pad(o + n, sod % 60);
    o[n++] = 'Z';
    return n;
}

/* reads up to cap bytes of a raw path (no shim translation); buf needs cap+1 bytes; -1 if it cannot be opened */
static long kg_read(const char*path, char*buf, long cap) {
    long n = 0;
    long fd = SC4(N_openat, AT_FDCWD, path, O_RDONLY|O_CLOEXEC, 0);
    if (fd < 0) return -1;
    while (n < cap) {
        long r = sc(N_read, fd, (long) (buf + n), cap - n, 0, 0, 0);
        if (r <= 0) break;
        n += r;
    }
    sc(N_close, fd, 0, 0, 0, 0, 0);
    buf[n] = 0;
    return n;
}

/* 1 when the group pgid has a leader whose initial environment carries PRX_ROOTFS or PRX_SESSION.
   The environment is scanned as a stream in 4 KiB chunks: a guest environment can be 60 KiB or more
   (PRX_LIBPATH alone is about 30 KiB and comes before PRX_ROOTFS), so no fixed window is used.
   An unreadable leader fails closed (blocked). */
static int kg_guest_group(long pgid) {
    static const char k1[] = "PRX_ROOTFS=";
    static const char k2[] = "PRX_SESSION=";
    char path[48], buf[4096];
    size_t n = 0;
    long fd, r, i, pos = 0;
    int m1 = 1, m2 = 1, found = 0;
    if (pgid <= 0) return 0;
    n += kg_put(path + n, "/proc/");
    n += kg_num(path + n, pgid);
    n += kg_put(path + n, "/environ");
    path[n] = 0;
    fd = SC4(N_openat, AT_FDCWD, path, O_RDONLY|O_CLOEXEC, 0);
    if (fd < 0) return 0;
    while (!found && ((r = sc(N_read, fd, (long) buf, sizeof buf, 0, 0, 0)) > 0)) {
        for (i = 0; i < r && !found; i++) {
            char c = buf[i];
            if (c == 0) {          /* entries are NUL-separated: a new entry starts here */
                pos = 0;
                m1 = m2 = 1;
                continue;
            }
            if (m1 && (pos > 10 || k1[pos] != c)) m1 = 0;
            if (m2 && (pos > 11 || k2[pos] != c)) m2 = 0;
            if ((m1 && pos == 10) || (m2 && pos == 11)) found = 1;
            pos++;
        }
    }
    sc(N_close, fd, 0, 0, 0, 0, 0);
    return found;
}

/* 1 when kill(pid, ...) may go ahead */
static int kg_pid_ok(long pid) {
    long pgid;
    if (pid == -1) return 0;
    if (pid >= 0) return 1;
    pgid = -pid;
    if (pgid == (long) sc(N_getpgid, 0, 0, 0, 0, 0, 0)) return 1;
    return kg_guest_group(pgid);
}

/* one line per block: prx: blocked kill(pid, sig): <UTC time> caller_pid=N comm=NAME cmd=ARGV */
static void kg_report(const char*call, long arg, long sig) {
    char line[320], comm[16], cmd[160];
    size_t n = 0;
    long cn, i, fd;
    n += kg_put(line + n, "prx: blocked ");
    n += kg_put(line + n, call);
    line[n++] = '(';
    n += kg_num(line + n, arg);
    n += kg_put(line + n, ", ");
    n += kg_num(line + n, sig);
    n += kg_put(line + n, "): ");
    n += kg_time(line + n);
    n += kg_put(line + n, " caller_pid=");
    n += kg_num(line + n, (long) sc(N_getpid, 0, 0, 0, 0, 0, 0));
    n += kg_put(line + n, " comm=");
    cn = kg_read("/proc/self/comm", comm, sizeof comm - 1);
    while (cn > 0 && comm[cn - 1] == '\n') cn--;
    if (cn <= 0) n += kg_put(line + n, "?");
    for (i = 0; i < cn; i++) line[n++] = comm[i];
    /* comm is the loader's name for a dynamic program (ld-<rootfs>.so), so the start of argv is logged too */
    n += kg_put(line + n, " cmd=");
    cn = kg_read("/proc/self/cmdline", cmd, sizeof cmd - 1);
    for (i = 0; i < cn && i < 100; i++) line[n++] = cmd[i] ? cmd[i] : ' ';
    line[n++] = '\n';
    sc(N_write, 2, (long) line, (long) n, 0, 0, 0);
    fd = SC4(N_openat, AT_FDCWD, KG_LOG, O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC, 0600);
    if (fd >= 0) {
        sc(N_write, fd, (long) line, (long) n, 0, 0, 0);
        sc(N_close, fd, 0, 0, 0, 0, 0);
    }
}

static int kg_check(const char*call, long arg, long pid, long sig) {
    if (g_kill_all || kg_pid_ok(pid)) return 1;
    kg_report(call, arg, sig);
    return 0;
}

EXP int kill(int pid, int sig) {
    static int(*f)(int, int);
    if (!kg_check("kill", pid, pid, sig)) return (int) fail(EPERM);
    if (!f) f = nextsym("kill");
    return f(pid, sig);
}

/* glibc's killpg() calls its internal __kill, which the kill() hook above never sees: hook it too */
EXP int killpg(int pgrp, int sig) {
    static int(*f)(int, int);
    if (!kg_check("killpg", pgrp, -(long) pgrp, sig)) return (int) fail(EPERM);
    if (!f) f = nextsym("killpg");
    return f(pgrp, sig);
}
