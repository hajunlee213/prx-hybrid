/* kill_guard.h - kill(), killpg(), tgkill(), tkill(), sigqueue(), pidfd_send_signal() and the libc syscall() numbers
 * for kill, tgkill, tkill, rt_sigqueueinfo, rt_tgsigqueueinfo and pidfd_send_signal: a guest may signal only processes
 * and groups it owns. Part of the prx shim (unity build: included by src/prx.c).
 *
 * Why: kill(-1, sig) from a guest signalled every process of the Termux uid (the Termux app, Claude Code, tmux). Rules,
 * with pid = the kill() argument (killpg(g, s) is kill(-g, s)):
 *   pid == -1          blocked, signal 0 included (EPERM)
 *   pid == 0           allowed (the caller's own group)
 *   pid > 0            allowed when sig == 0 (liveness probe), when pid is the caller, when pid is in the caller's
 *                      process group (static and Go children of the guest job), or when pid's own environment has
 *                      PRX_ROOTFS or PRX_SESSION (a guest process). A zombie pid (empty environ, stat state Z) is
 *                      allowed: the kernel answers kill() on it with 0. Otherwise blocked. A pid that does not exist
 *                      passes, so the kernel answers ESRCH.
 *   pid < -1           group -pid is allowed when it is the caller's own process group, or when its leader
 *                      process has PRX_ROOTFS or PRX_SESSION in /proc/<leader>/environ (a guest group).
 *                      A group whose leader cannot be read (gone, zombie, other uid) is blocked.
 * tgkill(tgid, tid, sig) is judged by its tgid as kill(tgid, sig); tgid <= 0 is passed on (the kernel's EINVAL).
 * tkill(tid, sig) is judged the same way by its tid (a thread id; getpgid and /proc/<tid> work for threads).
 * sigqueue(pid, sig, v) is judged as kill(pid, sig).
 * pidfd_send_signal(fd, sig, info, flags) is judged as kill(pid, sig), pid being the process the fd refers to
 * ("Pid:" in /proc/self/fdinfo/<fd>). An fd whose pid cannot be read is blocked, signal 0 included.
 * rt_sigqueueinfo(pid, sig, info) is judged as kill(pid, sig); rt_tgsigqueueinfo(tgid, tid, sig, info) as tgkill.
 * PRX_ALLOW_KILL_ALL=1 turns the guard off. Each block writes one line to stderr and appends it to KG_LOG. A process
 * writes at most KG_LOG_MAX such lines (then one truncation note). A line names argv[0] (basename) only, never the
 * other arguments, which can carry tokens.
 * The log is written with raw syscalls, so KG_LOG is a host path and is not translated.
 * Next libc entry points: kg_init() (called from prx_do_init) resolves kill, killpg, tgkill, sigqueue and tkill once,
 * so a signal handler that calls them never reaches dlsym.
 * Raw svc sites: svcpatch.h routes trapped kill, tgkill, tkill, rt_sigqueueinfo, rt_tgsigqueueinfo and
 * pidfd_send_signal through syscall() below, so they hit these rules too (aarch64 dynamic programs that the svc patch
 * covers). Static binaries and Go raw svc are not covered. */
#define KG_LOG "/data/data/com.termux/files/usr/tmp/prx-kill-guard.log"
#define KG_LOG_MAX 32  /* blocks logged per process; the KG_LOG_MAX-th adds a truncation note */
#define ESRCH 3   /* kg_proc_ok: a pid that does not exist is left to the kernel (ESRCH) */

extern long time(long*);

/* next libc entry points, resolved by kg_init(); a hook resolves its own on first use if kg_init() has not run */
static int kg_ready;
static int(*kg_kill_next)(int, int);
static int(*kg_killpg_next)(int, int);
static int(*kg_tgkill_next)(int, int, int);
static int(*kg_tkill_next)(int, int);
static int(*kg_sigqueue_next)(int, int, const void*);

static void kg_init(void) {
    if (kg_ready) return;
    kg_ready = 1;
    kg_kill_next = (int (*)(int, int)) nextsym("kill");
    kg_killpg_next = (int (*)(int, int)) nextsym("killpg");
    kg_tgkill_next = (int (*)(int, int, int)) nextsym("tgkill");
    kg_tkill_next = (int (*)(int, int)) nextsym("tkill");
    kg_sigqueue_next = (int (*)(int, int, const void*)) nextsym("sigqueue");
}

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

/* "/proc/<pid>/<leaf>" into o (48 bytes), NUL-terminated */
static size_t kg_pid_path(char*o, long pid, const char*leaf) {
    size_t n = kg_put(o, "/proc/");
    n += kg_num(o + n, pid);
    o[n++] = '/';
    n += kg_put(o + n, leaf);
    o[n] = 0;
    return n;
}

/* 1 when process pid has PRX_ROOTFS or PRX_SESSION in its initial environment (/proc/<pid>/environ).
   The environment is scanned as a stream in 512-byte chunks: a guest environment can be 60 KiB or more
   (PRX_LIBPATH alone is about 30 KiB), so no fixed window is used. The scan does not depend on the order of the
   variables; the login and exec paths do set PRX_ROOTFS before PRX_LIBPATH, which is incidental.
   An unreadable process fails closed (0). kg_pid_ok uses it for a process (pid > 0) and for a group leader. */
static int kg_guest_proc(long pid) {
    static const char k1[] = "PRX_ROOTFS=";
    static const char k2[] = "PRX_SESSION=";
    char path[48], buf[512];
    long fd, r, i, pos = 0;
    int m1 = 1, m2 = 1, found = 0;
    if (pid <= 0) return 0;
    kg_pid_path(path, pid, "environ");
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

/* 1 when pid is a zombie: a zombie has no memory map, so /proc/<pid>/environ opens and reads 0 bytes, and its stat
   state (the first field after the last ')' of comm) is Z. The kernel answers kill() on a zombie with 0, so kg_proc_ok
   lets it through. A live process with an empty environment is not a zombie (its state is not Z). */
static int kg_zombie(long pid) {
    char path[48], c, st[512];
    long fd, r, i, rp = -1;
    kg_pid_path(path, pid, "environ");
    fd = SC4(N_openat, AT_FDCWD, path, O_RDONLY|O_CLOEXEC, 0);
    if (fd < 0) return 0;
    r = sc(N_read, fd, (long) &c, 1, 0, 0, 0);
    sc(N_close, fd, 0, 0, 0, 0, 0);
    if (r != 0) return 0;
    kg_pid_path(path, pid, "stat");
    r = kg_read(path, st, sizeof st - 1);
    for (i = 0; i < r; i++) if (st[i] == ')') rp = i;
    return rp >= 0 && rp + 2 < r && st[rp + 2] == 'Z';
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
    return kg_guest_proc(pid) || kg_zombie(pid);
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

/* the pid a pidfd refers to: the "Pid:" line of /proc/self/fdinfo/<fd>, in the caller's pid namespace. -1 when the fd
   cannot be read, the line is missing, or the value is not a positive number (a process that is gone reads as 0). */
static long kg_pidfd_pid(int pidfd) {
    char path[48], buf[512];
    size_t n = kg_put(path, "/proc/self/fdinfo/");
    long r, i, j, v = 0;
    n += kg_num(path + n, pidfd);
    path[n] = 0;
    r = kg_read(path, buf, sizeof buf - 1);
    for (i = 0; i + 4 <= r; i++) {
        if ((i == 0 || buf[i - 1] == '\n') && memcmp(buf + i, "Pid:", 4) == 0) {
            j = i + 4;
            while (j < r && (buf[j] == ' ' || buf[j] == '\t')) j++;
            if (j >= r || buf[j] < '0' || buf[j] > '9') return -1;
            while (j < r && buf[j] >= '0' && buf[j] <= '9') {
                v = v * 10 + (buf[j] - '0');
                if (v > (1L << 30)) return -1;
                j++;
            }
            if (j < r && buf[j] != '\n') return -1;
            return v > 0 ? v : -1;
        }
    }
    return -1;
}

/* 1 when pidfd_send_signal(pidfd, sig) may go ahead: the pid of the fd must pass kg_pid_ok. An fd whose pid cannot be
   read is blocked (fails closed), signal 0 included. */
static int kg_pidfd_ok(int pidfd, long sig) {
    long pid = kg_pidfd_pid(pidfd);
    if (pid <= 0) return 0;
    return kg_pid_ok(pid, sig);
}

/* one line per block: prx: blocked CALL(ARG, SIG): <UTC time> caller_pid=N comm=NAME cmd=ARGV0 */
static void kg_emit(const char*line, size_t n) {
    long fd;
    sc(N_write, 2, (long) line, (long) n, 0, 0, 0);
    fd = SC4(N_openat, AT_FDCWD, KG_LOG, O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC, 0600);
    if (fd >= 0) {
        sc(N_write, fd, (long) line, (long) n, 0, 0, 0);
        sc(N_close, fd, 0, 0, 0, 0, 0);
    }
}

static void kg_report(const char*call, long arg, long sig) {
    static int nlog;      /* lines this process has written (or tried to) */
    static long logpid;   /* the process nlog counts for: a fork child starts its own count */
    char line[320], comm[16], cmd[160];
    size_t n = 0;
    long cn, i, s, e, pid = (long) sc(N_getpid, 0, 0, 0, 0, 0, 0), seq;
    if (logpid != pid) {
        logpid = pid;
        nlog = 0;
    }
    /* Plain relaxed load/store instead of __atomic_add_fetch: with aarch64 outline atomics
       that emits __aarch64_ldadd4_relax from libgcc, which the -nostdlib shim cannot resolve. */
    seq = __atomic_load_n(&nlog, __ATOMIC_RELAXED) + 1;
    __atomic_store_n(&nlog, (int) seq, __ATOMIC_RELAXED);
    if (seq > KG_LOG_MAX) return;
    n += kg_put(line + n, "prx: blocked ");
    n += kg_put(line + n, call);
    line[n++] = '(';
    n += kg_num(line + n, arg);
    n += kg_put(line + n, ", ");
    n += kg_num(line + n, sig);
    n += kg_put(line + n, "): ");
    n += kg_time(line + n);
    n += kg_put(line + n, " caller_pid=");
    n += kg_num(line + n, pid);
    n += kg_put(line + n, " comm=");
    cn = kg_read("/proc/self/comm", comm, sizeof comm - 1);
    while (cn > 0 && comm[cn - 1] == '\n') cn--;
    if (cn <= 0) n += kg_put(line + n, "?");
    for (i = 0; i < cn; i++) line[n++] = comm[i];
    /* comm is the loader's name for a dynamic program (ld-<rootfs>.so), so argv[0] is logged too: its basename only,
       never the arguments */
    n += kg_put(line + n, " cmd=");
    cn = kg_read("/proc/self/cmdline", cmd, sizeof cmd - 1);
    for (e = 0; e < cn && cmd[e]; e++) ;
    for (s = e; s > 0 && cmd[s - 1] != '/'; s--) ;
    for (i = s; i < e && i - s < 64; i++) line[n++] = cmd[i];
    line[n++] = '\n';
    kg_emit(line, n);
    if (seq == KG_LOG_MAX) {
        static const char note[] = "prx: kill_guard: further blocks in this process are not logged\n";
        kg_emit(note, sizeof note - 1);
    }
}

static int kg_check(const char*call, long arg, long pid, long sig) {
    if (g_kill_all || kg_pid_ok(pid, sig)) return 1;
    kg_report(call, arg, sig);
    return 0;
}

/* pidfd_send_signal(fd, sig): judged by the pid the fd refers to, as kill() would judge it */
static int kg_pidfd_check(const char*call, int pidfd, long sig) {
    if (g_kill_all || kg_pidfd_ok(pidfd, sig)) return 1;
    kg_report(call, pidfd, sig);
    return 0;
}

/* tgkill(tgid, tid, sig) and tkill(tid, sig) name a process (or a thread of one) by its id: the kill() rules apply to
   that id. An id <= 0 is passed on, so the kernel refuses it (EINVAL) as it would without the guard. */
static int kg_thread_ok(const char*call, long id, long sig) {
    if (id <= 0 || g_kill_all) return 1;
    return kg_check(call, id, id, sig);
}

EXP int kill(int pid, int sig) {
    if (!kg_check("kill", pid, pid, sig)) return (int) fail(EPERM);
    if (!kg_ready) kg_init();
    return kg_kill_next(pid, sig);
}

/* glibc's killpg() calls its internal __kill, which the kill() hook above never sees: hook it too */
EXP int killpg(int pgrp, int sig) {
    if (!kg_check("killpg", pgrp, -(long) pgrp, sig)) return (int) fail(EPERM);
    if (!kg_ready) kg_init();
    return kg_killpg_next(pgrp, sig);
}

/* When the next libc has no tgkill symbol (dlsym returns NULL), the raw syscall runs instead: N_tgkill is in sysnum.h
   for every target, so the fallback is available everywhere the shim builds. */
EXP int tgkill(int tgid, int tid, int sig) {
    if (!kg_thread_ok("tgkill", tgid, sig)) return (int) fail(EPERM);
    if (!kg_ready) kg_init();
    if (!kg_tgkill_next) return (int) ret(sc(N_tgkill, tgid, tid, sig, 0, 0, 0));
    return kg_tgkill_next(tgid, tid, sig);
}

/* tkill(tid, sig) is judged as kill(tid, sig). glibc has no tkill export, so the raw syscall runs when dlsym finds none. */
EXP int tkill(int tid, int sig) {
    if (!kg_thread_ok("tkill", tid, sig)) return (int) fail(EPERM);
    if (!kg_ready) kg_init();
    if (!kg_tkill_next) return (int) ret(sc(N_tkill, tid, sig, 0, 0, 0, 0));
    return kg_tkill_next(tid, sig);
}

/* sigqueue() is judged as kill(pid, sig). It has no raw-syscall fallback here: glibc and bionic export it. */
EXP int sigqueue(int pid, int sig, const void*value) {
    if (!kg_check("sigqueue", pid, pid, sig)) return (int) fail(EPERM);
    if (!kg_ready) kg_init();
    if (!kg_sigqueue_next) return (int) fail(ENOSYS);
    return kg_sigqueue_next(pid, sig, value);
}

/* pidfd_send_signal(fd, sig, info, flags): judged by the process the fd refers to (kg_pidfd_ok), then the raw call */
EXP int pidfd_send_signal(int pidfd, int sig, void*info, unsigned int flags) {
    if (!kg_pidfd_check("pidfd_send_signal", pidfd, sig)) return (int) fail(EPERM);
    return (int) ret(sc(N_pidfd_send_signal, pidfd, sig, (long) info, flags, 0, 0));
}
