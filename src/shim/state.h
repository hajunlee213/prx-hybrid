/* state.h - global shim state: rootfs, binds, virtual credentials
 * Part of the prx shim (unity build: included by src/prx.c, not a standalone header). */
static char g_root[PM];
static size_t g_rl;
static char g_shim[PM];
#define LPM 65536
static char g_libpath[LPM];
static char g_loader[PM];
static char g_qemu[PM];
static char g_proot[PM];
static char g_proot_tmp[PM];
static char g_proot_force[4096];
static char g_proot_skip[4096];
static char g_proot_flags[256];
/* PRX_RAWSYS: colon list of programs whose raw svc sites are patched in-process (svcpatch.h); when svcpatch
   is off or unavailable, a listed program goes to proot instead. PRX_SVCPATCH=0 sets g_svc_enabled to 0.
   PRX_SVCPATCH=list sets g_svc_auto to 0: only listed programs are patched, no automatic detection. */
static char g_rawsys[4096];
static int g_svc_enabled = 1;
static int g_svc_auto = 1;
/* 1 when the proot in use is Termux's (accepts the '!' no-dereference suffix on -b binds) */
static int g_proot_noderef;
/* 1 when the proot in use takes --prx-escape (dynamic programs started under it go back to the shim) */
static int g_proot_escape;
#define BENV 16384
static char g_bindenv[BENV];
static int g_noargv0;
/* comma-separated list of IPv4 and/or IPv6 literals */
static char g_dns[512] = "8.8.8.8,1.1.1.1";
static char g_self_exe[PM];
/* Chromium/Electron/CEF layer (exec.h): PRX_CHROMIUM_COMPAT=0 turns it off; PRX_CHROMIUM_FLAGS adds flags to it */
static int g_chromium_compat = 1;
static char g_chromium_flags[2048];
static char g_sess[128];
static int g_fake;
/* PRX_ALLOW_KILL_ALL=1: kill_guard.h lets every kill()/killpg() through (the behaviour before the guard) */
static int g_kill_all;
/* PRX_VIRT_DRM=1: virtual /dev/dri/renderD128 and fake sysfs (drm_virt.h). PRX_VIRT_DRM_DRIVER: driver name that
   DRM_IOCTL_VERSION reports (default kgsl). The buffer is 64 bytes, so an over-long name is rejected, not cut. The
   feature is aarch64 only (VDRM_OK); elsewhere the flag stays 0. */
#if defined(__aarch64__)
#define VDRM_OK 1
#else
#define VDRM_OK 0
#endif
static int g_virt_drm;
static char g_virt_drm_drv[64];
static int g_trace;
static u32 g_ruid, g_rgid;
/* virtual credentials for --no-root-id (host user, setuid/sudo emulation) */
static int g_user;
/* 1 when this process's HOME (read at init) is /root: the session keeps its home in /root, so /root is the
   user's own tree (own_is_root_host) rather than a system path. Other HOME values leave /root as root-owned. */
static int g_home_root;
static char g_vuser[64];
static char g_credbuf[4096];
#define CR_NA ((u32)-1)
enum { C_RU, C_EU, C_SU, C_FU, C_RG, C_EG, C_SG, C_FG };
static u32 g_cr[8];
#define NVG 256
static u32 g_vg[NVG];
static int g_nvg;
static u32 g_pcr[8];
static int g_pcr_ok;
#define VROOT() (g_fake || (g_user && g_cr[C_EU] == 0))
static void cred_init(void);
static int cr_collect(const char*user, u32 gid, u32*out, int max);
#define MAXB 64
#define BPM 1024
static char g_bind[MAXB][BPM];
static size_t g_bindlen[MAXB];
static char g_bhost[MAXB][BPM];
static size_t g_bhlen[MAXB];
static int g_bid[MAXB];
static int g_nb;
static int g_builtin_nb;
