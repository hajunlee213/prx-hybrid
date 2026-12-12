/* exec_util.h - exec helpers: arena allocator, env filters and lookup, ELF header readers, path normalisation
 * Part of the prx shim (unity build: included by src/prx.c, not a standalone header). */
#define AR_MAX 512
struct ar {
    void*p[AR_MAX];
    int n;
};
static void*am(struct ar*a, size_t n) {
    if (a->n >= AR_MAX) return NULL;
    void*p = malloc(n ? n : 1);
    if (p) a->p[a->n++] = p;
    return p;
}
static void afree(struct ar*a) {
    while (a->n) free(a->p[--a->n]);
}
static char*acat(struct ar*a, const char*k, const char*v) {
    size_t kl = strlen(k), vl = strlen(v);
    char*d = am(a, kl+vl+1);
    if (d) {
        memcpy(d, k, kl);
        memcpy(d+kl, v, vl+1);
    }
    return d;
}
/* PRX_ESC_*: bookkeeping of the proot escape. PRX_ESC__NAME carries a stripped variable into a proot
   tree; PRX_ESC_LOADER/LIBPATH/TRAMP/EXEC are the escape's own knobs. Never passed on as they are. */
static int is_esc(const char*e) {
    return strncmp(e, "PRX_ESC_", 8) == 0;
}
static int is_ours(const char*e) {
    return envmatch(e, "LD_PRELOAD") || envmatch(e, "PRX_ROOTFS") || envmatch(e, "PRX_SHIM") || envmatch(e, "PRX_LIBPATH") || envmatch(e, "PRX_BIND") || envmatch(e, "PRX_FAKEROOT") || envmatch(e, "PRX_DNS") || envmatch(e, "PRX_LOADER") || envmatch(e, "PRX_QEMU") || envmatch(e, "QEMU_SET_ENV") || envmatch(e, "PRX_SELF_EXE") || envmatch(e, "PRX_VUSER") || envmatch(e, "PRX_CRED") || envmatch(e, "PRX_NO_ARGV0") || envmatch(e, "PRX_SECCOMP") || envmatch(e, "PRX_TRACE") || envmatch(e, "PRX_SESSION") || envmatch(e, "PRX_PROOT") || envmatch(e, "PRX_PROOT_TMP") || envmatch(e, "PRX_PROOT_FORCE") || envmatch(e, "PRX_PROOT_SKIP") || envmatch(e, "PRX_PROOT_FLAGS") || envmatch(e, "PRX_PROOT_NODEREF") || envmatch(e, "PRX_PROOT_ESCAPE") || envmatch(e, "PRX_RAWSYS") || envmatch(e, "PRX_SVCPATCH") || envmatch(e, "PRX_SVCPATCH_DEBUG") || envmatch(e, "PRX_CHROMIUM_COMPAT") || envmatch(e, "PRX_CHROMIUM_FLAGS") || envmatch(e, "PRX_VIRT_DRM") || envmatch(e, "PRX_VIRT_DRM_DRIVER") || envmatch(e, "PRX_ALLOW_KILL_ALL") || is_esc(e);
}
static const char*env_get(char*const envp[], const char*key) {
    if (!envp) return NULL;
    size_t kl = strlen(key);
    for (int i = 0; envp[i]; i++) {
        if (strncmp(envp[i], key, kl) == 0 && envp[i][kl] == '=') return envp[i]+kl+1;
    }
    return NULL;
}
/* Chromium layer settings for this exec: the environment's value wins, else the shim's own */
static int eff_chromium_compat(char*const envp[]) {
    const char*v = env_get(envp, "PRX_CHROMIUM_COMPAT");
    return v ? !(v[0] == '0' && v[1] == 0) : g_chromium_compat;
}
static const char*eff_chromium_flags(char*const envp[]) {
    const char*v = env_get(envp, "PRX_CHROMIUM_FLAGS");
    return v ? v : g_chromium_flags;
}
#if defined(__i386__)
/* ELF32 (the only class an i386 guest can run) */
#define ELF_CLASS 1
#define ELF_PHMIN 32
#define ELF_SHMIN 40
#define EH_PHOFF(h) ((u64)*(const u32*)((h)+28))
#define EH_SHOFF(h) ((u64)*(const u32*)((h)+32))
#define EH_PHES(h) (*(const u16*)((h)+42))
#define EH_PHN(h) (*(const u16*)((h)+44))
#define EH_SHES(h) (*(const u16*)((h)+46))
#define EH_SHN(h) (*(const u16*)((h)+48))
#define EH_SHSTR(h) (*(const u16*)((h)+50))
#define PH_OFF(p) ((u64)*(const u32*)((p)+4))
#define PH_VADDR(p) ((u64)*(const u32*)((p)+8))
#define PH_FILESZ(p) ((u64)*(const u32*)((p)+16))
#define PH_FLAGS(p) (*(const u32*)((p)+24))
#define PH_ALIGN(p) ((u64)*(const u32*)((p)+28))
#define SH_OFF(s) ((u64)*(const u32*)((s)+16))
#define SH_SZ(s) ((u64)*(const u32*)((s)+20))
#define DYN_SZ 8
#define DYN_TAG(d) ((long)*(const int*)(d))
#define DYN_VAL(d) ((u64)*(const u32*)((d)+4))
#else
#define ELF_CLASS 2
#define ELF_PHMIN 56
#define ELF_SHMIN 64
#define EH_PHOFF(h) (*(const u64*)((h)+32))
#define EH_SHOFF(h) (*(const u64*)((h)+40))
#define EH_PHES(h) (*(const u16*)((h)+54))
#define EH_PHN(h) (*(const u16*)((h)+56))
#define EH_SHES(h) (*(const u16*)((h)+58))
#define EH_SHN(h) (*(const u16*)((h)+60))
#define EH_SHSTR(h) (*(const u16*)((h)+62))
#define PH_FLAGS(p) (*(const u32*)((p)+4))
#define PH_OFF(p) (*(const u64*)((p)+8))
#define PH_VADDR(p) (*(const u64*)((p)+16))
#define PH_FILESZ(p) (*(const u64*)((p)+32))
#define PH_ALIGN(p) (*(const u64*)((p)+48))
#define SH_OFF(s) (*(const u64*)((s)+24))
#define SH_SZ(s) (*(const u64*)((s)+32))
#define DYN_SZ 16
#define DYN_TAG(d) (*(const long*)(d))
#define DYN_VAL(d) (*(const u64*)((d)+8))
#endif
static int elf_runpath(int fd, const u8*ph, unsigned phes, unsigned phn, char*out, size_t osz) {
    u64 dyn_off = 0, dyn_sz = 0;
    out[0] = 0;
    for (unsigned i = 0; i<phn; i++) {
        const u8*p = ph+phes*i;
        if (*(const u32*) p == 2) {
            dyn_off = PH_OFF(p);
            dyn_sz = PH_FILESZ(p);
            break;
        }
    }
    if (!dyn_sz) return 0;
    if (dyn_sz>4096) dyn_sz = 4096;
    u8 db[4096];
    long dn = pread_(fd, db, (long) dyn_sz, dyn_off);
    if (dn<DYN_SZ) return 0;
    u64 strtab = 0, rp = 0, rpath = 0;
    int hr = 0, hp = 0;
    for (long i = 0; i+DYN_SZ <= dn; i += DYN_SZ) {
        long tag = DYN_TAG(db+i);
        u64 v = DYN_VAL(db+i);
        if (tag == 0) break;
        if (tag == 5) strtab = v;
        else if (tag == 29) {
            rp = v;
            hr = 1;
        } else if (tag == 15) {
            rpath = v;
            hp = 1;
        }
    }
    if (!strtab || (!hr && !hp)) return 0;
    u64 off = 0;
    int found = 0;
    for (unsigned i = 0; i<phn && !found; i++) {
        const u8*p = ph+phes*i;
        if (*(const u32*) p != 1) continue;
        u64 po = PH_OFF(p), va = PH_VADDR(p), fs = PH_FILESZ(p);
        if (strtab >= va && strtab<va+fs) {
            off = strtab-va+po;
            found = 1;
        }
    }
    if (!found) return 0;
    long rn = pread_(fd, out, (long)(osz-1), off+(hr ? rp : rpath));
    if (rn <= 0) return 0;
    out[rn] = 0;
    return out[0] != 0;
}
static int is_go_elf(int fd, const u8*hd, const u8*ph, unsigned phes, unsigned phn) {
    for (unsigned i = 0; i<phn; i++) {
        const u8*p = ph+phes*i;
        if (*(const u32*) p != 4) continue;
        u64 fs = PH_FILESZ(p);
        if (fs<12) continue;
        u8 nbuf[4096];
        u8*nheap = NULL;
        u8*nb = nbuf;
        u64 rsz = fs>65536 ? 65536 : fs;
        if (rsz>sizeof nbuf) {
            nheap = malloc((size_t) rsz);
            if (nheap) nb = nheap;
            else rsz = sizeof nbuf;
        }
        long nn = pread_(fd, nb, (long) rsz, PH_OFF(p));
        u64 align = (ELF_CLASS == 2 && PH_ALIGN(p) == 8) ? 8ULL : 4ULL;
        u64 mask = align-1;
        long pos = 0;
        int hit = 0;
        while (pos+12 <= nn) {
            u32 namesz = *(const u32*)(nb+pos);
            u32 descsz = *(const u32*)(nb+pos+4);
            u32 ntype = *(const u32*)(nb+pos+8);
            pos += 12;
            if (namesz>(u32)(nn-pos)) break;
            if (ntype == 4 && ((namesz == 4 && memcmp(nb+pos, "Go\0\0", 4) == 0) || (namesz == 3 && memcmp(nb+pos, "Go\0", 3) == 0))) {
                hit = 1;
                break;
            }
            u64 step = (((u64) namesz+mask)&~mask)+(((u64) descsz+mask)&~mask);
            if (step>(u64)(nn-pos)) break;
            pos += (long) step;
        }
        if (nheap) free(nheap);
        if (hit) return 1;
    }
    u64 shoff = EH_SHOFF(hd);
    unsigned shes = EH_SHES(hd), shn = EH_SHN(hd), shstr = EH_SHSTR(hd);
    if (shoff && shes >= ELF_SHMIN && shes <= 128 && shn && shstr<shn) {
        u8 sh[128];
        if (pread_(fd, sh, (long) shes, shoff+(u64) shstr*shes) == (long) shes) {
            u64 so = SH_OFF(sh), ss = SH_SZ(sh);
            if (ss>10 && ss <= 524288) {
                u8 sbuf[4096];
                u8*heap = NULL;
                u8*sb = sbuf;
                if (ss>sizeof sbuf) {
                    heap = malloc((size_t) ss);
                    if (!heap) return 0;
                    sb = heap;
                }
                long sn = pread_(fd, sb, (long) ss, so);
                int hit = 0;
                for (long pos = 0; pos<sn; ) {
                    long e = pos;
                    while (e<sn && sb[e]) e++;
                    long len = e-pos;
                    if ((len == 13 && memcmp(sb+pos, ".go.buildinfo", 13) == 0) ||
                        (len == 10 && memcmp(sb+pos, ".gopclntab", 10) == 0) ||
                        (len == 16 && memcmp(sb+pos, ".note.go.buildid", 16) == 0)) {
                        hit = 1;
                        break;
                    }
                    pos = e+1;
                }
                if (heap) free(heap);
                if (hit) return 1;
            }
        }
    }
    if (shn == 0) {
        for (unsigned i = 0; i<phn; i++) {
            const u8*p = ph+phes*i;
            if (*(const u32*) p == 1 && (PH_FLAGS(p)&2) && PH_FILESZ(p) >= 14) {
                u64 fsz = PH_FILESZ(p), foff = PH_OFF(p);
                u64 max_scan = fsz>262144 ? 262144 : fsz;
                u8 cb[4096];
                for (u64 off = 0; off<max_scan; ) {
                    u64 want = max_scan-off;
                    if (want>sizeof cb) want = sizeof cb;
                    long cn = pread_(fd, cb, (long) want, foff+off);
                    if (cn<14) break;
                    for (long j = 0; j <= cn-14; j++) {
                        if (cb[j] == 0xff && memcmp(cb+j, "\xff Go buildinf:", 14) == 0) return 1;
                    }
                    if (off+(u64) cn >= max_scan || (u64) cn<sizeof cb) break;
                    off += (u64) cn-15;
                }
            }
        }
    }
    return 0;
}
static const char*base_of(const char*s) {
    const char*bn = s;
    for (const char*p = s; *p; p++) if (*p == '/') bn = p+1;
    return bn;
}
static size_t norm_abs_path(const char*in, size_t ilen, char*out, size_t cap) {
    if (!cap) return 0;
    size_t rl = 1;
    out[0] = '/';
    out[1] = 0;
    size_t i = 0;
    while (i<ilen) {
        while (i<ilen && in[i] == '/') i++;
        if (i >= ilen) break;
        size_t s = i;
        while (i<ilen && in[i] != '/') i++;
        size_t cl = i-s;
        if (cl == 1 && in[s] == '.') continue;
        if (cl == 2 && in[s] == '.' && in[s+1] == '.') {
            if (rl>1) {
                size_t j = rl-1;
                while (out[j] != '/') j--;
                rl = j ? j : 1;
                out[rl] = 0;
            }
            continue;
        }
        if (rl+(rl>1 ? 1 : 0)+cl >= cap) return 0;
        if (rl>1) out[rl++] = '/';
        memcpy(out+rl, in+s, cl);
        rl += cl;
        out[rl] = 0;
    }
    return rl;
}
/* PT_INTERP of the ELF at host path h, copied to out (NUL-terminated); 0 when it has none */
static int elf_interp_of(const char*h, char*out, size_t osz) {
    u8 hd[64];
    int found = 0;
    long fd = SC4(N_openat, AT_FDCWD, h, O_RDONLY|O_CLOEXEC, 0);
    if (fd < 0) return 0;
    if (pread_(fd, hd, 64, 0) == 64 && hd[0] == 0x7f && hd[1] == 'E' && hd[2] == 'L' && hd[3] == 'F' && hd[4] == ELF_CLASS) {
        unsigned phes = EH_PHES(hd), phn = EH_PHN(hd);
        long pn = (long)(phes*phn);
        u8 ph[64*64];
        if (phes >= ELF_PHMIN && phes <= 64 && phn && phn <= 64 && pn <= (long) sizeof ph && pread_(fd, ph, pn, EH_PHOFF(hd)) == pn) {
            for (unsigned i = 0; i<phn; i++) {
                const u8*p = ph+phes*i;
                if (*(const u32*) p != 3) continue;
                u64 sz = PH_FILESZ(p);
                if (sz>1 && sz<osz && pread_(fd, out, (long) sz, PH_OFF(p)) == (long) sz) {
                    out[sz-1] = 0;
                    found = out[0] != 0;
                }
                break;
            }
        }
    }
    sc(N_close, fd, 0, 0, 0, 0, 0);
    return found;
}
static const char*guest_exec_exists(const char*p1, const char*p2) {
    const char*cands[2] = {p1, p2};
    for (int i = 0; i<2; i++) {
        if (!cands[i]) continue;
        char hb[PM];
        const char*h;
        if (tr(AT_FDCWD, cands[i], hb, 1, &h) == 0 && SC3(N_faccessat, AT_FDCWD, h, X_OK) == 0) {
            return cands[i];
        }
    }
    return NULL;
}
