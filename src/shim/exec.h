/* exec.h - exec/spawn/system/popen with loader and env rewriting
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
    return envmatch(e, "LD_PRELOAD") || envmatch(e, "PRX_ROOTFS") || envmatch(e, "PRX_SHIM") || envmatch(e, "PRX_LIBPATH") || envmatch(e, "PRX_BIND") || envmatch(e, "PRX_FAKEROOT") || envmatch(e, "PRX_DNS") || envmatch(e, "PRX_LOADER") || envmatch(e, "PRX_QEMU") || envmatch(e, "QEMU_SET_ENV") || envmatch(e, "PRX_SELF_EXE") || envmatch(e, "PRX_VUSER") || envmatch(e, "PRX_CRED") || envmatch(e, "PRX_NO_ARGV0") || envmatch(e, "PRX_SECCOMP") || envmatch(e, "PRX_TRACE") || envmatch(e, "PRX_SESSION") || envmatch(e, "PRX_PROOT") || envmatch(e, "PRX_PROOT_TMP") || envmatch(e, "PRX_PROOT_FORCE") || envmatch(e, "PRX_PROOT_SKIP") || envmatch(e, "PRX_PROOT_FLAGS") || envmatch(e, "PRX_PROOT_NODEREF") || envmatch(e, "PRX_PROOT_ESCAPE") || envmatch(e, "PRX_RAWSYS") || envmatch(e, "PRX_SVCPATCH") || envmatch(e, "PRX_SVCPATCH_DEBUG") || is_esc(e);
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
static const char*build_libpath(struct ar*a, const char*rp) {
    if (!rp || !rp[0] || !g_rl) return g_libpath;
    size_t gl = strlen(g_libpath), tot = gl+1;
    for (const char*q = rp; *q; ) {
        const char*e = q;
        while (*e && *e != ':') e++;
        if (*q == '/') tot += g_rl+(size_t)(e-q)+1;
        q = *e ? e+1 : e;
    }
    char*o = am(a, tot);
    if (!o) return g_libpath;
    size_t k = 0;
    for (const char*q = rp; *q; ) {
        const char*e = q;
        while (*e && *e != ':') e++;
        if (*q == '/') {
            memcpy(o+k, g_root, g_rl);
            k += g_rl;
            memcpy(o+k, q, (size_t)(e-q));
            k += (size_t)(e-q);
            o[k++] = ':';
        }
        q = *e ? e+1 : e;
    }
    memcpy(o+k, g_libpath, gl+1);
    return o;
}
static const char*strip_shim(struct ar*a, const char*up) {
    size_t sl = strlen(g_shim), ul = strlen(up);
    char*o = am(a, ul+1);
    if (!o) return up;
    size_t k = 0;
    const char*q = up;
    while (*q) {
        const char*e = q;
        while (*e && *e != ':') e++;
        size_t l = (size_t)(e-q);
        if (l && !(l == sl && memcmp(q, g_shim, sl) == 0)) {
            if (k) o[k++] = ':';
            memcpy(o+k, q, l);
            k += l;
        }
        q = *e ? e+1 : e;
    }
    o[k] = 0;
    return o;
}
static void exec_cred_prepare(const char*h) {
    g_pcr_ok = 0;
    if (!g_user) return;
    memcpy(g_pcr, g_cr, sizeof g_pcr);
    char st[256];
    if (SC4(N_newfstatat, AT_FDCWD, h, st, 0) == 0) {
        u32 mode = *(const u32*)(st+MODE_OFF);
        u32 fu = *(const u32*)(st+OFF_UID), fg = *(const u32*)(st+OFF_UID+4);
        if ((mode&0170000) == 0100000 && (mode&06000) && fu == g_ruid) {
            int rt = own_is_root_host(h);
            if (mode&04000) g_pcr[C_EU] = rt ? 0 : fu;
            if ((mode&02000) && (mode&0010)) g_pcr[C_EG] = rt ? 0 : fg;
        }
    }
    g_pcr[C_SU] = g_pcr[C_FU] = g_pcr[C_EU];
    g_pcr[C_SG] = g_pcr[C_FG] = g_pcr[C_EG];
    g_pcr_ok = 1;
}
static const char*env_get(char*const envp[], const char*key) {
    if (!envp) return NULL;
    size_t kl = strlen(key);
    for (int i = 0; envp[i]; i++) {
        if (strncmp(envp[i], key, kl) == 0 && envp[i][kl] == '=') return envp[i]+kl+1;
    }
    return NULL;
}
static const char*eff_proot_val(char*const envp[]) {
    const char*ep = env_get(envp, "PRX_PROOT");
    if (ep) {
        if (ep[0] == 0 || (ep[0] == '0' && ep[1] == 0)) return "";
        if (ep[0] == '1' && ep[1] == 0) return g_proot;
        return ep;
    }
    return g_proot;
}
static const char*eff_str_val(char*const envp[], const char*key, const char*fallback) {
    const char*v = env_get(envp, key);
    return v ? v : fallback;
}
/* escape enabled for this exec: the environment's PRX_PROOT_ESCAPE, else the shim's own setting */
static int eff_escape(char*const envp[]) {
    const char*v = env_get(envp, "PRX_PROOT_ESCAPE");
    return v ? v[0] == '1' : g_proot_escape;
}
/* PRX_SVCPATCH is a switch: only the value 0 turns svcpatch off; the environment's value wins, else the shim's */
static int eff_svc_on(char*const envp[]) {
    const char*v = env_get(envp, "PRX_SVCPATCH");
    return v ? !(v[0] == '0' && v[1] == 0) : g_svc_enabled;
}
static int proot_list_match(const char*list, const char*gp, const char*h);
static char**mkenv(struct ar*a, char*const envp[], int native, const char*cur_exe) {
    int n = 0;
    while (envp && envp[n]) n++;
    char**ne = am(a, (size_t)(n+40)*sizeof (char*));
    if (!ne) return NULL;
    int k = 0;
    const char*user_preload = NULL;
    for (int i = 0; i<n; i++) {
        if (envmatch(envp[i], "LD_PRELOAD")) user_preload = envp[i]+11;
        if (!is_ours(envp[i])) ne[k++] = envp[i];
    }
    if (user_preload && user_preload[0]) user_preload = strip_shim(a, user_preload);
    if (!native) {
        if (user_preload && user_preload[0]) {
            char*t1 = acat(a, g_shim, ":");
            char*t2 = acat(a, t1, user_preload);
            ne[k++] = acat(a, "LD_PRELOAD=", t2);
        } else {
            ne[k++] = acat(a, "LD_PRELOAD=", g_shim);
        }
        ne[k++] = acat(a, "PRX_ROOTFS=", g_root);
        ne[k++] = acat(a, "PRX_SHIM=", g_shim);
        ne[k++] = acat(a, "PRX_LIBPATH=", g_libpath);
        ne[k++] = acat(a, "PRX_BIND=", g_bindenv);
        ne[k++] = acat(a, "PRX_DNS=", g_dns);
        ne[k++] = acat(a, "PRX_FAKEROOT=", g_fake ? "1" : "0");
        if (g_user) {
            char cb[4096];
            cr_encode(g_pcr_ok ? g_pcr : g_cr, cb);
            ne[k++] = acat(a, "PRX_VUSER=", g_vuser);
            ne[k++] = acat(a, "PRX_CRED=", cb);
        }
        if (cur_exe && cur_exe[0]) ne[k++] = acat(a, "PRX_SELF_EXE=", cur_exe);
        if (g_loader[0]) ne[k++] = acat(a, "PRX_LOADER=", g_loader);
        if (g_noargv0) ne[k++] = acat(a, "PRX_NO_ARGV0=", "1");
        if (!g_seccomp) ne[k++] = acat(a, "PRX_SECCOMP=", "0");
        if (g_trace) ne[k++] = acat(a, "PRX_TRACE=", "1");
        if (g_qemu[0]) ne[k++] = acat(a, "PRX_QEMU=", g_qemu);
        {
            const char*ep = eff_proot_val(envp);
            const char*ef = eff_str_val(envp, "PRX_PROOT_FORCE", g_proot_force);
            const char*es = eff_str_val(envp, "PRX_PROOT_SKIP", g_proot_skip);
            const char*rs = eff_str_val(envp, "PRX_RAWSYS", g_rawsys);
            if (ep[0]) ne[k++] = acat(a, "PRX_PROOT=", ep);
            if (ep[0] && eff_escape(envp)) ne[k++] = acat(a, "PRX_PROOT_ESCAPE=", "1");
            if (g_proot_tmp[0]) ne[k++] = acat(a, "PRX_PROOT_TMP=", g_proot_tmp);
            if (g_proot_noderef) ne[k++] = acat(a, "PRX_PROOT_NODEREF=", "1");
            if (ef[0]) ne[k++] = acat(a, "PRX_PROOT_FORCE=", ef);
            if (es[0]) ne[k++] = acat(a, "PRX_PROOT_SKIP=", es);
            /* passed whenever set, also without svcpatch: a child on a non-aarch64 build still demotes RAWSYS programs to proot */
            if (rs[0]) ne[k++] = acat(a, "PRX_RAWSYS=", rs);
            if (!eff_svc_on(envp)) ne[k++] = acat(a, "PRX_SVCPATCH=", "0");
            if (g_proot_flags[0]) ne[k++] = acat(a, "PRX_PROOT_FLAGS=", g_proot_flags);
        }
        if (SVC_OK && g_svc_dbg) ne[k++] = acat(a, "PRX_SVCPATCH_DEBUG=", g_svc_dbg >= 2 ? "2" : "1");
        int has = 0;
        for (int i = 0; i<n; i++) if (envmatch(envp[i], "GLIBC_TUNABLES")) has = 1;
        if (!has && SECCOMP_ON()) ne[k++] = acat(a, "GLIBC_TUNABLES=", "glibc.pthread.rseq=0");
    }
    if (g_sess[0]) ne[k++] = acat(a, "PRX_SESSION=", g_sess);
    if (!native && g_qemu[0]) {
        const char*pl = NULL, *ll = NULL;
        int j = 0;
        for (int i = 0; i<k; i++) {
            if (envmatch(ne[i], "LD_PRELOAD")) pl = ne[i];
            else if (envmatch(ne[i], "LD_LIBRARY_PATH")) ll = ne[i];
            else ne[j++] = ne[i];
        }
        k = j;
        if (pl || ll) {
            char*se = acat(a, "QEMU_SET_ENV=", pl ? pl : ll);
            if (se && pl && ll) {
                char*t = acat(a, se, ",");
                se = t ? acat(a, t, ll) : NULL;
            }
            ne[k++] = se;
        }
    }
    ne[k] = NULL;
    for (int i = 0; i<k; i++) if (!ne[i]) return NULL;
    return ne;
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
static int proot_list_match_one(const char*list, const char*gp) {
    if (!list || !list[0] || !gp || !gp[0]) return 0;
    char gnorm[PM];
    size_t gnl = 0;
    if (gp[0] == '/') gnl = norm_abs_path(gp, strlen(gp), gnorm, sizeof gnorm);
    const char*bn = base_of(gp);
    size_t gl = strlen(gp), bl = strlen(bn);
    const char*q = list;
    while (*q) {
        const char*e = q;
        while (*e && *e != ':') e++;
        size_t tl = (size_t)(e-q);
        if (tl) {
            if (q[0] == '/') {
                char tnorm[PM];
                size_t tnl = norm_abs_path(q, tl, tnorm, sizeof tnorm);
                if (gnl && tnl) {
                    if (tnl == gnl && memcmp(gnorm, tnorm, tnl) == 0) return 1;
                } else if (tl == gl && memcmp(gp, q, tl) == 0) {
                    return 1;
                }
            } else {
                if (tl == bl && memcmp(bn, q, tl) == 0) return 1;
            }
        }
        q = *e ? e+1 : e;
    }
    return 0;
}
static int proot_list_match(const char*list, const char*gp, const char*h) {
    if (!list || !list[0]) return 0;
    if (proot_list_match_one(list, gp)) return 1;
    if (h && h[0]) {
        char rbuf[PM];
        const char*gp_real = NULL;
        if (hasroot(h)) {
            gp_real = h+g_rl;
            if (!*gp_real) gp_real = "/";
        } else {
            gp_real = rev_bind(h, rbuf);
            if (!gp_real) gp_real = h;
        }
        if (gp_real && strcmp(gp_real, gp) != 0 && proot_list_match_one(list, gp_real)) return 1;
    }
    return 0;
}
/* svcpatch predicate, shared by prep_exec (parent) and svc_setup (child, svcpatch.h): this dynamic program runs
   through the loader with the shim and its raw svc sites patched. SKIP and FORCE win over RAWSYS. */
static int svc_wanted(const char*skip, const char*force, const char*rawsys, int svc_on, int have, const char*gp, const char*h) {
    return SVC_OK && have && !g_qemu[0] && svc_on && !proot_list_match(skip, gp, h) && !proot_list_match(force, gp, h) && proot_list_match(rawsys, gp, h);
}
static int val_has_root(const char*v) {
    if (!g_rl || !v) return 0;
    const char*q = v;
    while (*q) {
        const char*e = q;
        while (*e && *e != ':') e++;
        size_t sl = (size_t)(e-q);
        if (sl >= g_rl && memcmp(q, g_root, g_rl) == 0 && (sl == g_rl || q[g_rl] == '/')) return 1;
        q = *e ? e+1 : e;
    }
    return 0;
}
static char*strip_root_segs(struct ar*a, const char*v) {
    size_t vl = strlen(v);
    char*o = am(a, vl+1);
    if (!o) return NULL;
    size_t k = 0;
    const char*q = v;
    while (*q) {
        const char*e = q;
        while (*e && *e != ':') e++;
        size_t sl = (size_t)(e-q);
        int is_r = (g_rl && sl >= g_rl && memcmp(q, g_root, g_rl) == 0 && (sl == g_rl || q[g_rl] == '/'));
        if (sl && !is_r) {
            if (k) o[k++] = ':';
            memcpy(o+k, q, sl);
            k += sl;
        }
        q = *e ? e+1 : e;
    }
    o[k] = 0;
    return o;
}
static int in_colon_list(const char*list, const char*seg, size_t sl) {
    if (!list || !list[0]) return 0;
    const char*q = list;
    while (*q) {
        const char*e = q;
        while (*e && *e != ':') e++;
        if ((size_t)(e-q) == sl && memcmp(q, seg, sl) == 0) return 1;
        q = *e ? e+1 : e;
    }
    return 0;
}
static char*extract_guest_ldlp(struct ar*a, char*const envp[]) {
    const char*v = env_get(envp, "LD_LIBRARY_PATH");
    if (!v || !v[0]) return NULL;
    size_t vl = strlen(v);
    char*o = am(a, vl+1);
    if (!o) return NULL;
    size_t k = 0;
    const char*q = v;
    while (*q) {
        const char*e = q;
        while (*e && *e != ':') e++;
        size_t sl = (size_t)(e-q);
        int is_r = (g_rl && sl >= g_rl && memcmp(q, g_root, g_rl) == 0 && (sl == g_rl || q[g_rl] == '/'));
        if (sl && !is_r && !in_colon_list(g_libpath, q, sl)) {
            if (k) o[k++] = ':';
            memcpy(o+k, q, sl);
            k += sl;
        }
        q = *e ? e+1 : e;
    }
    o[k] = 0;
    return k ? o : NULL;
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
/* proot --prx-escape (contract 4-2): what an escape exec needs. Only ever set by esc_resolve(). */
struct esc {
    const char*loader;
    const char*libpath;
    const char*tramp;
};
/* Escape targets: the trampoline is the guest's /usr/bin/true; the loader is PRX_LOADER if set, else the
   PT_INTERP of that trampoline. 0 when either is missing, so the exec keeps the plain proot behaviour. */
static int esc_resolve(struct ar*a, struct esc*ex) {
    char tb[PM], ib[PM], lb[PM];
    const char*th, *lh;
    if (!g_shim[0] || tr(AT_FDCWD, "/usr/bin/true", tb, 1, &th) < 0) return 0;
    if (SC3(N_faccessat, AT_FDCWD, th, X_OK) != 0) return 0;
    if (g_loader[0]) {
        lh = g_loader;
    } else {
        if (!elf_interp_of(th, ib, sizeof ib)) return 0;
        if (tr(AT_FDCWD, ib, lb, 1, &lh) < 0) return 0;
    }
    if (SC3(N_faccessat, AT_FDCWD, lh, X_OK) != 0) return 0;
    ex->tramp = acat(a, th, "");
    ex->loader = acat(a, lh, "");
    ex->libpath = g_libpath;
    return ex->tramp && ex->loader;
}
/* ex != NULL: an escape exec. Stripped variables are kept as PRX_ESC__NAME, the trampoline's own knobs are added. */
static char**mkenv_proot(struct ar*a, char*const envp[], const struct esc*ex) {
    int n = 0;
    while (envp && envp[n]) n++;
    char**ne = am(a, (size_t)(2*n+56)*sizeof (char*));
    if (!ne) return NULL;
    /* proot's temp dir: g_proot_tmp, else a writable TMPDIR, else /tmp (works for dynamic PRX_PROOT too) */
    const char*ptmp = g_proot_tmp;
    if (!ptmp[0]) {
        const char*td = env_get(envp, "TMPDIR");
        ptmp = (td && td[0] && SC3(N_faccessat, AT_FDCWD, td, 2) == 0) ? td : "/tmp";
    }
    int k = 0, has_ptmp = 0;
    for (int i = 0; i<n; i++) {
        const char*e = envp[i];
        /* an outer escape's bookkeeping never travels on; with an escape, a stripped variable is carried as PRX_ESC__NAME */
        if (is_esc(e)) continue;
        if (is_ours(e)) continue;
        /* BASH_ENV: the argv[0]-preserving "bash -c" wrapper must not source it before the target runs */
        if (envmatch(e, "LD_LIBRARY_PATH") || envmatch(e, "BASH_ENV")) continue;
        if (envmatch(e, "GCONV_PATH") && val_has_root(e+11)) {
            char*s = strip_root_segs(a, e+11);
            if (!s) return NULL;
            if (s[0]) ne[k++] = acat(a, "GCONV_PATH=", s);
            continue;
        }
        if (envmatch(e, "LOCPATH") && val_has_root(e+8)) {
            char*s = strip_root_segs(a, e+8);
            if (!s) return NULL;
            if (s[0]) ne[k++] = acat(a, "LOCPATH=", s);
            continue;
        }
        if (envmatch(e, "TZDIR") && val_has_root(e+6)) {
            char*s = strip_root_segs(a, e+6);
            if (!s) return NULL;
            if (s[0]) ne[k++] = acat(a, "TZDIR=", s);
            continue;
        }
        if (envmatch(e, "TZ") && e[3] == ':' && val_has_root(e+4)) continue;
        if (envmatch(e, "PROOT_TMP_DIR")) {
            if (g_proot_tmp[0]) continue;
            if (!e[14] || SC3(N_faccessat, AT_FDCWD, e+14, 2) != 0) continue;
            has_ptmp = 1;
        }
        ne[k++] = envp[i];
    }
    if (ex) {
        /* carry what a native child would get (mkenv), built from the shim's own state: an empty envp
           (env -i) must still restore PRX_ROOTFS, LD_PRELOAD, GLIBC_TUNABLES and the rest */
        char**nat = mkenv(a, envp, 0, NULL);
        if (!nat) return NULL;
        for (int i = 0; nat[i]; i++) {
            const char*e = nat[i];
            if (envmatch(e, "PRX_SESSION")) continue;
            int in_envp = 0;
            for (int j = 0; j<n && !in_envp; j++) in_envp = (strcmp(envp[j], e) == 0);
            if (is_ours(e) || !in_envp) ne[k++] = acat(a, "PRX_ESC__", e);
        }
        ne[k++] = acat(a, "PRX_ESC_LOADER=", ex->loader);
        ne[k++] = acat(a, "PRX_ESC_LIBPATH=", ex->libpath);
        ne[k++] = acat(a, "PRX_ESC_TRAMP=", ex->tramp);
    }
    if (g_sess[0]) ne[k++] = acat(a, "PRX_SESSION=", g_sess);
    if (!has_ptmp) ne[k++] = acat(a, "PROOT_TMP_DIR=", ptmp);
    ne[k] = NULL;
    for (int i = 0; i<k; i++) if (!ne[i]) return NULL;
    return ne;
}
static char*u32_to_str(char*dst, u32 v) {
    char tmp[16];
    int n = 0;
    do {
        tmp[n++] = (char)('0'+(v%10));
        v /= 10;
    } while (v);
    while (n) *dst++ = tmp[--n];
    *dst = 0;
    return dst;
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
static char**build_proot_argv(struct ar*a, const char*proot_bin, const char*gp, char*const av[], int argc, const char*guest_ldlp, const char*cwd_override, int esc) {
    char**nv = am(a, (size_t)(argc+2*g_nb+64)*sizeof (char*));
    if (!nv) return NULL;
    int k = 0;
    nv[k++] = (char*) proot_bin;
    nv[k++] = "-r";
    nv[k++] = g_root;
    {
        const char*q = g_proot_flags;
        int nf = 0;
        while (*q && nf<16) {
            while (*q == ' ') q++;
            if (!*q) break;
            const char*e = q;
            while (*e && *e != ' ') e++;
            size_t fl = (size_t)(e-q);
            char*f = am(a, fl+1);
            if (!f) return NULL;
            memcpy(f, q, fl);
            f[fl] = 0;
            nv[k++] = f;
            nf++;
            q = e;
        }
    }
    if (esc) nv[k++] = "--prx-escape";
    if (g_fake) {
        nv[k++] = "-0";
    } else if (g_user) {
        u32 eu = g_pcr_ok ? g_pcr[C_EU] : g_cr[C_EU];
        u32 eg = g_pcr_ok ? g_pcr[C_EG] : g_cr[C_EG];
        if (eu == 0 && eg == 0) {
            nv[k++] = "-0";
        } else if (eu != g_ruid || eg != g_rgid) {
            char*idbuf = am(a, 32);
            if (!idbuf) return NULL;
            char*p = u32_to_str(idbuf, eu);
            *p++ = ':';
            u32_to_str(p, eg);
            nv[k++] = "-i";
            nv[k++] = idbuf;
        }
    }
    /* Pass 1: user binds first (sub-binds before /proc or /sys); '!' (no-dereference) only on Termux proot */
    for (int i = g_builtin_nb; i<g_nb; i++) {
        char st[256];
        if (SC4(N_newfstatat, AT_FDCWD, g_bhost[i], st, 0) != 0) continue;
        size_t hl = g_bhlen[i], gl = g_bindlen[i];
        char*b = am(a, hl+1+gl+2);
        if (!b) return NULL;
        memcpy(b, g_bhost[i], hl);
        b[hl] = ':';
        memcpy(b+hl+1, g_bind[i], gl);
        size_t bl = hl+1+gl;
        if (g_proot_noderef) b[bl++] = '!';
        b[bl] = 0;
        nv[k++] = "-b";
        nv[k++] = b;
    }
    /* Pass 2: built-in binds (no '!', preserving /dev/ptmx -> /dev/pts/ptmx) */
    for (int i = 0; i<g_builtin_nb; i++) {
        if (g_bid[i] && (strcmp(g_bhost[i], "/dev/fd") == 0 ||
                         strcmp(g_bhost[i], "/dev/stdin") == 0 ||
                         strcmp(g_bhost[i], "/dev/stdout") == 0 ||
                         strcmp(g_bhost[i], "/dev/stderr") == 0)) continue;
        char st[256];
        if (SC4(N_newfstatat, AT_FDCWD, g_bhost[i], st, 0) != 0) continue;
        nv[k++] = "-b";
        if (g_bid[i]) {
            nv[k++] = g_bhost[i];
        } else {
            size_t hl = g_bhlen[i], gl = g_bindlen[i];
            char*b = am(a, hl+1+gl+1);
            if (!b) return NULL;
            memcpy(b, g_bhost[i], hl);
            b[hl] = ':';
            memcpy(b+hl+1, g_bind[i], gl+1);
            nv[k++] = b;
        }
    }
    char cwd[PM], rbuf[PM];
    const char*gcwd = "/";
    if (cwd_override && cwd_override[0]) {
        gcwd = cwd_override;
    } else {
        long cn = sc(N_getcwd, (long) cwd, PM, 0, 0, 0, 0);
        if (cn>0) {
            if (hasroot(cwd)) {
                gcwd = cwd+g_rl;
                if (!*gcwd) gcwd = "/";
            } else {
                int best = -1;
                size_t best_hl = 0;
                for (int i = 0; i<g_nb; i++) {
                    size_t hl = g_bhlen[i];
                    if (strncmp(cwd, g_bhost[i], hl) == 0 && (cwd[hl] == 0 || cwd[hl] == '/')) {
                        if (hl>best_hl || (hl == best_hl && i >= g_builtin_nb && best<g_builtin_nb)) {
                            best = i;
                            best_hl = hl;
                        }
                    }
                }
                if (best >= 0) {
                    size_t gl = g_bindlen[best], rl = strlen(cwd+best_hl);
                    if (gl+rl<PM) {
                        memcpy(rbuf, g_bind[best], gl);
                        memcpy(rbuf+gl, cwd+best_hl, rl+1);
                        gcwd = rbuf;
                    }
                }
            }
        }
    }
    char*wcopy = acat(a, gcwd, "");
    if (!wcopy) return NULL;
    nv[k++] = "-w";
    nv[k++] = wcopy;
    if (guest_ldlp && guest_ldlp[0]) {
        const char*env_gp = guest_exec_exists("/usr/bin/env", "/bin/env");
        if (env_gp) {
            nv[k++] = (char*) env_gp;
            nv[k++] = acat(a, "LD_LIBRARY_PATH=", guest_ldlp);
        }
    }
    int need_a0 = (av[0] && av[0][0]) && (av[0][0] == '-' || strcmp(base_of(av[0]), base_of(gp)) != 0);
    if (need_a0) {
        const char*bash_gp = guest_exec_exists("/bin/bash", "/usr/bin/bash");
        if (bash_gp) {
            nv[k++] = (char*) bash_gp;
            nv[k++] = "-c";
            nv[k++] = "a=\"$1\";p=\"$2\";shift 2;exec -a \"$a\" \"$p\" \"$@\"";
            nv[k++] = "_";
            nv[k++] = av[0];
            nv[k++] = (char*) gp;
            for (int j = 1; j<argc; j++) nv[k++] = av[j];
        } else {
            nv[k++] = (char*) gp;
            for (int j = 1; j<argc; j++) nv[k++] = av[j];
        }
    } else {
        nv[k++] = (char*) gp;
        for (int j = 1; j<argc; j++) nv[k++] = av[j];
    }
    nv[k] = NULL;
    for (int i = 0; i<k; i++) if (!nv[i]) return NULL;
    return nv;
}
static int is_user_id_bind(const char*p) {
    if (!p || p[0] != '/') return 0;
    int bi = in_bind(p);
    return bi>g_builtin_nb && g_bid[bi-1];
}
static int prep_exec(struct ar*a, const char*path, char*const argv[], char*const envp[], const char**op, char***oa, char***oe, const char*cwd_override) {
    int argc = 0;
    while (argv && argv[argc]) argc++;
    char**av = am(a, (size_t)(argc+8)*sizeof (char*));
    if (!av) return (int) fail(ENOMEM);
    g_pcr_ok = 0;
    for (int i = 0; i<argc; i++) av[i] = argv[i];
    av[argc] = NULL;
    if (!argc) {
        av[0] = (char*) path;
        av[1] = NULL;
        argc = 1;
    }
    if (!g_rl) {
        *op = path;
        *oa = av;
        *oe = (char**) envp;
        return 0;
    }
    char gpath[PM];
    const char*gp = path;
    if (g_self_exe[0] && is_proc_exe(gp)) {
        gp = g_self_exe;
        if (argc>0 && is_proc_exe(av[0])) av[0] = (char*) g_self_exe;
    } else if (gp[0] != '/') {
        if (mkabs(AT_FDCWD, gp, gpath) == 0) {
            gp = gpath;
        } else {
            char cwd[PM];
            long cn = sc(N_getcwd, (long) cwd, PM, 0, 0, 0, 0);
            if (cn>0 && is_user_id_bind(cwd)) {
                size_t cl = strlen(cwd), pl = strlen(gp);
                if (cl+1+pl<PM) {
                    memcpy(gpath, cwd, cl);
                    if (gpath[cl-1] != '/') gpath[cl++] = '/';
                    memcpy(gpath+cl, gp, pl+1);
                    gp = gpath;
                }
            }
        }
    }
    const char*eff_proot = eff_proot_val(envp);
    const char*eff_force = eff_str_val(envp, "PRX_PROOT_FORCE", g_proot_force);
    const char*eff_skip = eff_str_val(envp, "PRX_PROOT_SKIP", g_proot_skip);
    const char*eff_rawsys = eff_str_val(envp, "PRX_RAWSYS", g_rawsys);
    int eff_svc = eff_svc_on(envp);
    int proot_active = (eff_proot[0] && !g_qemu[0] && !proot_list_match(eff_skip, gp, NULL));
    for (int depth = 0; depth<6; depth++) {
        char*hb = am(a, PM);
        const char*h;
        int from_user_id = 0;
        if (!hb) return (int) fail(ENOMEM);
        if (tr(AT_FDCWD, gp, hb, 1, &h)<0) return-1;
        if (h == gp) {
            if (!is_user_id_bind(gp)) {
                *op = h;
                *oa = av;
                *oe = mkenv(a, envp, 1, gp);
                return*oe ? 0 : (int) fail(ENOMEM);
            }
            from_user_id = 1;
        }
        long r = SC3(N_faccessat, AT_FDCWD, h, 1);
        if (r<0) return (int) ret(r);
        long fd = SC4(N_openat, AT_FDCWD, h, O_RDONLY|O_CLOEXEC, 0);
        if (fd<0) return (int) ret(fd);
        u8 hd[512];
        long hn = SC3(N_read, fd, hd, sizeof hd);
        if (hn<4) {
            sc(N_close, fd, 0, 0, 0, 0, 0);
            return (int) fail(ENOEXEC);
        }
        if (hd[0] == '#' && hd[1] == '!') {
            sc(N_close, fd, 0, 0, 0, 0, 0);
            long i = 2, e;
            while (i<hn && (hd[i] == ' ' || hd[i] == '\t')) i++;
            long s = i;
            while (i<hn && hd[i] != ' ' && hd[i] != '\t' && hd[i] != '\n') i++;
            if (i == s) return (int) fail(ENOEXEC);
            char*interp = am(a, (size_t)(i-s)+1);
            if (!interp) return (int) fail(ENOMEM);
            memcpy(interp, hd+s, (size_t)(i-s));
            interp[i-s] = 0;
            /* Host script in an identity bind whose interpreter exists only on the host (e.g.
               /data/data/com.termux/files/usr/bin/bash): the guest rootfs cannot run it, so let the
               kernel run the script natively. av is still the argv of the pending exec of gp here,
               which is exactly what the kernel would receive. */
            if (from_user_id && !guest_exec_exists(interp, NULL) && SC3(N_faccessat, AT_FDCWD, interp, X_OK) == 0) {
                *op = h;
                *oa = av;
                *oe = mkenv(a, envp, 1, gp);
                return*oe ? 0 : (int) fail(ENOMEM);
            }
            while (i<hn && (hd[i] == ' ' || hd[i] == '\t')) i++;
            s = i;
            while (i<hn && hd[i] != '\n') i++;
            e = i;
            while (e>s && (hd[e-1] == ' ' || hd[e-1] == '\t' || hd[e-1] == '\r')) e--;
            char*iarg = NULL;
            if (e>s) {
                iarg = am(a, (size_t)(e-s)+1);
                if (!iarg) return (int) fail(ENOMEM);
                memcpy(iarg, hd+s, (size_t)(e-s));
                iarg[e-s] = 0;
            }
            char**nv = am(a, (size_t)(argc+8)*sizeof (char*));
            if (!nv) return (int) fail(ENOMEM);
            int k = 0;
            nv[k++] = interp;
            if (iarg) nv[k++] = iarg;
            nv[k++] = (char*) gp;
            for (int j = 1; j<argc; j++) nv[k++] = av[j];
            nv[k] = NULL;
            av = nv;
            argc = k;
            gp = interp;
            continue;
        }
        if (!(hd[0] == 0x7f && hd[1] == 'E' && hd[2] == 'L' && hd[3] == 'F') || hn<(ELF_CLASS == 1 ? 52 : 64) || hd[4] != ELF_CLASS) {
            sc(N_close, fd, 0, 0, 0, 0, 0);
            return (int) fail(ENOEXEC);
        }
        u64 phoff = EH_PHOFF(hd);
        unsigned phes = EH_PHES(hd), phn = EH_PHN(hd);
        char interp[256];
        char rpbuf[1024];
        int have = 0, is_go = 0;
        rpbuf[0] = 0;
        if (phes >= ELF_PHMIN && phes <= 64 && phn && phn <= 2048) {
            u8 ph_stack[64*40];
            u8*ph_heap = NULL;
            u8*ph = ph_stack;
            if (phn>40) {
                ph_heap = malloc((size_t) phes*phn);
                if (ph_heap) ph = ph_heap;
            }
            if (phn <= 40 || ph_heap) {
                long pn = pread_(fd, ph, (long)(phes*phn), phoff);
                if (pn >= (long)(phes*phn)) elf_runpath((int) fd, ph, phes, phn, rpbuf, sizeof rpbuf);
                for (unsigned i = 0; pn >= (long)(phes*(i+1)) && i<phn; i++) {
                    u8*p = ph+phes*i;
                    if (*(u32*) p == 3) {
                        u64 off = PH_OFF(p), sz = PH_FILESZ(p);
                        if (sz>0 && sz<sizeof interp) {
                            long rn = pread_(fd, interp, (long) sz, off);
                            if (rn>0) {
                                interp[rn] = 0;
                                have = 1;
                            }
                        }
                        break;
                    }
                }
                if (have && pn >= (long)(phes*phn) && eff_proot[0] && !g_qemu[0] && !proot_list_match(eff_skip, gp, h)) {
                    is_go = is_go_elf((int) fd, hd, ph, phes, phn);
                }
            }
            if (ph_heap) free(ph_heap);
        }
        sc(N_close, fd, 0, 0, 0, 0, 0);
        if (from_user_id && have && (strcmp(interp, "/system/bin/linker64") == 0 || strcmp(interp, "/system/bin/linker") == 0) && !proot_list_match(eff_force, gp, h)) {
            *op = h;
            *oa = av;
            *oe = mkenv(a, envp, 1, gp);
            return*oe ? 0 : (int) fail(ENOMEM);
        }
        proot_active = (eff_proot[0] && !g_qemu[0] && !proot_list_match(eff_skip, gp, h));
        if (!have && g_rl && !proot_active) {
            const char*bn = base_of(gp);
            if (strcmp(bn, "ldconfig") == 0 || strcmp(bn, "ldconfig.real") == 0) {
                char**nv = am(a, 2*sizeof (char*));
                if (!nv) return (int) fail(ENOMEM);
                nv[0] = "true";
                nv[1] = NULL;
                av = nv;
                argc = 1;
                gp = "/bin/true";
                continue;
            }
        }
        /* precedence SKIP > FORCE > RAWSYS: a matching dynamic program is not traced; it goes through the loader with
           the shim, which patches its svc sites in-process (svcpatch.h). Without svcpatch (svc_wanted is false: non-aarch64,
           PRX_SVCPATCH=0) a RAWSYS program falls back to the full proot trace, like FORCE. Static targets are unchanged. */
        int svp = svc_wanted(eff_skip, eff_force, eff_rawsys, eff_svc, have, gp, h);
        if (proot_active && (!have || (!svp && (is_go || proot_list_match(eff_force, gp, h) || proot_list_match(eff_rawsys, gp, h))))) {
            exec_cred_prepare(h);
            const char*guest_ldlp = extract_guest_ldlp(a, envp);
            /* only static targets escape: a dynamic one is here because it is forced or Go, and stays traced */
            struct esc ex;
            int esc = !have && eff_escape(envp) && esc_resolve(a, &ex);
            char**pv = build_proot_argv(a, eff_proot, gp, av, argc, guest_ldlp, cwd_override, esc);
            if (!pv) return (int) fail(ENOMEM);
            *op = eff_proot;
            *oa = pv;
            *oe = mkenv_proot(a, envp, esc ? &ex : NULL);
            return*oe ? 0 : (int) fail(ENOMEM);
        }
        if (!have) {
            if (g_qemu[0]) {
                char**qv = am(a, (size_t)(argc+8)*sizeof (char*));
                if (!qv) return (int) fail(ENOMEM);
                int qk = 0;
                qv[qk++] = (char*) g_qemu;
                qv[qk++] = "-0";
                qv[qk++] = av[0];
                qv[qk++] = (char*) h;
                for (int j = 1; j<argc; j++) qv[qk++] = av[j];
                qv[qk] = NULL;
                *op = g_qemu;
                *oa = qv;
            } else {
                *op = h;
                *oa = av;
            }
            exec_cred_prepare(h);
            *oe = mkenv(a, envp, 0, gp);
            return*oe ? 0 : (int) fail(ENOMEM);
        }
        char*lb = am(a, PM);
        const char*lh;
        if (!lb) return (int) fail(ENOMEM);
        if (tr(AT_FDCWD, interp, lb, 1, &lh)<0) return-1;
        if (from_user_id && SC3(N_faccessat, AT_FDCWD, lh, 0) != 0) {
            *op = h;
            *oa = av;
            *oe = mkenv(a, envp, 1, gp);
            return*oe ? 0 : (int) fail(ENOMEM);
        }
        char**nv = am(a, (size_t)(argc+8)*sizeof (char*));
        if (!nv) return (int) fail(ENOMEM);
        int k = 0;
        if (g_loader[0]) lh = g_loader;
        if (g_qemu[0]) nv[k++] = (char*) g_qemu;
        nv[k++] = (char*) lh;
        nv[k++] = "--library-path";
        nv[k++] = (char*) build_libpath(a, rpbuf);
        if (!g_noargv0) {
            nv[k++] = "--argv0";
            nv[k++] = av[0];
        }
        nv[k++] = (char*) h;
        for (int j = 1; j<argc; j++) nv[k++] = av[j];
        nv[k] = NULL;
        *op = g_qemu[0] ? g_qemu : lh;
        *oa = nv;
        exec_cred_prepare(h);
        *oe = mkenv(a, envp, 0, gp);
        return*oe ? 0 : (int) fail(ENOMEM);
    }
    return (int) fail(ELOOP);
}
static int do_execve(const char*path, char*const argv[], char*const envp[]) {
    struct ar a;
    a.n = 0;
    const char*p;
    char**av, **ev;
    if (prep_exec(&a, path, argv, envp, &p, &av, &ev, NULL)<0) {
        afree(&a);
        return-1;
    }
    long r = SC3(N_execve, p, av, ev);
    afree(&a);
    return (int) ret(r);
}
EXP int execve(const char*p, char*const a[], char*const e[]) {
    return do_execve(p, a, e);
}
static int exec_hostpath(const char*hp, char*const argv[], char*const envp[]) {
    char rb[PM];
    const char*g = hp;
    if (hasroot(hp)) {
        g = hp+g_rl;
        if (!*g) g = "/";
    } else {
        const char*r = rev_bind(hp, rb);
        if (r) g = r;
    }
    return do_execve(g, argv, envp);
}
/* AT_SYMLINK_NOFOLLOW: is the final component of this host path a symlink (not followed) */
static int path_is_symlink(const char*hp) {
    char st[256];
    if (SC4(N_newfstatat, AT_FDCWD, hp, st, AT_SYMLINK_NOFOLLOW) != 0) return 0;
    return ((*(const u32*)(st+MODE_OFF)) & 0170000) == 0120000;
}
static int guest_is_symlink(const char*gp) {
    char hb[PM];
    const char*h;
    if (tr(AT_FDCWD, gp, hb, 0, &h)<0) return 0;
    return path_is_symlink(h);
}
/* execveat(AT_EMPTY_PATH) / fexecve() on an fd with no usable host path (memfd_create, deleted file).
   A guest dynamic ELF runs through its guest loader on /proc/self/fd/<fd>; anything else (static,
   non-ELF, host binary) is handed unchanged to the kernel's execveat(2) on the fd. */
static int exec_fd(int dirfd, char*const argv[], char*const envp[], int flags) {
    struct ar a;
    a.n = 0;
    u8 hd[64], ph[4096];
    char interp[256], rpbuf[1024], lb[PM];
    const char*lh = NULL;
    rpbuf[0] = 0;
    int argc = 0;
    while (argv && argv[argc]) argc++;
    if (g_rl && !g_qemu[0] && pread_(dirfd, hd, sizeof hd, 0) == (long) sizeof hd &&
        hd[0] == 0x7f && hd[1] == 'E' && hd[2] == 'L' && hd[3] == 'F' && hd[4] == ELF_CLASS) {
        u64 phoff = EH_PHOFF(hd);
        unsigned phes = EH_PHES(hd), phn = EH_PHN(hd);
        if (phes >= ELF_PHMIN && phes <= 64 && phn && phn <= 64 && (size_t) phes*phn <= sizeof ph &&
            pread_(dirfd, ph, (long)(phes*phn), phoff) == (long)(phes*phn)) {
            int have = 0;
            for (unsigned i = 0; i<phn; i++) {
                const u8*p = ph+phes*i;
                if (*(const u32*) p != 3) continue;
                u64 off = PH_OFF(p), sz = PH_FILESZ(p);
                if (sz>0 && sz<sizeof interp && pread_(dirfd, interp, (long) sz, off) == (long) sz) {
                    interp[sz] = 0;
                    have = 1;
                }
                break;
            }
            if (have && tr(AT_FDCWD, interp, lb, 1, &lh) == 0 && SC3(N_faccessat, AT_FDCWD, lh, X_OK) == 0) {
                elf_runpath(dirfd, ph, phes, phn, rpbuf, sizeof rpbuf);
                if (g_loader[0]) lh = g_loader;
                char**nv = am(&a, (size_t)(argc+8)*sizeof (char*));
                char*fp = am(&a, 32);
                if (!nv || !fp) {
                    afree(&a);
                    return (int) fail(ENOMEM);
                }
                fdpath(fp, dirfd);
                /* ld.so reopens /proc/self/fd/<fd>; Android SELinux denies that for a memfd.
                   Probe first so the caller gets an error instead of ld.so dying after execve */
                long pr = SC4(N_openat, AT_FDCWD, fp, O_RDONLY|O_CLOEXEC, 0);
                if (pr<0) goto raw;
                sc(N_close, pr, 0, 0, 0, 0, 0);
                int k = 0;
                nv[k++] = (char*) lh;
                nv[k++] = "--library-path";
                nv[k++] = (char*) build_libpath(&a, rpbuf);
                if (!g_noargv0) {
                    nv[k++] = "--argv0";
                    nv[k++] = argc ? argv[0] : fp;
                }
                nv[k++] = fp;
                for (int j = 1; j<argc; j++) nv[k++] = argv[j];
                nv[k] = NULL;
                char**ev = mkenv(&a, envp, 0, NULL);
                if (!ev) {
                    afree(&a);
                    return (int) fail(ENOMEM);
                }
                /* ld.so opens /proc/self/fd/<fd> after execve(): the fd must not be close-on-exec */
                long fl = SC3(N_fcntl, dirfd, 1, 0);
                SC3(N_fcntl, dirfd, 2, 0);
                long r = SC3(N_execve, lh, nv, ev);
                if (fl >= 0) SC3(N_fcntl, dirfd, 2, fl);
                afree(&a);
                return (int) ret(r);
            }
        }
    }
    /* static, non-ELF or host binary: the kernel runs the fd itself with the native environment */
raw:;
    char**ev = mkenv(&a, envp, 1, NULL);
    if (!ev) {
        afree(&a);
        return (int) fail(ENOMEM);
    }
    long r = SC5(N_execveat, dirfd, "", argv, ev, flags);
    afree(&a);
    return (int) ret(r);
}
EXP int execveat(int dirfd, const char*pathname, char*const argv[], char*const envp[], int flags) {
    char abs_path[PM];
    char fd_path[32];
    int empty = (flags&AT_EMPTY_PATH) && (!pathname || !*pathname);
    int nofollow = (flags&AT_SYMLINK_NOFOLLOW) != 0;
    if (!empty && !pathname) return (int) fail(EFAULT);
    if (!empty && pathname[0] == '/') {
        if (nofollow && guest_is_symlink(pathname)) return (int) fail(ELOOP);
        return do_execve(pathname, argv, envp);
    }
    if (!empty && dirfd == AT_FDCWD) {
        if (nofollow && guest_is_symlink(pathname)) return (int) fail(ELOOP);
        return do_execve(pathname, argv, envp);
    }
    if (dirfd<0) return (int) fail(EBADF);
    fdpath(fd_path, dirfd);
    long n = sc(N_readlinkat, AT_FDCWD, (long) fd_path, (long) abs_path, PM-1, 0, 0);
    if (n<0) return (int) fail((int)-n);
    if (n>0) {
        abs_path[n] = 0;
        if (empty) {
            /* readlink of a memfd / deleted file is "/memfd:x (deleted)" or a path that is gone */
            int special = (n>=7 && memcmp(abs_path, "/memfd:", 7) == 0) ||
                          (n>=10 && memcmp(abs_path+n-10, " (deleted)", 10) == 0) ||
                          SC3(N_faccessat, AT_FDCWD, abs_path, 0) != 0;
            if (special) return exec_fd(dirfd, argv, envp, flags);
            return exec_hostpath(abs_path, argv, envp);
        }
        abs_path[n] = '/';
        size_t len = strlen(pathname);
        if ((size_t) n+1+len<PM) {
            memcpy(abs_path+n+1, pathname, len+1);
            if (nofollow && path_is_symlink(abs_path)) return (int) fail(ELOOP);
            return exec_hostpath(abs_path, argv, envp);
        }
        return (int) fail(ENAMETOOLONG);
    }
    return (int) fail(ENOENT);
}
EXP int fexecve(int fd, char*const argv[], char*const envp[]) {
    return execveat(fd, "", argv, envp, AT_EMPTY_PATH);
}
EXP int execv(const char*p, char*const a[]) {
    return do_execve(p, a, environ);
}
static int search_exec(const char*file, char*const argv[], char*const envp[]) {
    if (!file || !*file) return (int) fail(ENOENT);
    size_t fl = strlen(file);
    for (size_t i = 0; i<fl; i++) if (file[i] == '/') goto direct;
    {
        const char*path = getenv("PATH");
        if (!path) path = "/usr/local/bin:/usr/bin:/bin";
        int eacces = 0;
        while (1) {
            const char*q = path;
            while (*q && *q != ':') q++;
            size_t dl = (size_t)(q-path);
            if (dl+fl+2<PM) {
                char c[PM];
                if (dl) {
                    memcpy(c, path, dl);
                    c[dl++] = '/';
                }
                memcpy(c+dl, file, fl+1);
                do_execve(c, argv, envp);
                int e = geterr();
                if (e == ENOEXEC) {
                    int n = 0;
                    while (argv && argv[n]) n++;
                    char*nv[n+3];
                    nv[0] = "sh";
                    nv[1] = c;
                    for (int j = 1; j<n; j++) nv[j+1] = argv[j];
                    nv[n>0 ? n+1 : 2] = NULL;
                    do_execve("/bin/sh", nv, envp);
                    return-1;
                }
                if (e == EACCES) eacces = 1;
                else if (e != ENOENT && e != ENOTDIR && e != ESTALE) return-1;
            }
            if (!*q) break;
            path = q+1;
        }
        return (int) fail(eacces ? EACCES : ENOENT);
    }
    direct : do_execve(file, argv, envp);
    if (geterr() == ENOEXEC) {
        int n = 0;
        while (argv && argv[n]) n++;
        char*nv[n+3];
        nv[0] = "sh";
        nv[1] = (char*) file;
        for (int j = 1; j<n; j++) nv[j+1] = argv[j];
        nv[n>0 ? n+1 : 2] = NULL;
        do_execve("/bin/sh", nv, envp);
    }
    return-1;
}
EXP int execvp(const char*f, char*const a[]) {
    return search_exec(f, a, environ);
}
EXP int execvpe(const char*f, char*const a[], char*const e[]) {
    return search_exec(f, a, e);
}
static char**collect(const char*first, __builtin_va_list*app, int*n) {
    int c = 0;
    __builtin_va_list cp;
    __builtin_va_copy(cp, *app);
    if (first) {
        c = 1;
        while (__builtin_va_arg(cp, char*)) c++;
    }
    __builtin_va_end(cp);
    char**v = malloc((size_t)(c+1)*sizeof (char*));
    if (!v) return NULL;
    int i = 0;
    if (first) {
        v[i++] = (char*) first;
        while (i<c) v[i++] = __builtin_va_arg(*app, char*);
        (void) __builtin_va_arg(*app, char*);
    }
    v[i] = NULL;
    *n = i;
    return v;
}
EXP int execl(const char*path, const char*a0, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, a0);
    int n;
    char**v = collect(a0, &ap, &n);
    __builtin_va_end(ap);
    if (!v) return (int) fail(ENOMEM);
    int r = do_execve(path, v, environ);
    free(v);
    return r;
}
EXP int execlp(const char*file, const char*a0, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, a0);
    int n;
    char**v = collect(a0, &ap, &n);
    __builtin_va_end(ap);
    if (!v) return (int) fail(ENOMEM);
    int r = search_exec(file, v, environ);
    free(v);
    return r;
}
EXP int execle(const char*path, const char*a0, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, a0);
    int n;
    char**v = collect(a0, &ap, &n);
    char**envp = __builtin_va_arg(ap, char**);
    __builtin_va_end(ap);
    if (!v) return (int) fail(ENOMEM);
    int r = do_execve(path, v, envp);
    free(v);
    return r;
}
#define MAX_SPAWN_FA 32
struct prx_spawn_fa {
    const void*fa;
    char cwd[PM];
};
static struct prx_spawn_fa g_sfa[MAX_SPAWN_FA];
static volatile int g_sfa_lk;
static void sfa_lk(void) {
#if defined(__aarch64__)
    unsigned int tmp, res;
    __asm__ volatile(
        "1: ldaxr %w0, [%2]\n"
        "   cbnz  %w0, 1b\n"
        "   mov   %w0, #1\n"
        "   stxr  %w1, %w0, [%2]\n"
        "   cbnz  %w1, 1b\n"
        : "=&r"(tmp), "=&r"(res) : "r"(&g_sfa_lk) : "memory");
#else
    while (__atomic_exchange_n(&g_sfa_lk, 1, __ATOMIC_ACQUIRE)) {}
#endif
}
static void sfa_unlk(void) {
    __atomic_store_n(&g_sfa_lk, 0, __ATOMIC_RELEASE);
}
static void sfa_clear(const void*fa) {
    if (!fa) return;
    sfa_lk();
    for (int i = 0; i<MAX_SPAWN_FA; i++) {
        if (g_sfa[i].fa == fa) g_sfa[i].fa = NULL;
    }
    sfa_unlk();
}
static void sfa_set(const void*fa, const char*gcwd) {
    if (!fa || !gcwd || !gcwd[0]) return;
    size_t l = strlen(gcwd);
    if (l >= PM) return;
    sfa_lk();
    int free_i = -1;
    for (int i = 0; i<MAX_SPAWN_FA; i++) {
        if (g_sfa[i].fa == fa) {
            memcpy(g_sfa[i].cwd, gcwd, l+1);
            sfa_unlk();
            return;
        }
        if (!g_sfa[i].fa && free_i<0) free_i = i;
    }
    if (free_i >= 0) {
        g_sfa[free_i].fa = fa;
        memcpy(g_sfa[free_i].cwd, gcwd, l+1);
    }
    sfa_unlk();
}
static int sfa_get(const void*fa, char*out, size_t cap) {
    if (!fa) return 0;
    sfa_lk();
    for (int i = 0; i<MAX_SPAWN_FA; i++) {
        if (g_sfa[i].fa == fa) {
            size_t l = strlen(g_sfa[i].cwd);
            if (l<cap) {
                memcpy(out, g_sfa[i].cwd, l+1);
                sfa_unlk();
                return 1;
            }
        }
    }
    sfa_unlk();
    return 0;
}
static const char*host_to_guest_dir(const char*h, char*rbuf) {
    if (!h || !h[0]) return NULL;
    if (hasroot(h)) {
        const char*g = h+g_rl;
        return *g ? g : "/";
    }
    const char*rb = rev_bind(h, rbuf);
    if (rb) return rb;
    return h;
}
EXP int posix_spawn_file_actions_init(void*fa) {
    static int (*real)(void*);
    sfa_clear(fa);
    if (!real) real = nextsym("posix_spawn_file_actions_init");
    return real ? real(fa) : ENOSYS;
}
EXP int posix_spawn_file_actions_destroy(void*fa) {
    static int (*real)(void*);
    sfa_clear(fa);
    if (!real) real = nextsym("posix_spawn_file_actions_destroy");
    return real ? real(fa) : ENOSYS;
}
/* relative path under the guest dir a previous file action left as cwd -> guest path (tr() canonicalises) */
static int sfa_join(char*out, size_t cap, const char*dir, const char*rel) {
    size_t dl = strlen(dir), rl = strlen(rel);
    size_t slash = (dl && dir[dl-1] != '/') ? 1 : 0;
    if (dl+slash+rl >= cap) return -1;
    memcpy(out, dir, dl);
    if (slash) out[dl] = '/';
    memcpy(out+dl+slash, rel, rl+1);
    return 0;
}
EXP int posix_spawn_file_actions_addchdir_np(void*fa, const char*path) {
    static int (*real)(void*, const char*);
    if (!real) real = nextsym("posix_spawn_file_actions_addchdir_np");
    if (!real) return ENOSYS;
    if (path && g_rl) {
        char hb[PM], rbuf[PM], cur[PM], joined[PM];
        const char*h, *p = path;
        if (path[0] != '/' && sfa_get(fa, cur, sizeof cur)) {
            if (sfa_join(joined, sizeof joined, cur, path)<0) return ENAMETOOLONG;
            p = joined;
        }
        if (tr(AT_FDCWD, p, hb, 1, &h)<0) return geterr();
        const char*gcwd = host_to_guest_dir(h, rbuf);
        if (gcwd) sfa_set(fa, gcwd);
        return real(fa, h);
    }
    return real(fa, path);
}
EXP int posix_spawn_file_actions_addfchdir_np(void*fa, int fd) {
    static int (*real)(void*, int);
    if (!real) real = nextsym("posix_spawn_file_actions_addfchdir_np");
    if (!real) return ENOSYS;
    int r = real(fa, fd);
    if (r == 0 && g_rl && fd >= 0) {
        char fp[32], hp[PM], rbuf[PM];
        fdpath(fp, fd);
        long n = sc(N_readlinkat, AT_FDCWD, (long) fp, (long) hp, PM-1, 0, 0);
        if (n>0) {
            hp[n] = 0;
            const char*gcwd = host_to_guest_dir(hp, rbuf);
            if (gcwd) sfa_set(fa, gcwd);
        }
    }
    return r;
}
EXP int posix_spawn_file_actions_addopen(void*fa, int fd, const char*path, int oflag, int mode) {
    static int (*real)(void*, int, const char*, int, int);
    if (!real) real = nextsym("posix_spawn_file_actions_addopen");
    if (!real) return ENOSYS;
    if (path && g_rl) {
        char cur[PM], joined[PM], hb[PM];
        const char*h, *p = path;
        if (path[0] != '/' && sfa_get(fa, cur, sizeof cur)) {
            if (sfa_join(joined, sizeof joined, cur, path)<0) return ENAMETOOLONG;
            p = joined;
        }
        int fol = !((oflag&O_NOFOLLOW) || ((oflag&(O_CREAT|O_EXCL)) == (O_CREAT|O_EXCL)));
        if (tr(AT_FDCWD, p, hb, fol, &h)<0) return geterr();
        return real(fa, fd, h, oflag, mode);
    }
    return real(fa, fd, path, oflag, mode);
}
typedef int(*spawn_fn)(int*, const char*, const void*, const void*, char*const[], char*const[]);
static int do_spawn(int*pid, const char*path, const void*fa, const void*attr, char*const argv[], char*const envp[]) {
    static spawn_fn real;
    struct ar a;
    a.n = 0;
    const char*p;
    char**av, **ev;
    char scwd[PM];
    int has_scwd = sfa_get(fa, scwd, sizeof scwd);
    if (!real) real = (spawn_fn) nextsym("posix_spawn");
    if (prep_exec(&a, path, argv, envp, &p, &av, &ev, has_scwd ? scwd : NULL)<0) {
        int e = geterr();
        afree(&a);
        return e;
    }
    int r = real(pid, p, fa, attr, av, ev);
    afree(&a);
    return r;
}
EXP int posix_spawn(int*pid, const char*p, const void*fa, const void*at, char*const a[], char*const e[]) {
    return do_spawn(pid, p, fa, at, a, e);
}
EXP int posix_spawnp(int*pid, const char*file, const void*fa, const void*at, char*const a[], char*const e[]) {
    size_t fl = strlen(file);
    for (size_t i = 0; i<fl; i++) if (file[i] == '/') return do_spawn(pid, file, fa, at, a, e);
    const char*path = getenv("PATH");
    if (!path) path = "/usr/local/bin:/usr/bin:/bin";
    int eacces = 0;
    for (;; ) {
        const char*q = path;
        while (*q && *q != ':') q++;
        size_t dl = (size_t)(q-path);
        if (dl+fl+2<PM) {
            char c[PM];
            if (dl) {
                memcpy(c, path, dl);
                c[dl++] = '/';
            }
            memcpy(c+dl, file, fl+1);
            char b[PM];
            const char*h;
            if (tr(AT_FDCWD, c, b, 1, &h) == 0) {
                long r = SC3(N_faccessat, AT_FDCWD, h, 1);
                if (r == 0) {
                    /* a directory on PATH is not executable: keep searching, report EACCES if nothing else */
                    char st[256];
                    if (SC4(N_newfstatat, AT_FDCWD, h, st, 0) == 0 && ((*(const u32*)(st+MODE_OFF)) & 0170000) == 0040000) {
                        eacces = 1;
                    } else {
                        return do_spawn(pid, c, fa, at, a, e);
                    }
                } else if (r == -EACCES) {
                    eacces = 1;
                }
            }
        }
        if (!*q) break;
        path = q+1;
    }
    return eacces ? EACCES : ENOENT;
}
EXP int system(const char*cmd) {
    if (!cmd) return 1;
    char*av[4] = {"sh", "-c", (char*) cmd, NULL};
    int pid;
    void*oi = signal(2, (void*) 1), *oq = signal(3, (void*) 1);
    char sat[512]__attribute__((aligned(16)));
    char sss[128]__attribute__((aligned(16)));
    posix_spawnattr_init(sat);
    sigemptyset(sss);
    sigaddset(sss, 2);
    sigaddset(sss, 3);
    posix_spawnattr_setsigdefault(sat, sss);
    posix_spawnattr_setflags(sat, 0x04);
    int r = do_spawn(&pid, "/bin/sh", NULL, sat, av, environ);
    posix_spawnattr_destroy(sat);
    int st = -1;
    if (r == 0) {
        while (waitpid(pid, &st, 0)<0 && geterr() == EINTR);
    } else {
        st = 127<<8;
    }
    signal(2, oi);
    signal(3, oq);
    return st;
}
static struct {
    void*f;
    int pid;
} g_po[64];
EXP void*popen(const char*cmd, const char*mode) {
    int rd = (mode && mode[0] == 'r');
    int fds[2];
    if (!mode || (mode[0] != 'r' && mode[0] != 'w')) {
        fail(EINVAL);
        return NULL;
    }
    if (pipe2(fds, O_CLOEXEC)<0) return NULL;
    char fa[512]__attribute__((aligned(16)));
    posix_spawn_file_actions_init(fa);
    if (rd) posix_spawn_file_actions_adddup2(fa, fds[1], 1);
    else posix_spawn_file_actions_adddup2(fa, fds[0], 0);
    char*av[4] = {"sh", "-c", (char*) cmd, NULL};
    int pid;
    int r = do_spawn(&pid, "/bin/sh", fa, NULL, av, environ);
    posix_spawn_file_actions_destroy(fa);
    int mine = rd ? fds[0] : fds[1], theirs = rd ? fds[1] : fds[0];
    sc(N_close, theirs, 0, 0, 0, 0, 0);
    if (r) {
        sc(N_close, mine, 0, 0, 0, 0, 0);
        fail(r);
        return NULL;
    }
    void*f = fdopen(mine, rd ? "r" : "w");
    if (!f) {
        sc(N_close, mine, 0, 0, 0, 0, 0);
        return NULL;
    }
    for (int i = 0; i<64; i++) {
        if (!g_po[i].f) {
            g_po[i].f = f;
            g_po[i].pid = pid;
            break;
        }
    }
    return f;
}
EXP int pclose(void*f) {
    for (int i = 0; i<64; i++) {
        if (g_po[i].f == f) {
            int pid = g_po[i].pid, st = -1;
            g_po[i].f = NULL;
            fclose(f);
            while (waitpid(pid, &st, 0)<0 && geterr() == EINTR);
            return st;
        }
    }
    static int(*real)(void*);
    if (!real) real = nextsym("pclose");
    return real(f);
}
/* svcpatch.h needs proot_list_match() and tr() from above; it is the last part of the exec module */
#include "svcpatch.h"
