/* exec.h - exec/spawn/system/popen with loader and env rewriting; prep_exec builds argv and env for the route of classify_exec() (route.h)
 * Part of the prx shim (unity build: included by src/prx.c, not a standalone header). */
/* length of the $ORIGIN or ${ORIGIN} token at the start of the RUNPATH entry [q, e) (it must end the entry or be
   followed by '/'); 0 when the entry does not start with one */
static size_t origin_tok(const char*q, const char*e) {
    size_t n = (size_t)(e-q);
    if (n>=7 && memcmp(q, "$ORIGIN", 7) == 0 && (n == 7 || q[7] == '/')) return 7;
    if (n>=9 && memcmp(q, "${ORIGIN}", 9) == 0 && (n == 9 || q[9] == '/')) return 9;
    return 0;
}
/* length of the directory part of the absolute host path host_exe ("/" for a file directly under the root);
   0 when host_exe is NULL or relative, i.e. there is no $ORIGIN to expand */
static size_t origin_dirlen(const char*host_exe) {
    if (!host_exe || host_exe[0] != '/') return 0;
    size_t k = 0;
    for (size_t i = 0; host_exe[i]; i++) if (host_exe[i] == '/') k = i;
    return k ? k : 1;
}
/* --library-path value for a program whose RUNPATH/RPATH is rp: absolute entries are translated to host paths,
   $ORIGIN entries become the directory of host_exe (the program's host path; NULL when not known), then the
   global library path. */
static const char*build_libpath(struct ar*a, const char*rp, const char*host_exe) {
    if (!rp || !rp[0] || !g_rl) return g_libpath;
    size_t gl = strlen(g_libpath), tot = gl+1, odl = origin_dirlen(host_exe);
    for (const char*q = rp; *q; ) {
        const char*e = q;
        while (*e && *e != ':') e++;
        size_t ot = 0;
        if (*q == '/') tot += g_rl+(size_t)(e-q)+1;
        else if (odl && (ot = origin_tok(q, e))) tot += odl+(size_t)(e-q)-ot+1;
        q = *e ? e+1 : e;
    }
    char*o = am(a, tot);
    if (!o) return g_libpath;
    size_t k = 0;
    for (const char*q = rp; *q; ) {
        const char*e = q;
        while (*e && *e != ':') e++;
        size_t ot = 0;
        if (*q == '/') {
            memcpy(o+k, g_root, g_rl);
            k += g_rl;
            memcpy(o+k, q, (size_t)(e-q));
            k += (size_t)(e-q);
            o[k++] = ':';
        } else if (odl && (ot = origin_tok(q, e))) {
            memcpy(o+k, host_exe, odl);
            k += odl;
            memcpy(o+k, q+ot, (size_t)(e-q)-ot);
            k += (size_t)(e-q)-ot;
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
static char**mkenv(struct ar*a, char*const envp[], int native, const char*cur_exe) {
    int n = 0;
    while (envp && envp[n]) n++;
    char**ne = am(a, (size_t)(n+64)*sizeof (char*));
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
            else if (!eff_svc_auto(envp)) ne[k++] = acat(a, "PRX_SVCPATCH=", "list");
            if (g_proot_flags[0]) ne[k++] = acat(a, "PRX_PROOT_FLAGS=", g_proot_flags);
        }
        if (SVC_OK && g_svc_dbg) ne[k++] = acat(a, "PRX_SVCPATCH_DEBUG=", g_svc_dbg >= 2 ? "2" : "1");
        /* Chromium settings travel with the environment; the default (on, no extra flags) is not written out */
        if (!eff_chromium_compat(envp)) ne[k++] = acat(a, "PRX_CHROMIUM_COMPAT=", "0");
        {
            const char*cf = eff_chromium_flags(envp);
            if (cf[0]) ne[k++] = acat(a, "PRX_CHROMIUM_FLAGS=", cf);
        }
        /* PRX_VIRT_DRM, PRX_VIRT_DRM_DRIVER and PRX_ALLOW_KILL_ALL: the effective values of this exec. The environment's
           value wins (is_ours strips it from the copy), else the shim's own. Written only when active. */
        {
            const char*vv = env_get(envp, "PRX_VIRT_DRM");
            if (vv ? vv[0] == '1' : g_virt_drm) {
                const char*dv = env_get(envp, "PRX_VIRT_DRM_DRIVER");
                ne[k++] = acat(a, "PRX_VIRT_DRM=", "1");
                ne[k++] = acat(a, "PRX_VIRT_DRM_DRIVER=", dv ? dv : g_virt_drm_drv);
            }
            const char*kv = env_get(envp, "PRX_ALLOW_KILL_ALL");
            if (kv ? kv[0] == '1' : g_kill_all) ne[k++] = acat(a, "PRX_ALLOW_KILL_ALL=", "1");
        }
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
/* ---- Chromium / Electron / CEF compatibility (PRX_CHROMIUM_COMPAT, PRX_CHROMIUM_FLAGS) ----
   The main binary is recognised by its layout: an ELF of at least 16 MiB next to resources.pak and icudtl.dat.
   Its own command line gets --no-sandbox (prx cannot give it the setuid chrome-sandbox or user namespaces) and the
   PRX_CHROMIUM_FLAGS tokens. Child processes (--type=...), version queries and helper binaries get nothing. */
#define CHR_MIN_BYTES (16L*1024*1024)
#define CHR_MAX_FLAGS 32
/* length of the switch name of a command-line argument: the part before '=' */
static size_t flag_name_len(const char*s) {
    size_t n = 0;
    while (s[n] && s[n] != '=') n++;
    return n;
}
/* do two arguments name the same switch (--use-angle=vulkan and --use-angle=swiftshader do) */
static int same_flag(const char*x, const char*y) {
    size_t n = flag_name_len(x);
    return n == flag_name_len(y) && memcmp(x, y, n) == 0;
}
/* arguments that make the program a child process or a query: no injection at all */
static int chr_no_inject_arg(const char*s) {
    if (strncmp(s, "--type=", 7) == 0) return 1;
    return strcmp(s, "--version") == 0 || strcmp(s, "-v") == 0 || strcmp(s, "-V") == 0 || strcmp(s, "--help") == 0 || strcmp(s, "-h") == 0 || strcmp(s, "--product-version") == 0;
}
/* the program's own command line already picks the GPU mode */
static int chr_gpu_override(const char*s) {
    return same_flag(s, "--disable-gpu") || same_flag(s, "--in-process-gpu") || same_flag(s, "--use-gl") || same_flag(s, "--use-angle");
}
/* a PRX_CHROMIUM_FLAGS token that is dropped when the command line overrides the GPU mode */
static int chr_gpu_flag(const char*s) {
    static const char*const names[] = {"--use-gl", "--use-angle", "--ignore-gpu-blocklist", "--enable-unsafe-swiftshader", "--disable-gpu"};
    for (size_t i = 0; i<sizeof names/sizeof names[0]; i++) if (same_flag(s, names[i])) return 1;
    return strcmp(s, "--enable-features=Vulkan") == 0;
}
/* is switch s already on the command line [1, end) or in the queue inj */
static int chr_dup(char*const*av, int end, const char*const*inj, int ni, const char*s) {
    for (int i = 1; i<end; i++) if (same_flag(av[i], s)) return 1;
    for (int i = 0; i<ni; i++) if (same_flag(inj[i], s)) return 1;
    return 0;
}
/* helper binaries that must never get the flags (the main program is then never confused with them) */
static int chr_helper_name(const char*bn) {
    static const char*const names[] = {"chrome-sandbox", "chrome_crashpad_handler", "chrome-management-service", "nacl_helper", "nacl_helper_bootstrap", "mksnapshot"};
    for (size_t i = 0; i<sizeof names/sizeof names[0]; i++) if (strcmp(bn, names[i]) == 0) return 1;
    return strncmp(bn, "xdg-", 4) == 0;
}
/* does dir/name exist (dl bytes of dir, without a trailing '/') */
static int chr_has_file(const char*dir, size_t dl, const char*name) {
    char p[PM];
    size_t nl = strlen(name);
    if (dl+1+nl >= sizeof p) return 0;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p+dl+1, name, nl+1);
    return SC3(N_faccessat, AT_FDCWD, p, 0) == 0;
}
/* is the host path h of an ELF of fsz bytes a Chromium/Electron/CEF main binary */
static int chr_main_binary(const char*h, long fsz) {
    if (fsz<CHR_MIN_BYTES || !h || h[0] != '/') return 0;
    const char*bn = base_of(h);
    if (chr_helper_name(bn)) return 0;
    size_t dl = (size_t)(bn-h)-1;
    if (!dl) dl = 1;
    return chr_has_file(h, dl, "resources.pak") && chr_has_file(h, dl, "icudtl.dat");
}
/* replaces the caller's argv (*pav, *pargc) with one carrying the flags: av[0], the flags, then the program's own arguments.
   Nothing changes when the program is not a main binary, the command line is a child or query, or no flag is
   left after the duplicate and GPU checks. */
static void maybe_inject_chromium_flags(struct ar*a, const char*h, long fsz, const char*flags, char***pav, int*pargc) {
    char**av = *pav;
    int argc = *pargc, end = 1, ni = 0, has_gpu = 0, has_nosb = 0;
    const char*inj[CHR_MAX_FLAGS+2];
    /* the argv checks first: they are pure string work, so a Chromium child (--type=...) returns with no syscall */
    while (end<argc && strcmp(av[end], "--") != 0) end++;
    for (int i = 1; i<end; i++) {
        if (chr_no_inject_arg(av[i])) return;
        if (same_flag(av[i], "--no-sandbox")) has_nosb = 1;
        if (chr_gpu_override(av[i])) has_gpu = 1;
    }
    if (!chr_main_binary(h, fsz)) return;
    if (!has_nosb) inj[ni++] = "--no-sandbox";
    if (flags && flags[0]) {
        const char*p = flags;
        int nt = 0;
        while (*p && nt<CHR_MAX_FLAGS) {
            while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
            if (!*p) break;
            const char*s = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') p++;
            nt++;
            if (s[0] != '-') continue;
            size_t tl = (size_t)(p-s);
            char*c = am(a, tl+1);
            if (!c) return;
            memcpy(c, s, tl);
            c[tl] = 0;
            if ((has_gpu && chr_gpu_flag(c)) || chr_dup(av, end, inj, ni, c)) continue;
            inj[ni++] = c;
        }
    }
    if (!ni) return;
    char**nv = am(a, (size_t)(argc+ni+8)*sizeof (char*));
    if (!nv) return;
    int k = 0;
    nv[k++] = av[0];
    for (int i = 0; i<ni; i++) nv[k++] = (char*) inj[i];
    for (int i = 1; i<argc; i++) nv[k++] = av[i];
    nv[k] = NULL;
    *pav = nv;
    *pargc = k;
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
        if (mkabs(AT_FDCWD, gp, gpath, 1) == 0) {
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
    /* canonical guest path of gp (symlinks resolved): PRX_SELF_EXE for the started program, so /proc/self/exe names
       the real file. argv[0] keeps the path as it was asked for. */
    char canon_gp[PM];
    for (int depth = 0; depth<6; depth++) {
        char*hb = am(a, PM);
        const char*h;
        int from_user_id = 0;
        if (!hb) return (int) fail(ENOMEM);
        if (tr_canon(AT_FDCWD, gp, hb, 1, &h, canon_gp)<0) return-1;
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
        /* file size for the Chromium probe (SEEK_END; the reads above left the offset anywhere, pread_ ignores it) */
        long fsz = eff_chromium_compat(envp) ? SC3(N_lseek, fd, 0, 2) : 0;
        sc(N_close, fd, 0, 0, 0, 0, 0);
        /* proot is on for this program: PRX_PROOT set, no QEMU, not in PRX_PROOT_SKIP (matched on the host path too) */
        int proot_active = (eff_proot[0] && !g_qemu[0] && !proot_list_match(eff_skip, gp, h));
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
        /* the route: classify_exec() decides it from the facts above; the switch below only builds argv and env */
        struct exec_in ein = {.gp = gp, .h = h, .interp = interp, .have = have, .is_go = is_go,
                              .from_user_id = from_user_id, .proot_active = proot_active, .escape = eff_escape(envp),
                              .svc_on = eff_svc, .force = eff_force, .skip = eff_skip, .rawsys = eff_rawsys};
        struct exec_out eout;
        struct esc ex;
        enum exec_route rt = classify_exec(a, &ein, &eout, &ex);
        if (eout.err) return eout.err<0 ? -1 : (int) fail(eout.err);
        switch (rt) {
        case EXEC_PROOT:
        case EXEC_PROOT_ESC: {
            exec_cred_prepare(h);
            const char*guest_ldlp = extract_guest_ldlp(a, envp);
            char**pv = build_proot_argv(a, eff_proot, gp, av, argc, guest_ldlp, cwd_override, rt == EXEC_PROOT_ESC);
            if (!pv) return (int) fail(ENOMEM);
            *op = eff_proot;
            *oa = pv;
            *oe = mkenv_proot(a, envp, rt == EXEC_PROOT_ESC ? &ex : NULL);
            return*oe ? 0 : (int) fail(ENOMEM);
        }
        case EXEC_HOST:
            if (have) {
                /* identity-bind program the host runs as is (Android linker, or a loader missing from the rootfs) */
                *op = h;
                *oa = av;
                *oe = mkenv(a, envp, 1, gp);
                return*oe ? 0 : (int) fail(ENOMEM);
            }
            /* static ELF on the host; a QEMU session wraps it */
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
            *oe = mkenv(a, envp, 0, canon_gp);
            return*oe ? 0 : (int) fail(ENOMEM);
        case EXEC_SHIM:
        case EXEC_SVCPATCH: {
            /* dynamic program: its loader runs it with the shim (the svcpatch child side is in svcpatch.h) */
            if (eff_chromium_compat(envp)) maybe_inject_chromium_flags(a, h, fsz, eff_chromium_flags(envp), &av, &argc);
            const char*lh = eout.lh;
            char**nv = am(a, (size_t)(argc+8)*sizeof (char*));
            if (!nv) return (int) fail(ENOMEM);
            int k = 0;
            if (g_loader[0]) lh = g_loader;
            if (g_qemu[0]) nv[k++] = (char*) g_qemu;
            nv[k++] = (char*) lh;
            nv[k++] = "--library-path";
            nv[k++] = (char*) build_libpath(a, rpbuf, h);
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
            *oe = mkenv(a, envp, 0, canon_gp);
            return*oe ? 0 : (int) fail(ENOMEM);
        }
        }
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
                nv[k++] = (char*) build_libpath(&a, rpbuf, NULL);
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
