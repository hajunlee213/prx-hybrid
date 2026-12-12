/* syscall.h - libc syscall(2): path-translating dispatch for raw callers
 * Part of the prx shim (unity build: included by src/prx.c, not a standalone header).
 *
 * Some programs reach the kernel through libc's variadic syscall() instead of
 * the stat/open wrappers hooked above. libuv (hence Node.js) does this for
 * statx(2), so fs.lstat / fs.stat / require() resolution saw host paths and
 * failed with ENOENT. Path-taking calls are routed to the translating helpers;
 * everything else goes to the real syscall(), which also handles clone() etc. */
static long (*g_real_syscall)(long, long, long, long, long, long, long);
static int do_execve(const char*path, char*const argv[], char*const envp[]);
EXP int execveat(int dirfd, const char*pathname, char*const argv[], char*const envp[], int flags);
#if defined(__x86_64__) || defined(__i386__)
/* chown/lchown take a uid_t where (uid_t)-1 means "keep". The i386 legacy entries
   take 16-bit ids, where 0xFFFF is that same "keep" value. */
static u32 legacy_id(long v) {
#if defined(__i386__)
    if ((unsigned short) v == 0xFFFFU) return (u32) -1;
    return (u32)(unsigned short) v;
#else
    return (u32) v;
#endif
}
#endif
EXP long syscall(long n, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, n);
    long a = __builtin_va_arg(ap, long), b = __builtin_va_arg(ap, long);
    long c = __builtin_va_arg(ap, long), d = __builtin_va_arg(ap, long);
    long e = __builtin_va_arg(ap, long), f = __builtin_va_arg(ap, long);
    __builtin_va_end(ap);
    switch (n) {
    case N_statx:
        return statx((int) a, (const char*) b, (int) c, (unsigned) d, (void*) e);
#if !defined(__i386__)
    case N_newfstatat:
        return do_stat((int) a, (const char*) b, (void*) c, (int) d);
#endif
    case N_openat:
        return do_open((int) a, (const char*) b, (int) c, (int) d);
    case N_kill:
        return kill((int) a, (int) b);
    /* tgkill(tgid, tid, sig) and tkill(tid, sig): the kill() rules judge the id; a refused call fails with EPERM,
       an allowed one falls through to the real syscall below */
    case N_tgkill:
        if (!kg_thread_ok("tgkill", a, c)) return fail(EPERM);
        break;
    case N_tkill:
        if (!kg_thread_ok("tkill", a, b)) return fail(EPERM);
        break;
    /* rt_sigqueueinfo(pid, sig, info) is judged as kill(pid, sig); rt_tgsigqueueinfo(tgid, tid, sig, info) as tgkill;
       pidfd_send_signal(fd, sig, info, flags) by the process the fd refers to */
    case N_rt_sigqueueinfo:
        if (!kg_check("rt_sigqueueinfo", a, a, b)) return fail(EPERM);
        break;
    case N_rt_tgsigqueueinfo:
        if (!kg_thread_ok("rt_tgsigqueueinfo", a, c)) return fail(EPERM);
        break;
    case N_pidfd_send_signal:
        if (!kg_pidfd_check("pidfd_send_signal", (int) a, b)) return fail(EPERM);
        break;
#if defined(__aarch64__)
    /* drm_virt.h: raw ioctl/mmap take the same route as the libc entry points (virtual DRM fds and buffers) */
    case N_ioctl:
        return ioctl((int) a, (unsigned long) b, (void*) c);
    case N_mmap:
        return (long) mmap((void*) a, (size_t) b, (int) c, (int) d, (int) e, f);
#endif
    case N_openat2:
        return openat2((int) a, (const char*) b, (const void*) c, (size_t) d);
    case N_readlinkat:
        return do_readlink((int) a, (const char*) b, (char*) c, (size_t) d);
    case N_faccessat:
        return do_access((int) a, (const char*) b, (int) c, 0);
#ifdef N_faccessat2
    case N_faccessat2:
        return do_access((int) a, (const char*) b, (int) c, (int) d);
#endif
    case N_unlinkat:
        return unlinkat((int) a, (const char*) b, (int) c);
    case N_renameat:
        return do_rename((int) a, (const char*) b, (int) c, (const char*) d, 0);
    case N_renameat2:
        return do_rename((int) a, (const char*) b, (int) c, (const char*) d, (unsigned) e);
    case N_mkdirat:
        return mkdirat((int) a, (const char*) b, (int) c);
    case N_linkat:
        return do_link((int) a, (const char*) b, (int) c, (const char*) d, (int) e);
    case N_symlinkat:
        return symlinkat((const char*) a, (int) b, (const char*) c);
    case N_fchmodat:
        return fchmodat((int) a, (const char*) b, (int) c, 0);
    case N_fchownat:
        return do_chown((int) a, (const char*) b, (u32) c, (u32) d, (int) e);
    case N_utimensat:
        return utimensat((int) a, (const char*) b, (const void*) c, (int) d);
#ifdef N_utimensat_time64
    case N_utimensat_time64:
        return __utimensat64((int) a, (const char*) b, (const void*) c, (int) d);
#endif
    case N_statfs:
        return statfs((const char*) a, (void*) b);
    case N_chdir:
        return chdir((const char*) a);
    case N_execve:
        return do_execve((const char*) a, (char*const*) b, (char*const*) c);
    case N_execveat:
        return execveat((int) a, (const char*) b, (char*const*) c, (char*const*) d, (int) e);
    case N_getcwd:
        /* raw getcwd returns the length including the NUL, or -1 with errno set */
        if (!b) return fail(ERANGE);
        if (!a) return fail(EFAULT);
        if (!getcwd((char*) a, (size_t) b)) return -1;
        return (long) strlen((const char*) a) + 1;
    case N_mknodat:
        return mknodat((int) a, (const char*) b, (int) c, (unsigned long) d);
    case N_truncate:
        return truncate((const char*) a, (long) b);
#if defined(__i386__)
    case N_truncate64:
        return truncate64((const char*) a, (s64)(((u64)(u32) c << 32) | (u32) b));
#endif
    case N_setxattr:
        return setxattr((const char*) a, (const char*) b, (const void*) c, (size_t) d, (int) e);
    case N_lsetxattr:
        return lsetxattr((const char*) a, (const char*) b, (const void*) c, (size_t) d, (int) e);
    case N_getxattr:
        return getxattr((const char*) a, (const char*) b, (void*) c, (size_t) d);
    case N_lgetxattr:
        return lgetxattr((const char*) a, (const char*) b, (void*) c, (size_t) d);
    case N_listxattr:
        return listxattr((const char*) a, (char*) b, (size_t) c);
    case N_llistxattr:
        return llistxattr((const char*) a, (char*) b, (size_t) c);
    case N_removexattr:
        return removexattr((const char*) a, (const char*) b);
    case N_lremovexattr:
        return lremovexattr((const char*) a, (const char*) b);
    case N_fchmodat2:
        return fchmodat((int) a, (const char*) b, (int) c, (int) d);
    case N_inotify_add_watch:
        return inotify_add_watch((int) a, (const char*) b, (u32) c);
#if defined(__x86_64__) || defined(__i386__)
    /* legacy calls without a dirfd: they act on AT_FDCWD */
    case N_open:
        return do_open(AT_FDCWD, (const char*) a, (int) b, (int) c);
    case N_creat:
        return creat((const char*) a, (int) b);
    case N_access:
        return do_access(AT_FDCWD, (const char*) a, (int) b, 0);
    case N_readlink:
        return do_readlink(AT_FDCWD, (const char*) a, (char*) b, (size_t) c);
    case N_unlink:
        return unlink((const char*) a);
    case N_rmdir:
        return rmdir((const char*) a);
    case N_mkdir:
        return mkdir((const char*) a, (int) b);
    case N_rename:
        return rename((const char*) a, (const char*) b);
    case N_link:
        return link((const char*) a, (const char*) b);
    case N_symlink:
        return symlink((const char*) a, (const char*) b);
    case N_chmod:
        return chmod((const char*) a, (int) b);
    case N_chown:
        return chown((const char*) a, legacy_id(b), legacy_id(c));
    case N_lchown:
        return lchown((const char*) a, legacy_id(b), legacy_id(c));
    case N_mknod:
        return mknod((const char*) a, (int) b, (unsigned long) c);
#if defined(__i386__)
    /* The i386 raw stat/lstat fill the kernel's old 16-bit layout, which is not the
       32-bit struct the stat() wrappers return. Translate the path and let the kernel
       fill the raw layout (fake-root uid remapping is not applied here). */
    case N_stat: {
        TR1(AT_FDCWD, (const char*) a, 1)
        return ret(SC3(N_stat, h1, b, 0));
    }
    case N_lstat: {
        TR1(AT_FDCWD, (const char*) a, 0)
        return ret(SC3(N_lstat, h1, b, 0));
    }
#else
    case N_stat:
        return stat((const char*) a, (void*) b);
    case N_lstat:
        return lstat((const char*) a, (void*) b);
#endif
#endif
    }
    if (!g_real_syscall) g_real_syscall = nextsym("syscall");
    if (g_real_syscall) return g_real_syscall(n, a, b, c, d, e, f);
    return ret(sc(n, a, b, c, d, e, f));
}
