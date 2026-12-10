/* kill_guard.h - kill(), killpg(), tgkill(), sigqueue() and libc syscall(SYS_kill/tgkill/tkill): a guest may
 * signal only processes and groups it owns. Part of the prx shim (unity build: included by src/prx.c).
 *
 * Why: kill(-1, sig) from a guest signalled every process of the Termux uid (the Termux app, Claude Code,
 * tmux). Rules, with pid = the kill() argument (killpg(g, s) is kill(-g, s)):
 *   pid == -1          blocked, signal 0 included (EPERM)
 *   pid == 0           allowed (the caller's own group)
 *   pid > 0            allowed when sig == 0 (liveness probe), when pid is the caller, when pid is in the caller's
 *                      process group (static and Go children of the guest job), or when pid's own environment has
 *                      PRX_ROOTFS or PRX_SESSION (a guest process). Otherwise blocked. A pid that does not exist
 *                      passes, so the kernel answers ESRCH.
 *   pid < -1           group -pid is allowed when it is the caller's own process group, or when its leader
 *                      process has PRX_ROOTFS or PRX_SESSION in /proc/<leader>/environ (a guest group).
 *                      A group whose leader cannot be read (gone, zombie, other uid) is blocked.
 * tgkill(tgid, tid, sig) is judged by its tgid as kill(tgid, sig); tgid <= 0 is passed on (the kernel's EINVAL).
 * tkill(tid, sig) is judged the same way by its tid (a thread id; getpgid and /proc/<tid> work for threads).
 * sigqueue(pid, sig, v) is judged as kill(pid, sig).
 * PRX_ALLOW_KILL_ALL=1 turns the guard off. Each block writes one line to stderr and appends it to KG_LOG.
 * The log is written with raw syscalls, so KG_LOG is a host path and is not translated.
 * Raw svc sites: svcpatch.h routes trapped kill, tgkill and tkill through syscall() below, so they hit these
 * rules too (aarch64 dynamic programs that the svc patch covers). Static binaries and Go raw svc are not covered. */
#define KG_LOG "/data/data/com.termux/files/usr/tmp/prx-kill-guard.log"
#define ESRCH 3   /* kg_proc_ok: a pid that does not exist is left to the kernel (ESRCH) */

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

/* 1 when process pid has PRX_ROOTFS or PRX_SESSION in its initial environment (/proc/<pid>/environ).
   The environment is scanned as a stream in 4 KiB chunks: a guest environment can be 60 KiB or more
   (PRX_LIBPATH alone is about 30 KiB), so no fixed window is used. The scan does not depend on the order of the
   variables; the login and exec paths do set PRX_ROOTFS before PRX_LIBPATH, which is incidental.
   An unreadable process fails closed (0). kg_pid_ok uses it for a process (pid > 0) and for a group leader. */
static int kg_guest_proc(long pid) {
    static const char k1[] = "PRX_ROOTFS=";
    static const char k2[] = "PRX_SESSION=";
    char path[48], buf[4096];
    size_t n = 0;
    long fd, r, i, pos = 0;
    int m1 = 1, m2 = 1, found = 0;
    if (pid <= 0) return 0;
    n += kg_put(path + n, "/proc/");
    n += kg_num(path + n, pid);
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

/* 1 when the process pid (> 0) may get signal sig. Signal 0 only probes, so it is always allowed; a pid that does not
   exist is allowed too, and the kernel answers ESRCH. */
static int kg_proc_ok(long pid, long sig) {
    long pg;
    if (sig == 0) return 1;
    if (pid == (long) sc(N_getpid, 0, 0, 0, 0, 0, 0)) return 1;
    pg = (long) sc(N_getpgid, pid, 0, 0, 0, 0, 0);
    if (pg == -ESRCH) return 1;
    if (pg == (long) sc(N_getpgid, 0, 0, 0, 0, 0, 0)) return 1;
    return kg_guest_proc(pid);
}

/* 1 when kill(pid, sig) may go ahead */
static int kg_pid_ok(long pid, long sig) {
    long pgid;
    if (pid == -1) return 0;
    if (pid == 0) return 1;
    if (pid > 0) return kg_proc_ok(pid, sig);
    pgid = -pid;
    if (pgid == (long) sc(N_getpgid, 0, 0, 0, 0, 0, 0)) return 1;
    return kg_guest_proc(pgid);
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
    if (g_kill_all || kg_pid_ok(pid, sig)) return 1;
    kg_report(call, arg, sig);
    return 0;
}

/* tgkill(tgid, tid, sig) and tkill(tid, sig) name a process (or a thread of one) by its id: the kill() rules apply to
   that id. An id <= 0 is passed on, so the kernel refuses it (EINVAL) as it would without the guard. */
static int kg_thread_ok(const char*call, long id, long sig) {
    if (id <= 0 || g_kill_all) return 1;
    return kg_check(call, id, id, sig);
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

/* When the next libc has no tgkill symbol (dlsym returns NULL), the raw syscall runs instead: N_tgkill is in sysnum.h
   for every target, so the fallback is available everywhere the shim builds. */
EXP int tgkill(int tgid, int tid, int sig) {
    static int(*f)(int, int, int);
    if (!kg_thread_ok("tgkill", tgid, sig)) return (int) fail(EPERM);
    if (!f) f = nextsym("tgkill");
    if (!f) return (int) ret(sc(N_tgkill, tgid, tid, sig, 0, 0, 0));
    return f(tgid, tid, sig);
}

/* sigqueue() is judged as kill(pid, sig). It has no raw-syscall fallback here: glibc and bionic export it. */
EXP int sigqueue(int pid, int sig, const void*value) {
    static int(*f)(int, int, const void*);
    if (!kg_check("sigqueue", pid, pid, sig)) return (int) fail(EPERM);
    if (!f) f = nextsym("sigqueue");
    if (!f) return (int) fail(ENOSYS);
    return f(pid, sig, value);
}
