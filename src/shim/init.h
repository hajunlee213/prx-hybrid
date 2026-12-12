/* init.h - bind parsing, constructor / early init
 * Part of the prx shim (unity build: included by src/prx.c, not a standalone header). */
static void addbind(const char*s, size_t n) {
    size_t eq = n, i;
    for (i = 0; i<n; i++) {
        if (s[i] == '=') {
            eq = i;
            break;
        }
    }
    size_t gn = eq, hs = eq<n ? eq+1 : 0, hn = eq<n ? n-eq-1 : n;
    const char*hp = eq<n ? s+hs : s;
    if (!gn || g_nb >= MAXB || gn >= sizeof (g_bind[0]) || hn >= sizeof (g_bhost[0]) || s[0] != '/' || hp[0] != '/') return;
    memcpy(g_bind[g_nb], s, gn);
    g_bind[g_nb][gn] = 0;
    while (gn>1 && g_bind[g_nb][gn-1] == '/') g_bind[g_nb][--gn] = 0;
    memcpy(g_bhost[g_nb], hp, hn);
    g_bhost[g_nb][hn] = 0;
    while (hn>1 && g_bhost[g_nb][hn-1] == '/') g_bhost[g_nb][--hn] = 0;
    g_bindlen[g_nb] = gn;
    g_bhlen[g_nb] = hn;
    g_bid[g_nb] = (gn == hn && !memcmp(g_bind[g_nb], g_bhost[g_nb], gn));
    g_nb++;
}
static int envmatch(const char*e, const char*k) {
    size_t n = strlen(k);
    return strncmp(e, k, n) == 0 && e[n] == '=';
}
static void copyval(char*dst, size_t cap, const char*src) {
    size_t n = strlen(src);
    if (n >= cap) n = cap-1;
    memcpy(dst, src, n);
    dst[n] = 0;
}
/* svcpatch.h: SVC_OK is the aarch64 build only; PRX_RAWSYS is the list of programs to patch in-process */
#if defined(__aarch64__)
#define SVC_OK 1
#else
#define SVC_OK 0
#endif
static int g_svc_dbg;
static void svc_setup(void);
static void prx_early(void);
static void kg_init(void);     /* kill_guard.h: resolves the libc entry points the kill hooks call */
/* PRX_VIRT_DRM_DRIVER: the driver name the guest's DRM_IOCTL_VERSION reports, [a-z0-9_] and 1 to 31 bytes */
static int vdrm_name_ok(const char*s) {
    size_t n = strlen(s);
    if (!n || n > 31) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return 0;
    }
    return 1;
}
static int g_inited;
static void prx_do_init(char**envp) {
    if (g_inited) return;
    g_inited = 1;
    g_proot[0] = 0;
    g_proot_tmp[0] = 0;
    g_proot_force[0] = 0;
    g_proot_skip[0] = 0;
    g_proot_flags[0] = 0;
    g_proot_noderef = 0;
    g_proot_escape = 0;
    g_rawsys[0] = 0;
    g_chromium_compat = 1;
    g_chromium_flags[0] = 0;
    g_svc_enabled = 1;
    g_svc_auto = 1;
    g_svc_dbg = 0;
    g_kill_all = 0;
    g_virt_drm = 0;
    g_virt_drm_drv[0] = 0;
    g_home_root = 0;
    for (char**e = envp; e && *e; e++) {
        const char*s = *e;
        if (envmatch(s, "HOME")) g_home_root = strcmp(s+5, "/root") == 0 || strcmp(s+5, "/root/") == 0;
        else if (envmatch(s, "PRX_ROOTFS")) copyval(g_root, PM, s+11);
        else if (envmatch(s, "PRX_SHIM")) copyval(g_shim, PM, s+9);
        else if (envmatch(s, "PRX_LOADER")) copyval(g_loader, PM, s+11);
        else if (envmatch(s, "PRX_QEMU")) copyval(g_qemu, PM, s+9);
        else if (envmatch(s, "PRX_LIBPATH")) copyval(g_libpath, LPM, s+12);
        else if (envmatch(s, "PRX_BIND")) copyval(g_bindenv, sizeof g_bindenv, s+9);
        else if (envmatch(s, "PRX_DNS")) copyval(g_dns, sizeof g_dns, s+8);
        else if (envmatch(s, "PRX_SELF_EXE")) copyval(g_self_exe, PM, s+13);
        else if (envmatch(s, "PRX_CHROMIUM_COMPAT")) g_chromium_compat = !(s[20] == '0' && s[21] == 0);
        else if (envmatch(s, "PRX_CHROMIUM_FLAGS")) copyval(g_chromium_flags, sizeof g_chromium_flags, s+19);
        else if (envmatch(s, "PRX_SESSION")) copyval(g_sess, sizeof g_sess, s+12);
        else if (envmatch(s, "PRX_ALLOW_KILL_ALL")) g_kill_all = (s[19] == '1');
        else if (envmatch(s, "PRX_VIRT_DRM")) g_virt_drm = (s[13] == '1');
        else if (envmatch(s, "PRX_VIRT_DRM_DRIVER")) copyval(g_virt_drm_drv, sizeof g_virt_drm_drv, s+20);
        else if (envmatch(s, "PRX_NO_ARGV0")) g_noargv0 = (s[13] == '1');
        else if (envmatch(s, "PRX_SECCOMP")) g_seccomp = (s[12] != '0');
        else if (envmatch(s, "PRX_TRACE")) g_trace = (s[10] == '1');
        else if (envmatch(s, "PRX_FAKEROOT")) g_fake = (s[13] == '1' && s[14] == 0);
        else if (envmatch(s, "PRX_VUSER")) copyval(g_vuser, sizeof g_vuser, s+10);
        else if (envmatch(s, "PRX_CRED")) copyval(g_credbuf, sizeof g_credbuf, s+9);
        else if (envmatch(s, "PRX_PROOT")) {
            const char*v = s+10;
            if (v[0] && !(v[0] == '0' && v[1] == 0)) copyval(g_proot, PM, v);
            else g_proot[0] = 0;
        }
        else if (envmatch(s, "PRX_PROOT_TMP")) copyval(g_proot_tmp, PM, s+14);
        else if (envmatch(s, "PRX_PROOT_FORCE")) copyval(g_proot_force, sizeof g_proot_force, s+16);
        else if (envmatch(s, "PRX_PROOT_SKIP")) copyval(g_proot_skip, sizeof g_proot_skip, s+15);
        else if (envmatch(s, "PRX_PROOT_FLAGS")) copyval(g_proot_flags, sizeof g_proot_flags, s+16);
        else if (envmatch(s, "PRX_PROOT_NODEREF")) g_proot_noderef = (s[18] == '1');
        else if (envmatch(s, "PRX_PROOT_ESCAPE")) g_proot_escape = (s[17] == '1');
        else if (envmatch(s, "PRX_RAWSYS")) copyval(g_rawsys, sizeof g_rawsys, s+11);
        else if (envmatch(s, "PRX_SVCPATCH")) {
            /* 0 = off; list = only PRX_RAWSYS programs; anything else = list + automatic detection */
            const char*v = s+13;
            g_svc_enabled = !(v[0] == '0' && v[1] == 0);
            g_svc_auto = strcmp(v, "list") != 0;
        }
        else if (envmatch(s, "PRX_SVCPATCH_DEBUG")) g_svc_dbg = (s[19] == '2') ? 2 : (s[19] == '1');
    }
    g_rl = strlen(g_root);
    while (g_rl>1 && g_root[g_rl-1] == '/') g_root[--g_rl] = 0;
    if (g_rl == 1) g_rl = 0;
    /* the fake tree lives in the rootfs, so PRX_VIRT_DRM needs one; the name defaults to kgsl (the Mesa kgsl backend
       is the one that brings up the Adreno pipe here; msm and freedreno's msm path fail MSM_GET_PARAM) */
    if (!g_rl || !VDRM_OK) g_virt_drm = 0;
    if (!vdrm_name_ok(g_virt_drm_drv)) copyval(g_virt_drm_drv, sizeof g_virt_drm_drv, "kgsl");
    g_nb = 0;
    addbind("/proc", 5);
    addbind("/sys", 4);
    addbind("/dev/urandom", 12);
    addbind("/dev/random", 11);
    addbind("/dev/zero", 9);
    addbind("/dev/null", 9);
    addbind("/dev/full", 9);
    addbind("/dev/pts", 8);
    addbind("/dev/ptmx", 9);
    addbind("/dev/fd", 7);
    addbind("/dev/stdin", 10);
    addbind("/dev/stdout", 11);
    addbind("/dev/stderr", 11);
    addbind("/dev/tty", 8);
    g_builtin_nb = g_nb;
    const char*p = g_bindenv;
    while (*p) {
        const char*q = p;
        while (*q && *q != ':') q++;
        addbind(p, (size_t)(q-p));
        p = *q ? q+1 : q;
    }
    seccomp_init();
    g_ruid = (u32) sc(N_getuid, 0, 0, 0, 0, 0, 0);
    g_rgid = (u32) sc(N_getgid, 0, 0, 0, 0, 0, 0);
    g_user = (!g_fake && g_vuser[0] && g_rl) ? 1 : 0;
    if (g_user) cred_init();
    /* before any signal can reach a hook: the kill hooks then never call dlsym (not async-signal-safe) */
    kg_init();
    svc_setup();
}
/* proot --prx-escape trampoline. The escape exec runs the loader on this ELF as
   LOADER --library-path LP TRAMP --prx-esc GUEST ARGV0 ARGS... with PRX_ESC_EXEC=1 and the
   restored environment. Init runs first, then the marker is dropped and GUEST goes through
   the normal exec path: static -> under proot again, dynamic -> native. */
static int do_execve(const char*path, char*const argv[], char*const envp[]);
static int esc_exec_set(char*const*envp) {
    for (char*const*e = envp; e && *e; e++) {
        if (envmatch(*e, "PRX_ESC_EXEC") && (*e)[13] == '1' && (*e)[14] == 0) return 1;
    }
    return 0;
}
/* the shim has no strerror import; these are the errnos an exec can end with */
static const char*errstr(int e) {
    switch (e) {
    case ENOENT: return "No such file or directory";
    case EACCES: return "Permission denied";
    case EPERM: return "Operation not permitted";
    case ENOEXEC: return "Exec format error";
    case ENOTDIR: return "Not a directory";
    case ELOOP: return "Too many levels of symbolic links";
    case ENAMETOOLONG: return "File name too long";
    case ENOMEM: return "Cannot allocate memory";
    case EIO: return "Input/output error";
    default: return "Unknown error";
    }
}
static void prx_escape_exec(char**argv) {
    char msg[PM+128];
    size_t n = 0, pl = strlen(argv[2]);
    for (int i = 0; environ[i]; i++) {
        if (envmatch(environ[i], "PRX_ESC_EXEC")) {
            for (int j = i; environ[j]; j++) environ[j] = environ[j+1];
            i--;
        }
    }
    do_execve(argv[2], argv+3, environ);
    int e = geterr();
    const char*m = errstr(e);
    if (pl > PM) pl = PM;
    memcpy(msg, "prx: ", 5);
    n = 5;
    memcpy(msg+n, argv[2], pl);
    n += pl;
    memcpy(msg+n, ": ", 2);
    n += 2;
    size_t ml = strlen(m);
    memcpy(msg+n, m, ml);
    n += ml;
    msg[n++] = '\n';
    sc(N_write, 2, (long) msg, (long) n, 0, 0, 0);
    sc(N_exit_group, e == ENOENT ? 127 : 126, 0, 0, 0, 0, 0);
}
__attribute__((constructor)) static void prx_init(int argc, char**argv, char**envp) {
    prx_do_init(envp);
    if (argc >= 4 && strcmp(argv[1], "--prx-esc") == 0 && esc_exec_set(envp)) prx_escape_exec(argv);
}
/* LD_PRELOAD constructors run after the constructors of the app's own libs
   (jemalloc, ...). Interposed entry points call this so the SIGSYS handler
   and path translation are active before those constructors do real work. */
static void prx_early(void) {
    if (!g_inited) prx_do_init(environ);
}
