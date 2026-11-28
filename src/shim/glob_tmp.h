/* glob_tmp.h - glob, scandir, mkstemp, mkdtemp, tmpfile
 * Part of the prx shim (unity build: included by src/prx.c, not a standalone header). */
typedef struct {
    size_t gl_pathc;
    char**gl_pathv;
    size_t gl_offs;
    int gl_flags;
} prx_glob_t;
static void glob_strip(prx_glob_t*pg, int flags) {
    if (!g_rl || !pg || !pg->gl_pathv) return;
    size_t start = (flags&0x08) ? pg->gl_offs : 0;
    for (size_t i = 0; i<pg->gl_pathc; i++) {
        char*p = pg->gl_pathv[start+i];
        if (p && hasroot(p)) {
            size_t l = strlen(p+g_rl);
            if (l == 0) {
                p[0] = '/';
                p[1] = 0;
            } else {
                memmove(p, p+g_rl, l+1);
            }
        }
    }
}
EXP int glob(const char*pat, int fl, int(*err)(const char*, int), void*pg) {
    static int(*f)(const char*, int, int(*)(const char*, int), void*);
    char b[PM];
    const char*h;
    if (!f) f = nextsym("glob");
    if (!f) return (int) fail(ENOSYS);
    if (pat && pat[0] != '/') return f(pat, fl, err, pg);
    if (tr(AT_FDCWD, pat, b, 0, &h)<0) return-1;
    int r = f(h, fl, err, pg);
    if (r == 0) glob_strip((prx_glob_t*) pg, fl);
    return r;
}
EXP int glob64(const char*pat, int fl, int(*err)(const char*, int), void*pg) {
    static int(*f)(const char*, int, int(*)(const char*, int), void*);
    char b[PM];
    const char*h;
    if (!f) f = nextsym("glob64");
    if (!f) f = nextsym("glob");
    if (!f) return (int) fail(ENOSYS);
    if (pat && pat[0] != '/') return f(pat, fl, err, pg);
    if (tr(AT_FDCWD, pat, b, 0, &h)<0) return-1;
    int r = f(h, fl, err, pg);
    if (r == 0) glob_strip((prx_glob_t*) pg, fl);
    return r;
}
EXP int scandir(const char*p, void*nl, void*flt, void*cmp) {
    static int(*f)(const char*, void*, void*, void*);
    char bb[PM];
    const char*h;
    if (tr(AT_FDCWD, p, bb, 1, &h)<0) return-1;
    if (!f) f = nextsym("scandir");
    return f(h, nl, flt, cmp);
}
EXP int scandir64(const char*p, void*nl, void*flt, void*cmp) {
    static int(*f)(const char*, void*, void*, void*);
    char bb[PM];
    const char*h;
    if (tr(AT_FDCWD, p, bb, 1, &h)<0) return-1;
    if (!f) f = nextsym("scandir64");
    return f(h, nl, flt, cmp);
}
EXP int scandirat(int d, const char*p, void*nl, void*flt, void*cmp) {
    static int(*f)(int, const char*, void*, void*, void*);
    char bb[PM];
    const char*h;
    if (tr(d, p, bb, 1, &h)<0) return-1;
    if (!f) f = nextsym("scandirat");
    return f(d, h, nl, flt, cmp);
}
EXP int scandirat64(int d, const char*p, void*nl, void*flt, void*cmp) {
    static int(*f)(int, const char*, void*, void*, void*);
    char bb[PM];
    const char*h;
    if (tr(d, p, bb, 1, &h)<0) return-1;
    if (!f) f = nextsym("scandirat64");
    return f(d, h, nl, flt, cmp);
}
static int tmpgen(char*t, int suffix, int flags, int isdir) {
    size_t n = strlen(t);
    if ((size_t) suffix>n || n-(size_t) suffix<6 || memcmp(t+n-suffix-6, "XXXXXX", 6) != 0) return (int) fail(EINVAL);
    char b[PM];
    const char*h;
    if (tr(AT_FDCWD, t, b, 0, &h)<0) return-1;
    char hb[PM];
    size_t hl = strlen(h);
    if (hl >= PM) return (int) fail(ENAMETOOLONG);
    memcpy(hb, h, hl+1);
    static const char al[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    for (int tries = 0; tries<200; tries++) {
        u8 rnd[6];
        sc(N_getrandom, (long) rnd, 6, 0, 0, 0, 0);
        for (int i = 0; i<6; i++) {
            char c = al[rnd[i]%62];
            t[n-suffix-6+i] = c;
            hb[hl-suffix-6+i] = c;
        }
        long r;
        if (isdir) r = SC3(N_mkdirat, AT_FDCWD, hb, 0700);
        else r = SC4(N_openat, AT_FDCWD, hb, O_RDWR|O_CREAT|O_EXCL|O_LARGEFILE_|(flags&~O_ACCMODE_), 0600);
        if (r >= 0) return isdir ? 0 : (int) r;
        if (r != -EEXIST) return (int) ret(r);
    }
    return (int) fail(EEXIST);
}
EXP int mkstemp(char*t) {
    return tmpgen(t, 0, 0, 0);
}
EXP int mkstemp64(char*t) {
    return tmpgen(t, 0, 0, 0);
}
EXP int mkostemp(char*t, int f) {
    return tmpgen(t, 0, f, 0);
}
EXP int mkostemp64(char*t, int f) {
    return tmpgen(t, 0, f, 0);
}
EXP int mkstemps(char*t, int s) {
    return tmpgen(t, s, 0, 0);
}
EXP int mkstemps64(char*t, int s) {
    return tmpgen(t, s, 0, 0);
}
EXP int mkostemps(char*t, int s, int f) {
    return tmpgen(t, s, f, 0);
}
EXP int mkostemps64(char*t, int s, int f) {
    return tmpgen(t, s, f, 0);
}
/* glibc's shm_open/shm_unlink open "/dev/shm/NAME" through internal calls that
   bypass this shim and land in the host's /dev/shm (missing on Android); route
   them through the translated open/unlink. Name rules follow glibc: leading
   slashes are skipped, the rest must be non-empty and contain no '/'. */
static int shm_path(const char*name, char*out) {
    while (*name == '/') name++;
    size_t n = strlen(name);
    if (!n || (n == 1 && name[0] == '.') || (n == 2 && name[0] == '.' && name[1] == '.')) return (int) fail(EINVAL);
    for (size_t i = 0; i<n; i++) if (name[i] == '/') return (int) fail(EINVAL);
    if (n+10 >= PM) return (int) fail(ENAMETOOLONG);
    memcpy(out, "/dev/shm/", 9);
    memcpy(out+9, name, n+1);
    return 0;
}
EXP int shm_open(const char*name, int oflag, int mode) {
    char b[PM];
    if (shm_path(name, b)<0) return-1;
    return do_open(AT_FDCWD, b, oflag|O_NOFOLLOW|O_CLOEXEC, mode);
}
EXP int shm_unlink(const char*name) {
    char b[PM];
    if (shm_path(name, b)<0) return-1;
    return unlink(b);
}
static int sem_path(const char*name, char*out) {
    if (!name) return (int) fail(EINVAL);
    while (*name == '/') name++;
    size_t n = strlen(name);
    if (!n || (n == 1 && name[0] == '.') || (n == 2 && name[0] == '.' && name[1] == '.')) return (int) fail(EINVAL);
    for (size_t i = 0; i<n; i++) if (name[i] == '/') return (int) fail(EINVAL);
    if (n>251 || n+14 >= PM) return (int) fail(ENAMETOOLONG);
    memcpy(out, "/dev/shm/sem.", 13);
    memcpy(out+13, name, n+1);
    return 0;
}
/* Process-local table of mapped semaphores keyed by (dev, ino). A list has no
   fixed capacity. Nodes come from malloc() outside sem_lk(), so the spinlock is
   never held across an allocation. */
struct prx_local_sem {
    void*addr;
    u64 dev;
    u64 ino;
    int refcnt;
    struct prx_local_sem*next;
};
static struct prx_local_sem*g_sems;
static volatile int g_sem_lk;
static void sem_lk(void) {
#if defined(__aarch64__)
    unsigned int tmp, res;
    __asm__ volatile(
        "1: ldaxr %w0, [%2]\n"
        "   cbnz  %w0, 1b\n"
        "   mov   %w0, #1\n"
        "   stxr  %w1, %w0, [%2]\n"
        "   cbnz  %w1, 1b\n"
        : "=&r"(tmp), "=&r"(res) : "r"(&g_sem_lk) : "memory");
#else
    while (__atomic_exchange_n(&g_sem_lk, 1, __ATOMIC_ACQUIRE)) {}
#endif
}
static void sem_unlk(void) {
    __atomic_store_n(&g_sem_lk, 0, __ATOMIC_RELEASE);
}
static int sem_write_all(int fd, const void*buf, size_t len) {
    size_t off = 0;
    while (off<len) {
        long w = SC3(N_write, fd, (const char*) buf+off, len-off);
        if (w<0) {
            if (w == -EINTR) continue;
            fail((int)-w);
            return-1;
        }
        if (w == 0) {
            fail(EIO);
            return-1;
        }
        off += (size_t) w;
    }
    return 0;
}
EXP void*sem_open(const char*name, int oflag, ...) {
    static int (*real_sem_init)(void*, int, unsigned int);
    static void*(*real_mmap)(void*, size_t, int, int, int, long);
    static int (*real_munmap)(void*, size_t);
    int mode = 0;
    unsigned int value = 0;
    if (oflag&O_CREAT) {
        __builtin_va_list ap;
        __builtin_va_start(ap, oflag);
        mode = __builtin_va_arg(ap, int);
        value = __builtin_va_arg(ap, unsigned int);
        __builtin_va_end(ap);
        if (value>0x7fffffffU) {
            fail(EINVAL);
            return NULL;
        }
    }
    char b[PM];
    if (sem_path(name, b)<0) return NULL;
    int fd = -1;
    if (!(oflag&O_CREAT)) {
        fd = do_open(AT_FDCWD, b, O_RDWR|O_NOFOLLOW|O_CLOEXEC, 0);
    } else {
        if (!(oflag&O_EXCL)) {
            fd = do_open(AT_FDCWD, b, O_RDWR|O_NOFOLLOW|O_CLOEXEC, 0);
        }
        if (fd<0) {
            if (!real_sem_init) real_sem_init = nextsym("sem_init");
            if (!real_sem_init) {
                fail(ENOSYS);
                return NULL;
            }
            u64 sbuf[4] = {0, 0, 0, 0};
            if (real_sem_init(sbuf, 1, value)<0) return NULL;
            char tmpl[] = "/dev/shm/.sem.XXXXXX";
            int tfd = tmpgen(tmpl, 0, O_CLOEXEC, 0);
            if (tfd<0) return NULL;
            if (sem_write_all(tfd, sbuf, sizeof sbuf)<0) {
                int e = geterr();
                sc(N_close, tfd, 0, 0, 0, 0, 0);
                unlink(tmpl);
                fail(e);
                return NULL;
            }
            sc(N_fchmod, tfd, mode&0777, 0, 0, 0, 0);
            char htb[PM], hdb[PM];
            const char*htmp, *hdst;
            if (tr(AT_FDCWD, tmpl, htb, 0, &htmp)<0 || tr(AT_FDCWD, b, hdb, 0, &hdst)<0) {
                int e = geterr();
                sc(N_close, tfd, 0, 0, 0, 0, 0);
                unlink(tmpl);
                fail(e);
                return NULL;
            }
            /* The 32-byte file is complete before it is published. Android SELinux can
               deny link(2) (EACCES/EPERM); then the complete file is renamed into place
               with RENAME_NOREPLACE, which never replaces an existing name and never
               exposes a partly written file. Only when the kernel or filesystem lacks
               that flag (ENOSYS/EINVAL) does the old O_CREAT|O_EXCL path run. */
            int excl_create = 0, renamed = 0;
            long lr = SC5(N_linkat, AT_FDCWD, htmp, AT_FDCWD, hdst, 0);
            if (lr == -EACCES || lr == -EPERM) {
                long rr = SC5(N_renameat2, AT_FDCWD, htmp, AT_FDCWD, hdst, RENAME_NOREPLACE);
                if (rr == -ENOSYS || rr == -EINVAL) {
                    excl_create = 1;
                } else {
                    renamed = (rr == 0);
                    lr = rr;
                }
            }
            if (!renamed) SC3(N_unlinkat, AT_FDCWD, htmp, 0);
            if (excl_create) {
                sc(N_close, tfd, 0, 0, 0, 0, 0);
                fd = do_open(AT_FDCWD, b, O_RDWR|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC, mode&0777);
                if (fd >= 0) {
                    if (sem_write_all(fd, sbuf, sizeof sbuf)<0) {
                        int e = geterr();
                        sc(N_close, fd, 0, 0, 0, 0, 0);
                        unlink(b);
                        fail(e);
                        return NULL;
                    }
                } else if (geterr() == EEXIST && !(oflag&O_EXCL)) {
                    fd = do_open(AT_FDCWD, b, O_RDWR|O_NOFOLLOW|O_CLOEXEC, 0);
                } else {
                    return NULL;
                }
            } else if (lr == 0) {
                fd = tfd;
            } else if (lr == -EEXIST) {
                sc(N_close, tfd, 0, 0, 0, 0, 0);
                if (oflag&O_EXCL) {
                    fail(EEXIST);
                    return NULL;
                }
                fd = do_open(AT_FDCWD, b, O_RDWR|O_NOFOLLOW|O_CLOEXEC, 0);
            } else {
                sc(N_close, tfd, 0, 0, 0, 0, 0);
                fail((int)-lr);
                return NULL;
            }
        }
    }
    if (fd<0) return NULL;
    char st[256];
    if (sc(N_fstat, fd, (long) st, 0, 0, 0, 0)<0) {
        sc(N_close, fd, 0, 0, 0, 0, 0);
        fail(EINVAL);
        return NULL;
    }
    u64 dev = *(const u64*) st;
    u64 ino = *(const u64*)(st+OFF_INO);
    sem_lk();
    for (struct prx_local_sem*p = g_sems; p; p = p->next) {
        if (p->dev == dev && p->ino == ino) {
            p->refcnt++;
            void*addr = p->addr;
            sem_unlk();
            sc(N_close, fd, 0, 0, 0, 0, 0);
            return addr;
        }
    }
    sem_unlk();
    if (!real_mmap) real_mmap = nextsym("mmap");
    if (!real_mmap) {
        sc(N_close, fd, 0, 0, 0, 0, 0);
        fail(ENOSYS);
        return NULL;
    }
    void*addr = real_mmap(NULL, 32, PROT_READ_|PROT_WRITE_, MAP_SHARED_, fd, 0);
    sc(N_close, fd, 0, 0, 0, 0, 0);
    if (addr == (void*)-1 || (unsigned long) addr >= (unsigned long)-4095UL) {
        fail(ENOMEM);
        return NULL;
    }
    struct prx_local_sem*node = malloc(sizeof *node);
    if (!node) {
        if (!real_munmap) real_munmap = nextsym("munmap");
        if (real_munmap) real_munmap(addr, 32);
        fail(ENOMEM);
        return NULL;
    }
    node->addr = addr;
    node->dev = dev;
    node->ino = ino;
    node->refcnt = 1;
    sem_lk();
    for (struct prx_local_sem*p = g_sems; p; p = p->next) {
        if (p->dev == dev && p->ino == ino) {
            p->refcnt++;
            void*existing = p->addr;
            sem_unlk();
            free(node);
            if (!real_munmap) real_munmap = nextsym("munmap");
            if (real_munmap) real_munmap(addr, 32);
            return existing;
        }
    }
    node->next = g_sems;
    g_sems = node;
    sem_unlk();
    return addr;
}
EXP int sem_close(void*sem) {
    static int (*real_sem_close)(void*);
    static int (*real_munmap)(void*, size_t);
    if (!sem) return (int) fail(EINVAL);
    sem_lk();
    for (struct prx_local_sem**pp = &g_sems; *pp; pp = &(*pp)->next) {
        struct prx_local_sem*n = *pp;
        if (n->addr == sem) {
            if (--n->refcnt > 0) {
                sem_unlk();
                return 0;
            }
            *pp = n->next;
            sem_unlk();
            if (!real_munmap) real_munmap = nextsym("munmap");
            if (real_munmap) real_munmap(sem, 32);
            free(n);
            return 0;
        }
    }
    sem_unlk();
    if (!real_sem_close) real_sem_close = nextsym("sem_close");
    return real_sem_close ? real_sem_close(sem) : (int) fail(EINVAL);
}
EXP int sem_unlink(const char*name) {
    char b[PM];
    if (sem_path(name, b)<0) return-1;
    int r = unlink(b);
    if (r<0 && geterr() == EPERM) *__errno_location() = EACCES;
    return r;
}
/* ftok and setmntent read a path through glibc-internal calls. */
EXP int ftok(const char*p, int id) {
    static int(*f)(const char*, int);
    char bb[PM];
    const char*h;
    if (tr(AT_FDCWD, p, bb, 1, &h)<0) return-1;
    if (!f) f = nextsym("ftok");
    return f(h, id);
}
EXP void*setmntent(const char*p, const char*m) {
    static void*(*f)(const char*, const char*);
    char bb[PM];
    const char*h;
    if (tr(AT_FDCWD, p, bb, 1, &h)<0) return NULL;
    if (!f) f = nextsym("setmntent");
    return f(h, m);
}
/* glibc's own tmpfile() opens "/tmp" through an internal call that bypasses
   this shim and lands in the host's /tmp; build it from the translated mkstemp. */
static void*do_tmpfile(void) {
    char t[] = "/tmp/tmpfXXXXXX";
    int fd = tmpgen(t, 0, 0, 0);
    if (fd<0) return NULL;
    unlink(t);
    void*f = fdopen(fd, "w+");
    if (!f) {
        int e = geterr();
        sc(N_close, fd, 0, 0, 0, 0, 0);
        *__errno_location() = e;
    }
    return f;
}
EXP void*tmpfile(void) {
    return do_tmpfile();
}
EXP void*tmpfile64(void) {
    return do_tmpfile();
}
EXP char*mkdtemp(char*t) {
    return tmpgen(t, 0, 0, 1)<0 ? NULL : t;
}
