/* proot.h - the proot fallback: escape targets, argv and env for proot (plain and --prx-escape)
 * Part of the prx shim (unity build: included by src/prx.c, not a standalone header). */
/* mkenv() is defined in exec.h, below this file */
static char**mkenv(struct ar*a, char*const envp[], int native, const char*cur_exe);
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
