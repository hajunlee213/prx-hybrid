/* route.h - which path an exec takes: list matching, svcpatch predicate, classify_exec() (the EXEC_* routes)
 * Part of the prx shim (unity build: included by src/prx.c, not a standalone header). */
/* esc_resolve() and struct esc are defined in proot.h, which is included after this file */
struct esc;
static int esc_resolve(struct ar*a, struct esc*ex);
/* The routes of one ELF, as prep_exec takes them. Each value is a row of the README "How it works" table:
     EXEC_SHIM       dynamic glibc ELF: patched loader + shim (default); PRX_PROOT_SKIP'd dynamic programs too.
                     An unlisted dynamic ELF stays here: the child decides whether to patch (svcpatch.h, auto)
     EXEC_SVCPATCH   dynamic ELF named in PRX_RAWSYS on aarch64: loader + shim, raw svc sites patched in the child
     EXEC_PROOT      fully traced by proot: PRX_RAWSYS without svcpatch, PRX_PROOT_FORCE, Go ELF, static ELF with upstream proot
     EXEC_PROOT_ESC  static ELF with proot-prx: proot with --prx-escape (its dynamic children return to the shim)
     EXEC_HOST       runs on the host as is: static ELF with no proot; dynamic ELF with the Android linker in an identity
                     bind. Also a dynamic ELF in an identity bind whose loader is not in the rootfs (not a README row)
   QEMU is not a route: g_qemu wraps the SHIM and the static HOST execs, as before. */
enum exec_route { EXEC_SHIM, EXEC_SVCPATCH, EXEC_PROOT, EXEC_PROOT_ESC, EXEC_HOST };
/* the facts classify_exec() routes on; prep_exec fills them from the ELF header and the environment */
struct exec_in {
    const char*gp;          /* guest path of the program */
    const char*h;           /* its host path (tr(gp)) */
    const char*interp;      /* PT_INTERP, valid when have */
    int have;               /* has a PT_INTERP */
    int is_go;              /* Go runtime (only probed when proot could take the program) */
    int from_user_id;       /* reached through an identity bind */
    int proot_active;       /* proot is on for this program: PRX_PROOT set, no QEMU, not in PRX_PROOT_SKIP */
    int escape;             /* eff_escape() */
    int svc_on;             /* eff_svc_on() */
    const char*force;       /* eff PRX_PROOT_FORCE */
    const char*skip;        /* eff PRX_PROOT_SKIP */
    const char*rawsys;      /* eff PRX_RAWSYS */
};
/* what classify_exec() returns besides the route: the loader path (tr(interp)) and a failure to report (-1: return -1,
   otherwise fail(err)) */
struct exec_out {
    const char*lh;
    int err;
};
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
/* PRX_SVCPATCH=list turns automatic detection off (the child then patches PRX_RAWSYS programs only); the environment's
   value wins, else the shim's */
static int eff_svc_auto(char*const envp[]) {
    const char*v = env_get(envp, "PRX_SVCPATCH");
    return v ? strcmp(v, "list") != 0 : g_svc_auto;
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
   through the loader with the shim and its raw svc sites patched. SKIP and FORCE win over RAWSYS. The parent uses
   it for the listed programs only; the child also patches unlisted ones it finds by scanning (auto). */
static int svc_wanted(const char*skip, const char*force, const char*rawsys, int svc_on, int have, const char*gp, const char*h) {
    return SVC_OK && have && !g_qemu[0] && svc_on && !proot_list_match(skip, gp, h) && !proot_list_match(force, gp, h) && proot_list_match(rawsys, gp, h);
}
/* Routing decision of prep_exec for the ELF described by ein. prep_exec has already run the ldconfig restart check
   and the ELF header probes; the checks here keep prep_exec's old order: Android linker, svcpatch predicate, proot
   (static targets escape, dynamic ones are forced or Go and stay traced), then the loader. Side effects only for the
   routes that need them: esc_resolve() for a static proot exec, and tr(interp) + faccessat for a dynamic loader exec. */
static enum exec_route classify_exec(struct ar*a, const struct exec_in*ein, struct exec_out*eout, struct esc*ex) {
    eout->lh = NULL;
    eout->err = 0;
    /* identity-bind program with the Android linker: the host runs it as is (PRX_PROOT_FORCE overrides this) */
    if (ein->from_user_id && ein->have && (strcmp(ein->interp, "/system/bin/linker64") == 0 || strcmp(ein->interp, "/system/bin/linker") == 0) && !proot_list_match(ein->force, ein->gp, ein->h)) return EXEC_HOST;
    /* precedence SKIP > FORCE > RAWSYS: a matching dynamic program is not traced; it goes through the loader with
       the shim, which patches its svc sites in-process (svcpatch.h). Without svcpatch (svc_wanted is false: non-aarch64,
       PRX_SVCPATCH=0) a RAWSYS program falls back to the full proot trace, like FORCE. Static targets are unchanged. */
    int svp = svc_wanted(ein->skip, ein->force, ein->rawsys, ein->svc_on, ein->have, ein->gp, ein->h);
    if (ein->proot_active && (!ein->have || (!svp && (ein->is_go || proot_list_match(ein->force, ein->gp, ein->h) || proot_list_match(ein->rawsys, ein->gp, ein->h))))) {
        /* only static targets escape: a dynamic one is here because it is forced or Go, and stays traced */
        if (!ein->have && ein->escape && esc_resolve(a, ex)) return EXEC_PROOT_ESC;
        return EXEC_PROOT;
    }
    if (!ein->have) return EXEC_HOST;
    char*lb = am(a, PM);
    const char*lh;
    if (!lb) {
        eout->err = ENOMEM;
        return EXEC_HOST;
    }
    if (tr(AT_FDCWD, ein->interp, lb, 1, &lh) < 0) {
        eout->err = -1;
        return EXEC_HOST;
    }
    eout->lh = lh;
    if (ein->from_user_id && SC3(N_faccessat, AT_FDCWD, lh, 0) != 0) return EXEC_HOST;
    return svp ? EXEC_SVCPATCH : EXEC_SHIM;
}
