/* svcpatch.h - PRX_RAWSYS: a dynamic program runs natively with its raw svc sites patched
 * Part of the prx shim (unity build: included at the end of exec.h, not a standalone header).
 *
 * Programs that issue svc themselves (Zig, Rust linux_raw, Go, the bun/uv/ruff/mise binaries) never reach
 * the libc wrappers that translate paths, so they see host paths. PRX_RAWSYS=<list> (matched like
 * PRX_PROOT_FORCE) makes prep_exec run a matching dynamic program through the loader with the shim instead
 * of proot, and the constructor below replaces its svc #0 sites with brk #0x5052. PRX_SVCPATCH=0 turns this
 * off; a listed program then goes to proot (exec.h, svc_wanted). PRX_SVCPATCH=list keeps it to the listed programs.
 * By default (auto) an unlisted dynamic program that is not Go is patched too when its own text has a svc #0 whose
 * number is a path syscall (svc_setup). The SIGTRAP handler then
 * emulates the trapped call: path syscalls and the signal calls (kill, tgkill, tkill, rt_sigqueueinfo,
 * rt_tgsigqueueinfo, pidfd_send_signal) go through the shim's syscall() (translation, and the kill_guard rules for
 * the signal calls), the rest run raw,
 * and pc moves past the site.
 *  - A site whose number is statically known (movz x8|w8,#imm in straight line, <= 8 words up) and outside
 *    the patch set stays native.
 *  - clone, clone3 and rt_sigreturn are never emulated: the site goes back to svc and is re-executed.
 *  - The app's own SIGTRAP disposition stays virtual (hooks in seccomp.h): it chains, it never replaces ours.
 *  - Site cache: $PRX_HOME/cache/svcpatch/<fnv1a of the host path>.svc, keyed by dev, ino, size, mtime and the
 *    path (format v2, svc_cache_load). Also written for programs that are not patched. PRX_HOME is two levels above
 *    PRX_SHIM (<home>/lib/libprx.so). Written to a temp name, then renamed.
 * PRX_SVCPATCH_DEBUG=1 prints a constructor summary and the counters at exit; =2 also logs each trap and each
 * automatic skip.
 * aarch64 guests only (SVC_OK in init.h): elsewhere the list is ignored. */

#if defined(__aarch64__)

#define SVC_SVC0 0xd4000001u
#define SVC_BRK 0xd42a0a40u          /* brk #0x5052: a patched site */
#define SVC_SIG 5                    /* SIGTRAP */
#define SVC_SA_SIGINFO 4u
#define SVC_SA_RESTART 0x10000000u
#define SVC_SA_NODEFER 0x40000000u   /* the handler must not block SIGTRAP: exec from it keeps the mask */
#define SVC_GSA_SIZE 152             /* glibc struct sigaction */
#define SVC_GSA_FLAGS 136
#define SVC_UC_REGS 184              /* aarch64 ucontext: x0 at +184, pc at +440 */
#define SVC_UC_PC 440
#define SVC_PT_LOAD 1u
#define SVC_PF_X 1u
#define SVC_PF_W 2u
#define SVC_PF_R 4u
#define SVC_SHF_EXEC 4u
#define SVC_SHT_NOBITS 8u
#define SVC_PROT_R 1
#define SVC_PROT_W 2
#define SVC_PROT_X 4
#define SVC_SC_PAGESIZE 30
#define SVC_MAXR 64                  /* executable ranges */
#define SVC_MAGIC 0x3243505653ull    /* "SVCP2": cache format v2 */
#define SVC_CACHE_MAX (1u << 26)

struct svc_phdr { u32 type, flags; u64 off, vaddr, paddr, filesz, memsz, align; };
struct svc_dlpi { u64 addr; const char*name; const struct svc_phdr*phdr; u16 phnum; };
struct svc_rng { u64 lo, hi; };
struct svc_ksa { u64 h, flags, rst, mask; };   /* kernel struct sigaction, rt_sigaction(2) */
extern int dl_iterate_phdr(int (*)(void*, unsigned long, void*), void*);
extern long sysconf(int);

/* state. The main program is the one dl_iterate_phdr lists first (name ""). Counters are not atomic. */
static int g_svc_on;                     /* handler installed and at least one site patched */
static u64 g_svc_base;                   /* load bias of the main program */
static const struct svc_phdr*g_svc_ph;
static unsigned g_svc_phn;
static u64 g_svc_pg = 4096;
static u64 g_svc_app_h, g_svc_app_fl;    /* the app's SIGTRAP disposition, kept virtual */
static u64 st_cand, st_skip, st_guard, st_traps, st_shim, st_raw, st_revert, st_foreign, st_sigact, st_mask;

static void svc_wstr(const char*s) {
    u64 n = 0;
    while (s[n]) n++;
    sc(N_write, 2, (long) s, (long) n, 0, 0, 0);
}
static void svc_wnum(u64 v) {
    char b[24], o[24];
    int i = 0, j;
    if (!v) b[i++] = '0';
    while (v && i < 20) {
        b[i++] = (char)('0' + v%10);
        v /= 10;
    }
    for (j = 0; j < i; j++) o[j] = b[i-1-j];
    sc(N_write, 2, (long) o, i, 0, 0, 0);
}
static void svc_whex(u64 v) {
    char o[18];
    o[0] = '0';
    o[1] = 'x';
    for (int i = 0; i < 16; i++) {
        u64 d = (v >> (60 - 4*i)) & 0xf;
        o[2+i] = (char)(d < 10 ? '0'+d : 'a'+d-10);
    }
    sc(N_write, 2, (long) o, 18, 0, 0, 0);
}
static u64 svc_now_us(void) {
    long ts[2] = {0, 0};
    sc(N_clock_gettime, 1, (long) ts, 0, 0, 0, 0);
    return (u64) ts[0]*1000000 + (u64) ts[1]/1000;
}
static u64 svc_rd64(const u8*p) { u64 v; memcpy(&v, p, 8); return v; }
static u32 svc_rd32(const u8*p) { u32 v; memcpy(&v, p, 4); return v; }
static u32 svc_rd16(const u8*p) { u16 v; memcpy(&v, p, 2); return v; }
static void svc_wr64(u8*p, u64 v) { memcpy(p, &v, 8); }

/* syscalls the shim's syscall() translates (aarch64); the trap handler sends these through it */
static int svc_is_path(u64 nr) {
    switch (nr) {
    case N_setxattr: case N_lsetxattr: case N_getxattr: case N_lgetxattr: case N_listxattr:
    case N_llistxattr: case N_removexattr: case N_lremovexattr: /* *xattr path variants */
    case N_getcwd: case N_inotify_add_watch: case N_mknodat: case N_mkdirat: case N_unlinkat:
    case N_symlinkat: case N_linkat: case N_renameat: case N_statfs: case N_truncate: case N_faccessat:
    case N_chdir: case N_fchmodat: case N_fchownat: case N_openat: case N_readlinkat: case N_newfstatat:
    case N_utimensat: case N_execve: case N_renameat2: case N_execveat: case N_statx: case N_openat2:
    case N_faccessat2: case N_fchmodat2:
        return 1;
    }
    return 0;
}
/* kill, tgkill, tkill, rt_sigqueueinfo, rt_tgsigqueueinfo and pidfd_send_signal: the trap sends them through syscall()
   too, so kill_guard judges them (not a path call, so svc_scan's automatic patch does not count them) */
static int svc_is_sig(u64 nr) {
    return nr == N_kill || nr == N_tgkill || nr == N_tkill || nr == N_rt_sigqueueinfo || nr == N_rt_tgsigqueueinfo ||
        nr == N_pidfd_send_signal;
}
/* the sites patched: path syscalls, the signal calls (svc_is_sig), plus sigaction/sigprocmask (SIGTRAP must stay virtual) */
static int svc_in_set(u64 nr) {
    return svc_is_path(nr) || svc_is_sig(nr) || nr == N_rt_sigaction || nr == N_rt_sigprocmask;
}

/* control flow, or an svc: x8 is not known straight-line past it */
static int svc_is_flow(u32 w) {
    return (w & 0xfc000000u) == 0x14000000u   /* b */
        || (w & 0xfc000000u) == 0x94000000u   /* bl */
        || (w & 0xff000010u) == 0x54000000u   /* b.cond */
        || (w & 0x7e000000u) == 0x34000000u   /* cbz, cbnz */
        || (w & 0x7e000000u) == 0x36000000u   /* tbz, tbnz */
        || (w & 0xfffffc1fu) == 0xd61f0000u   /* br */
        || (w & 0xfffffc1fu) == 0xd63f0000u   /* blr */
        || (w & 0xfffffc1fu) == 0xd65f0000u   /* ret */
        || (w & 0xffe0001fu) == 0xd4000001u; /* svc */
}
/* syscall number of the svc at p when the nearest writer of x8/w8 above it is movz x8|w8,#imm with no control
   flow in between; -1 when unknown (another writer, or a field that may be a second destination) */
static long svc_static_nr(u64 p, u64 lo) {
    for (u64 k = 1; k <= 8 && p >= lo + 4*k; k++) {
        u32 w = *(const u32*)(p - 4*k);
        if (svc_is_flow(w)) return -1;
        if ((w & 0x1f) == 8 && (w & 0x7f800000u) == 0x52800000u)
            return (long)(((u64)((w >> 5) & 0xffff)) << (((w >> 21) & 3) * 16));
        /* another writer of x8, or a second destination (ldp/stp Rt2, madd/msub Ra) that may be x8 */
        if ((w & 0x1f) == 8 || (((w & 0x3a000000u) == 0x28000000u || (w & 0x1f000000u) == 0x1b000000u) &&
                                ((w >> 10) & 0x1f) == 8))
            return -1;
    }
    return -1;
}

/* [off, off+size) lies in one executable PT_LOAD of the main program (offsets from the load bias) */
static int svc_in_exec(u64 off, u64 size) {
    for (unsigned i = 0; i < g_svc_phn; i++) {
        const struct svc_phdr*q = &g_svc_ph[i];
        if (q->type == SVC_PT_LOAD && (q->flags & SVC_PF_X) && off >= q->vaddr && size <= q->filesz &&
            off - q->vaddr <= q->filesz - size)
            return 1;
    }
    return 0;
}
static int svc_site_ok(u64 a) {
    return a >= g_svc_base && svc_in_exec(a - g_svc_base, 4) && *(const u32*)a == SVC_SVC0;
}

/* executable ranges: the SHF_EXECINSTR sections of the file when its section headers read cleanly, else the
   executable PT_LOAD segments */
static int svc_ranges(const char*h, struct svc_rng*r) {
    int n = 0, over = 0;
    long fd = SC4(N_openat, AT_FDCWD, h, O_RDONLY|O_CLOEXEC, 0);
    if (fd >= 0) {
        u8 eh[64];
        if (pread_(fd, eh, 64, 0) == 64 && eh[0] == 0x7f && eh[1] == 'E' && eh[2] == 'L' && eh[3] == 'F' &&
            eh[4] == 2 && svc_rd16(eh+58) == 64 && svc_rd16(eh+60)) {
            u32 shnum = svc_rd16(eh+60);
            u8*sh = shnum <= 512 ? malloc((size_t) shnum*64) : NULL;
            if (sh && pread_(fd, sh, (long) shnum*64, svc_rd64(eh+40)) == (long) shnum*64) {
                for (u32 i = 0; i < shnum && !over; i++) {
                    const u8*s = sh + 64*i;
                    u64 addr = svc_rd64(s+16), size = svc_rd64(s+32);
                    if (svc_rd32(s+4) == SVC_SHT_NOBITS || !(svc_rd64(s+8) & SVC_SHF_EXEC) || !size ||
                        !svc_in_exec(addr, size))
                        continue;
                    if (n == SVC_MAXR) over = 1;
                    else {
                        r[n].lo = g_svc_base + addr;
                        r[n].hi = r[n].lo + size;
                        n++;
                    }
                }
            }
            free(sh);
        }
        sc(N_close, fd, 0, 0, 0, 0, 0);
    }
    if (n && !over) return n;
    n = 0;
    for (unsigned i = 0; i < g_svc_phn && n < SVC_MAXR; i++) {
        const struct svc_phdr*q = &g_svc_ph[i];
        if (q->type == SVC_PT_LOAD && (q->flags & SVC_PF_X) && q->filesz) {
            r[n].lo = g_svc_base + q->vaddr;
            r[n].hi = r[n].lo + q->filesz;
            n++;
        }
    }
    return n;
}

/* 1-word guard (survey 3.1): the word before a candidate is an unconditional branch, br, ret or brk, or it is in the
   A64 reserved/unallocated space (op0 = 0, 1 or 3; includes udf and zero). Then the candidate is more likely the start
   of a literal pool than code. The survey found 0 such cases among 1998 real sites. */
static int svc_guard_prev(u32 w) {
    u32 op0 = (w >> 25) & 0xf;
    return (w & 0xfc000000u) == 0x14000000u     /* b */
        || (w & 0xfffffc1fu) == 0xd61f0000u     /* br */
        || (w & 0xfffffc1fu) == 0xd65f0000u     /* ret */
        || (w & 0xffe0001fu) == 0xd4200000u     /* brk */
        || op0 == 0 || op0 == 1 || op0 == 3;    /* reserved / unallocated */
}

/* every svc #0 in the ranges that may be a path or sigmask call, ascending; NULL on allocation failure. *npout counts
   the sites whose static number is a path call (svc_is_path): the automatic patch needs at least one. */
static u64*svc_scan(const char*h, u64*nout, u64*npout) {
    struct svc_rng rng[SVC_MAXR];
    int nr = svc_ranges(h, rng);
    u64 cap = 1024, n = 0, np = 0;
    u64*arr = malloc((size_t) cap*8);
    if (!arr) return NULL;
    for (int i = 0; i < nr; i++) {
        for (u64 p = rng[i].lo; p + 4 <= rng[i].hi; p += 4) {
            if (*(const u32*)p != SVC_SVC0) continue;
            st_cand++;
            if (p > rng[i].lo && svc_guard_prev(*(const u32*)(p - 4))) {
                st_guard++;
                continue;
            }
            long nrv = svc_static_nr(p, rng[i].lo);
            if (nrv >= 0 && !svc_in_set((u64) nrv)) {
                st_skip++;
                continue;
            }
            if (n == cap) {
                u64*t = realloc(arr, (size_t) cap*2*8);
                if (!t) {
                    free(arr);
                    return NULL;
                }
                arr = t;
                cap *= 2;
            }
            arr[n++] = p;
            if (nrv >= 0 && svc_is_path((u64) nrv)) np++;
        }
    }
    *nout = n;
    *npout = np;
    return arr;
}

static void svc_icache(u64 a) {
    __asm__ volatile("dc cvau, %0\n\tdsb ish\n\tic ivau, %0\n\tdsb ish\n\tisb" : : "r"(a) : "memory");
}
/* protection of the page as the ELF maps it (union of the PT_LOADs on it); text is R+X when none matches */
static int svc_page_prot(u64 page) {
    int prot = 0;
    for (unsigned i = 0; i < g_svc_phn; i++) {
        const struct svc_phdr*q = &g_svc_ph[i];
        u64 lo = g_svc_base + q->vaddr, hi = lo + q->memsz;
        if (q->type != SVC_PT_LOAD || lo >= page + g_svc_pg || hi <= page) continue;
        if (q->flags & SVC_PF_R) prot |= SVC_PROT_R;
        if (q->flags & SVC_PF_W) prot |= SVC_PROT_W;
        if (q->flags & SVC_PF_X) prot |= SVC_PROT_X;
    }
    return prot ? prot : (SVC_PROT_R | SVC_PROT_X);
}
/* writes word at each address (ascending, so page changes stay few), returns how many were written */
static u64 svc_apply(const u64*addrs, u64 n, u32 word) {
    u64 cur = 0, i;
    int prot = 0;
    for (i = 0; i < n; i++) {
        u64 a = addrs[i], page = a & ~(g_svc_pg - 1);
        if (page != cur) {
            if (cur && sc(N_mprotect, (long) cur, (long) g_svc_pg, prot, 0, 0, 0) != 0) return i;
            cur = 0;
            if (sc(N_mprotect, (long) page, (long) g_svc_pg, SVC_PROT_R|SVC_PROT_W, 0, 0, 0) != 0) return i;
            cur = page;
            prot = svc_page_prot(page);
        }
        *(volatile u32*)a = word;
        svc_icache(a);
    }
    if (cur) sc(N_mprotect, (long) cur, (long) g_svc_pg, prot, 0, 0, 0);
    return n;
}

/* a clone/rt_sigreturn site: back to the raw svc, so the call runs natively from now on */
static void svc_revert(u64 pc) {
    u64 a = pc;
    if (svc_apply(&a, 1, SVC_SVC0) != 1) {
        /* the trap would repeat forever: no safe way to run the call from the handler */
        svc_wstr("svcpatch: cannot restore the svc at "); svc_whex(pc); svc_wstr("\n");
        sc(N_exit_group, 134, 0, 0, 0, 0, 0);
    }
    st_revert++;
}

/* a trap that is not ours: the app's own brk, or a raw SIGTRAP. Chained to the app's handler, else default. */
static void svc_chain(void*info, void*ucv, u32 insn) {
    int sync = (insn & 0xffe0001fu) == 0xd4200000u;   /* any brk: returning re-runs it */
    st_foreign++;
    if (g_svc_app_h > 1) {
        if (g_svc_app_fl & SVC_SA_SIGINFO) ((void (*)(int, void*, void*)) g_svc_app_h)(SVC_SIG, info, ucv);
        else ((void (*)(int)) g_svc_app_h)(SVC_SIG);
        return;
    }
    if (g_svc_app_h == 1 && !sync) return;   /* SIG_IGN: an asynchronous SIGTRAP is dropped; ours stays */
    {
        struct svc_ksa dfl;
        memset(&dfl, 0, sizeof dfl);
        sc(N_rt_sigaction, SVC_SIG, (long) &dfl, 0, 8, 0, 0);
    }
    /* SIG_DFL now: a synchronous brk re-runs and dies; an asynchronous one is sent again and dies */
    if (!sync) sc(N_tgkill, sc(N_getpid, 0, 0, 0, 0, 0, 0), sc(N_gettid, 0, 0, 0, 0, 0, 0), SVC_SIG, 0, 0, 0);
}

static void svc_trap(int sig, void*info, void*ucv) {
    u8*uc = ucv;
    u64*regs = (u64*) (uc + SVC_UC_REGS);
    u64*pcp = (u64*) (uc + SVC_UC_PC);
    u64 pc = *pcp, nr = regs[8];
    int*ep = __errno_location();
    int saved = *ep;
    u32 insn = *(volatile u32*) pc;
    long r;
    (void) sig;
    if (insn == SVC_SVC0) {                    /* another thread put the svc back: run it */
        *ep = saved;
        return;
    }
    if (insn != SVC_BRK) {
        svc_chain(info, ucv, insn);
        *ep = saved;
        return;
    }
    st_traps++;
    if (g_svc_dbg >= 2) {
        svc_wstr("svcpatch: trap nr="); svc_wnum(nr); svc_wstr(" pc="); svc_whex(pc); svc_wstr("\n");
    }
    if (nr == N_clone || nr == N_clone3 || nr == N_rt_sigreturn) {
        svc_revert(pc);
        *ep = saved;
        return;
    }
    if (nr == N_rt_sigaction && regs[0] == SVC_SIG) {  /* SIGTRAP: virtual, as the sigaction hook does */
        st_sigact++;
        if (regs[2]) {
            u64*o = (u64*) regs[2];
            o[0] = g_svc_app_h;
            o[1] = g_svc_app_fl;
            o[2] = 0;
            o[3] = 0;
        }
        if (regs[1]) {
            const u64*k = (const u64*) regs[1];
            g_svc_app_h = k[0];
            g_svc_app_fl = (u32) k[1];
        }
        r = 0;
    } else if (nr == N_rt_sigprocmask && (regs[0] == 0 || regs[0] == 2) && regs[1]) {
        u64 m = *(const u64*) regs[1];
        st_mask++;
        m &= ~(1ull << 4);                     /* never block SIGTRAP */
        r = sc(N_rt_sigprocmask, (long) regs[0], (long) &m, (long) regs[2], (long) regs[3], 0, 0);
    } else if (svc_is_path(nr) || svc_is_sig(nr)) {
        st_shim++;
        r = syscall((long) nr, (long) regs[0], (long) regs[1], (long) regs[2], (long) regs[3], (long) regs[4],
                    (long) regs[5]);
        if (r == -1) r = -(long) *__errno_location();
    } else {
        st_raw++;
        r = sc((long) nr, (long) regs[0], (long) regs[1], (long) regs[2], (long) regs[3], (long) regs[4],
               (long) regs[5]);
    }
    regs[0] = (u64) r;
    *pcp = pc + 4;
    *ep = saved;
}

/* seccomp.h hooks: while the patch is on, the app's SIGTRAP disposition is only recorded. Declared and called only by
   seccomp.h, so without seccomp they would be unused. */
#ifndef PRX_NO_SECCOMP
static int svc_trap_act(const void*act, void*old) {
    if (!g_svc_on) return 0;
    if (old) {
        memset(old, 0, SVC_GSA_SIZE);
        *(u64*) old = g_svc_app_h;
        *(u32*) ((u8*) old + SVC_GSA_FLAGS) = (u32) g_svc_app_fl;
    }
    if (act) {
        g_svc_app_h = *(const u64*) act;
        g_svc_app_fl = *(const u32*) ((const u8*) act + SVC_GSA_FLAGS);
    }
    st_sigact++;
    return 1;
}
static int svc_trap_signal(void*h, void**old) {
    if (!g_svc_on) return 0;
    *old = (void*) g_svc_app_h;
    g_svc_app_h = (u64) h;
    g_svc_app_fl = SVC_SA_RESTART;
    st_sigact++;
    return 1;
}
static int svc_trap_mask(void) { return g_svc_on; }
#endif /* PRX_NO_SECCOMP */

/* ---- site cache: $PRX_HOME/cache/svcpatch/<fnv1a(host path)>.svc ----
   v2 header (u64): magic, dev, ino, size, mtime s, mtime ns, sites, path length, npath, flags (bit0 = Go); then the
   path; then the sites as offsets from the load bias. npath: the sites whose static number is a path call. The cache
   holds the scan of the program, whatever the mode, so it is written on every miss (also for programs not patched). */
static u64 svc_fnv(const char*s) {
    u64 h = 0xcbf29ce484222325ull;
    while (*s) {
        h ^= (u8) *s++;
        h *= 0x100000001b3ull;
    }
    return h;
}
/* $PRX_HOME/cache/svcpatch/<hash>.svc for the host path h; 0 when PRX_SHIM has no home above it. Creates nothing:
   every dynamic program gets here, so svc_cache_save makes the directories, just before it writes. */
static int svc_cache_file(const char*h, char*out) {
    const char*p = g_shim;
    long l1 = -1, l2 = -1;
    size_t i, hl;
    static const char hexd[] = "0123456789abcdef";
    u64 hv = svc_fnv(h);
    for (i = 0; p[i]; i++) if (p[i] == '/') { l2 = l1; l1 = (long) i; }
    if (l2 <= 0 || (size_t) l2 + 64 >= PM) return 0;
    hl = (size_t) l2;
    memcpy(out, p, hl);
    memcpy(out+hl, "/cache/svcpatch/", 16);
    size_t d = hl + 16;
    for (int k = 0; k < 16; k++) out[d++] = hexd[(hv >> (60 - 4*k)) & 0xf];
    memcpy(out+d, ".svc", 5);
    return 1;
}
#define SVC_CACHE_NONE 0   /* no usable file, or it does not match the program */
#define SVC_CACHE_SITES 1  /* a match: the sites are in *arrout, validated */
#define SVC_CACHE_HEAD 2   /* a match for a program the caller skips: only the header and the path were read */

/* the 80-byte header of a cache file, against the program's stat and path h and the file size sz. 1 when it matches; then
   *nout, *npout and *flout are set. */
static int svc_cache_hdr_ok(const u8*b, u64 sz, const char*h, const u8*st, u64*nout, u64*npout, u64*flout) {
    u64 n = svc_rd64(b+48), plen = svc_rd64(b+56), np = svc_rd64(b+64);
    if (svc_rd64(b) != SVC_MAGIC || svc_rd64(b+8) != svc_rd64(st) || svc_rd64(b+16) != svc_rd64(st+8) ||
        svc_rd64(b+24) != svc_rd64(st+48) || svc_rd64(b+32) != svc_rd64(st+88) || svc_rd64(b+40) != svc_rd64(st+96))
        return 0;
    if (plen != strlen(h) || plen >= PM || n >= SVC_CACHE_MAX/8 || np > n || sz != 80 + plen + n*8) return 0;
    *nout = n;
    *npout = np;
    *flout = svc_rd64(b+72);
    return 1;
}
/* the path stored after the header (at offset 80) is h */
static int svc_cache_path_ok(long fd, const char*h) {
    char pb[PM];
    long plen = (long) strlen(h);
    return plen < PM && pread_(fd, pb, plen, 80) == plen && memcmp(pb, h, (size_t) plen) == 0;
}
/* the sites recorded for this program, validated (offsets inside the executable PT_LOADs, svc words still there).
   skip_ok: the caller skips the program (it is not listed). Then, when the header says there is nothing to patch (no path
   sites, or Go), SVC_CACHE_HEAD comes back after the header and the path alone: no site array is read or validated.
   Otherwise SVC_CACHE_SITES with the sites in *arrout, or SVC_CACHE_NONE. *nout, *npout and *flout are set on a header match. */
static int svc_cache_load(const char*file, const char*h, const u8*st, int skip_ok, u64*nout, u64*npout, u64*flout, u64**arrout) {
    long fd = SC4(N_openat, AT_FDCWD, file, O_RDONLY|O_CLOEXEC, 0);
    int r = SVC_CACHE_NONE;
    u8 hd[80];
    if (fd < 0) return SVC_CACHE_NONE;
    long sz = sc(N_lseek, fd, 0, 2, 0, 0, 0);     /* SEEK_END */
    if (sz >= 80 && (u64) sz < SVC_CACHE_MAX && pread_(fd, hd, 80, 0) == 80 &&
        svc_cache_hdr_ok(hd, (u64) sz, h, st, nout, npout, flout)) {
        if (skip_ok && (*npout == 0 || (*flout & 1)) && svc_cache_path_ok(fd, h)) {
            r = SVC_CACHE_HEAD;
        } else {
            u64 plen = strlen(h), n, i;
            u8*b = malloc((size_t) sz);
            if (b && pread_(fd, b, sz, 0) == sz && svc_cache_hdr_ok(b, (u64) sz, h, st, nout, npout, flout) &&
                memcmp(b+80, h, (size_t) plen) == 0) {
                u64*arr;
                n = *nout;
                arr = malloc((size_t) (n ? n : 1)*8);
                if (arr) {
                    for (i = 0; i < n; i++) {
                        u64 a = g_svc_base + svc_rd64(b+80+plen+8*i);
                        if (!svc_site_ok(a)) break;
                        arr[i] = a;
                    }
                    if (i == n) {
                        *arrout = arr;
                        r = SVC_CACHE_SITES;
                    } else free(arr);
                }
            }
            free(b);
        }
    }
    sc(N_close, fd, 0, 0, 0, 0, 0);
    return r;
}
static char*svc_last_slash(char*s) {
    char*r = NULL;
    for (; *s; s++) if (*s == '/') r = s;
    return r;
}
/* creates <home>/cache and <home>/cache/svcpatch (EEXIST is ignored), then writes atomically: to <file>.<pid>, then
   renamed over <file> */
static void svc_cache_save(const char*file, const char*h, const u8*st, const u64*addrs, u64 n, u64 np, u64 flags) {
    u64 plen = strlen(h);
    size_t total = (size_t) (80 + plen + n*8), off = 0, fl = strlen(file);
    u8*b = malloc(total);
    char tmp[PM+24], dir[PM];
    if (!b || fl + 24 >= sizeof tmp || fl >= sizeof dir) {
        free(b);
        return;
    }
    memcpy(dir, file, fl+1);
    {
        char*a = svc_last_slash(dir);            /* before "/<hash>.svc" */
        char*c = NULL;
        if (a) {
            *a = 0;
            c = svc_last_slash(dir);             /* before "/svcpatch" */
        }
        if (c) {
            *c = 0;
            sc(N_mkdirat, AT_FDCWD, (long) dir, 0700, 0, 0, 0);
            *c = '/';
            sc(N_mkdirat, AT_FDCWD, (long) dir, 0700, 0, 0, 0);
        }
    }
    svc_wr64(b, SVC_MAGIC);
    svc_wr64(b+8, svc_rd64(st));
    svc_wr64(b+16, svc_rd64(st+8));
    svc_wr64(b+24, svc_rd64(st+48));
    svc_wr64(b+32, svc_rd64(st+88));
    svc_wr64(b+40, svc_rd64(st+96));
    svc_wr64(b+48, n);
    svc_wr64(b+56, plen);
    svc_wr64(b+64, np);
    svc_wr64(b+72, flags);
    memcpy(b+80, h, plen);
    for (u64 i = 0; i < n; i++) svc_wr64(b+80+plen+8*i, addrs[i] - g_svc_base);
    {
        /* temp name: <file>.<pid>, so concurrent writers never share one */
        size_t pl = 0;
        u64 v = (u64) sc(N_getpid, 0, 0, 0, 0, 0, 0);
        char rev[24];
        memcpy(tmp, file, fl);
        tmp[fl] = '.';
        do {
            rev[pl++] = (char) ('0' + v%10);
            v /= 10;
        } while (v);
        for (size_t j = 0; j < pl; j++) tmp[fl+1+j] = rev[pl-1-j];
        tmp[fl+1+pl] = 0;
    }
    long fd = SC4(N_openat, AT_FDCWD, tmp, O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC, 0600);
    int ok = fd >= 0;
    while (ok && off < total) {
        long w = sc(N_write, fd, (long) (b + off), (long) (total - off), 0, 0, 0);
        if (w <= 0) ok = 0;
        else off += (size_t) w;
    }
    if (fd >= 0) sc(N_close, fd, 0, 0, 0, 0, 0);
    if (!ok || sc(N_renameat, AT_FDCWD, (long) tmp, AT_FDCWD, (long) file, 0, 0) != 0)
        sc(N_unlinkat, AT_FDCWD, (long) tmp, 0, 0, 0, 0);
    free(b);
}

static int svc_main_cb(void*info, unsigned long sz, void*data) {
    const struct svc_dlpi*d = info;
    (void) sz;
    (void) data;
    if (!d->name || d->name[0]) return 0;
    g_svc_base = d->addr;
    g_svc_ph = d->phdr;
    g_svc_phn = d->phnum;
    return 1;
}

/* constructor step (init.h). listed: PRX_RAWSYS names this program (the predicate prep_exec uses). auto (PRX_SVCPATCH
   not list): an unlisted dynamic program that is not Go is patched too when its own text has a svc #0 whose number is a
   path syscall. SKIP and FORCE win over both. */
static void svc_setup(void) {
    char hb[PM], file[PM], st[256];
    const char*h;
    u64*addrs = NULL, n = 0, t0 = 0, npath = 0, flags = 0;
    long sc_pg, done = 0;
    int hit = 0, cache = 0, listed, go;
    /* under QEMU the program is not native (svc_wanted refuses it too) */
    if (!g_rl || !g_self_exe[0] || !g_svc_enabled || g_qemu[0]) return;
    /* cheap name check first, so programs outside the list pay nothing (no scan unless auto is on) */
    listed = g_rawsys[0] && svc_wanted(g_proot_skip, g_proot_force, g_rawsys, g_svc_enabled, 1, g_self_exe, NULL);
    if (!listed && !g_svc_auto) return;
    /* kept on purpose: this name-only test runs before tr() (a path walk and a stat), so a SKIP or FORCE program
       that is named by its guest path pays neither. The host-path test below covers the same names after tr(). */
    if (!listed && (proot_list_match(g_proot_skip, g_self_exe, NULL) || proot_list_match(g_proot_force, g_self_exe, NULL)))
        return;
    if (tr(AT_FDCWD, g_self_exe, hb, 1, &h) < 0 || SC4(N_newfstatat, AT_FDCWD, h, st, 0) != 0) return;
    /* recheck with the host path, so a SKIP or FORCE entry that only matches the real path wins here as it does in
       prep_exec */
    listed = g_rawsys[0] && svc_wanted(g_proot_skip, g_proot_force, g_rawsys, g_svc_enabled, 1, g_self_exe, h);
    if (!listed) {
        if (!g_svc_auto) return;
        if (proot_list_match(g_proot_skip, g_self_exe, h) || proot_list_match(g_proot_force, g_self_exe, h)) return;
    }
#ifdef PRX_NO_SECCOMP
    /* the SIGTRAP hooks live in seccomp.h; without them the app's SIGTRAP would replace ours */
    return;
#endif
    if (g_svc_dbg) t0 = svc_now_us();
    dl_iterate_phdr(svc_main_cb, NULL);
    if (!g_svc_ph) return;
    sc_pg = sysconf(SVC_SC_PAGESIZE);
    if (sc_pg > 0) g_svc_pg = (u64) sc_pg;
    cache = svc_cache_file(h, file);
    /* hit: SVC_CACHE_SITES (addrs holds the sites), or SVC_CACHE_HEAD for a program skipped below, which needs no sites */
    if (cache) hit = svc_cache_load(file, h, (const u8*) st, !listed, &n, &npath, &flags, &addrs);
    if (!hit) {
        int go_ok = 0;
        addrs = svc_scan(h, &n, &npath);
        if (!addrs) return;
        /* Go: is_go_elf reads the notes and sections of the file; unreadable counts as Go (no automatic patch). Such a
           result is not cached, so a transient read failure cannot stick to the program. */
        {
            u8 hd[64];
            long fd = SC4(N_openat, AT_FDCWD, h, O_RDONLY|O_CLOEXEC, 0);
            go = 1;
            if (fd >= 0) {
                if (pread_(fd, hd, 64, 0) == 64) {
                    go = is_go_elf((int) fd, hd, (const u8*) g_svc_ph, 56, g_svc_phn);
                    go_ok = 1;
                }
                sc(N_close, fd, 0, 0, 0, 0, 0);
            }
        }
        flags = go ? 1 : 0;
        if (cache && go_ok) svc_cache_save(file, h, (const u8*) st, addrs, n, npath, flags);
    }
    go = (int) (flags & 1);
    if (!listed && !(g_svc_auto && npath > 0 && !go)) {
        if (g_svc_dbg >= 2) {
            svc_wstr("svcpatch: auto skip sites="); svc_wnum(n);
            svc_wstr(" path="); svc_wnum(npath);
            svc_wstr(" go="); svc_wnum((u64) go);
            svc_wstr(" cache="); svc_wstr(hit ? "hit" : cache ? "miss" : "off");
            svc_wstr(" ctor_us="); svc_wnum(svc_now_us() - t0);
            svc_wstr("\n");
        }
        free(addrs);
        return;
    }
    /* a header-only hit is always skipped above (only unlisted programs ask for it), so here addrs is set */
    if (!addrs) return;
    if (n) {
        struct svc_ksa ka;
        memset(&ka, 0, sizeof ka);
        ka.h = (u64) svc_trap;
        ka.flags = SVC_SA_SIGINFO | SVC_SA_RESTART | SVC_SA_NODEFER;
        /* the handler is in before the first brk can run */
        if (sc(N_rt_sigaction, SVC_SIG, (long) &ka, 0, 8, 0, 0) == 0) {
            done = (long) svc_apply(addrs, n, SVC_BRK);
            if (done > 0) g_svc_on = 1;
            else {
                struct svc_ksa dfl;
                memset(&dfl, 0, sizeof dfl);
                sc(N_rt_sigaction, SVC_SIG, (long) &dfl, 0, 8, 0, 0);
            }
        }
    }
    if (g_svc_dbg) {
        svc_wstr("svcpatch: main="); svc_whex(g_svc_base);
        svc_wstr(" sites="); svc_wnum(n);
        svc_wstr(" applied="); svc_wnum((u64) done);
        svc_wstr(" cache="); svc_wstr(hit ? "hit" : cache ? "miss" : "off");
        svc_wstr(" candidates="); svc_wnum(st_cand);
        svc_wstr(" skipped="); svc_wnum(st_skip);
        svc_wstr(" ctor_us="); svc_wnum(svc_now_us() - t0);
        svc_wstr(" mode="); svc_wstr(listed ? "list" : "auto");
        svc_wstr(" path="); svc_wnum(npath);
        svc_wstr(" guard="); svc_wnum(st_guard);
        svc_wstr("\n");
    }
    free(addrs);
}

__attribute__((destructor)) static void svc_fini(void) {
    if (!g_svc_on || g_svc_dbg < 1) return;
    svc_wstr("svcpatch: traps="); svc_wnum(st_traps);
    svc_wstr(" shim="); svc_wnum(st_shim);
    svc_wstr(" raw="); svc_wnum(st_raw);
    svc_wstr(" reverted="); svc_wnum(st_revert);
    svc_wstr(" foreign="); svc_wnum(st_foreign);
    svc_wstr(" sigaction="); svc_wnum(st_sigact);
    svc_wstr(" sigmask="); svc_wnum(st_mask);
    svc_wstr("\n");
}

#else /* not aarch64: the list is ignored (SVC_OK is 0) */

static void svc_setup(void) {
}
#ifndef PRX_NO_SECCOMP
static int svc_trap_act(const void*act, void*old) {
    (void) act;
    (void) old;
    return 0;
}
static int svc_trap_signal(void*h, void**old) {
    (void) h;
    (void) old;
    return 0;
}
static int svc_trap_mask(void) {
    return 0;
}
#endif /* PRX_NO_SECCOMP */

#endif /* __aarch64__ */
