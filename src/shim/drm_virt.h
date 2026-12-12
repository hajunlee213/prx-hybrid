/* drm_virt.h - virtual DRM render node and dma-heap dumb buffers (PRX_VIRT_DRM=1)
 * Part of the prx shim (unity build: included by src/prx.c, not a standalone header). Included before path.h:
 * tr_canon() calls vdrm_map(), so every path-taking call sees the fake tree.
 *
 * With PRX_VIRT_DRM=1 and a rootfs, a guest gets /dev/dri/renderD128. That node is an empty placeholder file in
 * the rootfs (g_root/dev/shm/.prx_vdrm_<driver>) which reports itself as character device 226:128 (stat, fstat,
 * statx). The sysfs entries libdrm reads (dev/char/226:128, devices/platform/prx-drm,
 * bus/platform/drivers/<driver>) live in the same tree. An fd is virtual when its (st_dev, st_ino) is the
 * placeholder's, so there is no fd table. ioctl() answers the DRM requests on such fds: the dumb-buffer and PRIME
 * calls are backed by /dev/dma_heap/system (memfd when that is not available). mmap() maps such a buffer at the
 * offset MODE_MAP_DUMB returned.
 *
 * aarch64 only. The other architectures get no-op stubs, and state.h keeps PRX_VIRT_DRM off there. Nothing here
 * calls malloc, stdio or the shim's own hooks: raw syscalls only, so the code is safe on any path. */
#if defined(__aarch64__)

#define ENOTTY 25
#define VDRM_SLOTS 256            /* buffers per process; handles are 1..VDRM_SLOTS, never 0 */
#define VDRM_F_DUPFD_CLOEXEC 1030 /* the literal fs_open.h uses for F_DUPFD_CLOEXEC */
#define VDRM_MFD_CLOEXEC 1
#define VDRM_MAP_SHARED 0x01
#define VDRM_MAP_PRIVATE 0x02
#define VDRM_MODE 020666          /* S_IFCHR | 0666 */
#define VDRM_MAJOR 226
#define VDRM_MINOR 128
#define VDRM_RDEV 57984           /* makedev(226, 128) */
#define VDRM_OFF_SIZE 48          /* struct stat st_size (aarch64) */
#define VDRM_S_IFMT 0170000
#define VDRM_S_IFREG 0100000
#define VDRM_S_IFCHR 0020000
#define VDRM_S_IFDIR 0040000
#define VDRM_S_IFIFO 0010000
#define VDRM_S_IFBLK 0060000
#define VDRM_S_IFSOCK 0140000
#define VDRM_SEEK_SET 0
#define VDRM_SEEK_CUR 1
#define VDRM_SEEK_END 2

/* uapi structs (drm.h, drm_mode.h, dma-heap.h). The aarch64 ABI: pointers are 8 bytes, __kernel_size_t is 8 bytes. */
struct vdrm_version { int major, minor, patch; u64 name_len; char*name; u64 date_len; char*date; u64 desc_len; char*desc; };
struct vdrm_cap { u64 capability, value; };
struct vdrm_create_dumb { u32 height, width, bpp, flags, handle, pitch; u64 size; };
struct vdrm_map_dumb { u32 handle, pad; u64 offset; };
struct vdrm_prime { u32 handle, flags; int fd; };
struct vdrm_heap_alloc { u64 len; u32 fd, fd_flags; u64 heap_flags; };

/* _IOC(dir, type, nr, size): dir 1 = write, 3 = read|write. The sizes come from the structs above. */
#define VDRM_IOC(dir, type, nr, sz) (((unsigned long)(dir) << 30) | ((unsigned long)(sz) << 16) | ((unsigned long)(type) << 8) | (unsigned long)(nr))
#define DRM_IOCTL_VERSION_            VDRM_IOC(3, 'd', 0x00, sizeof(struct vdrm_version))
#define DRM_IOCTL_GET_CAP_            VDRM_IOC(3, 'd', 0x0c, sizeof(struct vdrm_cap))
#define DRM_IOCTL_SET_CLIENT_CAP_     VDRM_IOC(1, 'd', 0x0d, sizeof(struct vdrm_cap))
#define DRM_IOCTL_GEM_CLOSE_          VDRM_IOC(1, 'd', 0x09, 2 * sizeof(u32))
#define DRM_IOCTL_PRIME_HANDLE_TO_FD_ VDRM_IOC(3, 'd', 0x2d, sizeof(struct vdrm_prime))
#define DRM_IOCTL_PRIME_FD_TO_HANDLE_ VDRM_IOC(3, 'd', 0x2e, sizeof(struct vdrm_prime))
#define DRM_IOCTL_MODE_CREATE_DUMB_   VDRM_IOC(3, 'd', 0xb2, sizeof(struct vdrm_create_dumb))
#define DRM_IOCTL_MODE_MAP_DUMB_      VDRM_IOC(3, 'd', 0xb3, sizeof(struct vdrm_map_dumb))
#define DRM_IOCTL_MODE_DESTROY_DUMB_  VDRM_IOC(3, 'd', 0xb4, sizeof(u32))
#define DMA_HEAP_IOCTL_ALLOC_         VDRM_IOC(3, 'H', 0x00, sizeof(struct vdrm_heap_alloc))

_Static_assert(sizeof(struct vdrm_version) == 64, "drm_version is 64 bytes");
_Static_assert(sizeof(struct vdrm_cap) == 16, "drm_get_cap is 16 bytes");
_Static_assert(sizeof(struct vdrm_create_dumb) == 32, "drm_mode_create_dumb is 32 bytes");
_Static_assert(sizeof(struct vdrm_map_dumb) == 16, "drm_mode_map_dumb is 16 bytes");
_Static_assert(sizeof(struct vdrm_prime) == 12, "drm_prime_handle is 12 bytes");
_Static_assert(sizeof(struct vdrm_heap_alloc) == 24, "dma_heap_allocation_data is 24 bytes");
_Static_assert(DRM_IOCTL_VERSION_ == 0xC0406400UL, "DRM_IOCTL_VERSION");
_Static_assert(DRM_IOCTL_GET_CAP_ == 0xC010640CUL, "DRM_IOCTL_GET_CAP");
_Static_assert(DRM_IOCTL_SET_CLIENT_CAP_ == 0x4010640DUL, "DRM_IOCTL_SET_CLIENT_CAP");
_Static_assert(DRM_IOCTL_GEM_CLOSE_ == 0x40086409UL, "DRM_IOCTL_GEM_CLOSE");
_Static_assert(DRM_IOCTL_PRIME_HANDLE_TO_FD_ == 0xC00C642DUL, "DRM_IOCTL_PRIME_HANDLE_TO_FD");
_Static_assert(DRM_IOCTL_PRIME_FD_TO_HANDLE_ == 0xC00C642EUL, "DRM_IOCTL_PRIME_FD_TO_HANDLE");
_Static_assert(DRM_IOCTL_MODE_CREATE_DUMB_ == 0xC02064B2UL, "DRM_IOCTL_MODE_CREATE_DUMB");
_Static_assert(DRM_IOCTL_MODE_MAP_DUMB_ == 0xC01064B3UL, "DRM_IOCTL_MODE_MAP_DUMB");
_Static_assert(DRM_IOCTL_MODE_DESTROY_DUMB_ == 0xC00464B4UL, "DRM_IOCTL_MODE_DESTROY_DUMB");
_Static_assert(DMA_HEAP_IOCTL_ALLOC_ == 0xC0184800UL, "DMA_HEAP_IOCTL_ALLOC");

/* per-process state. Static data starts zeroed, so every field below is valid in a new process (fork copies it). */
static int g_vdrm_state;            /* 0 untried, 1 ready, -1 failed */
static u64 g_vdrm_dev, g_vdrm_ino;  /* placeholder identity: st_dev, st_ino */
static u32 g_vdrm_lock;             /* owner pid, 0 = free; guards g_vbo and the build. See vdrm_lock() */
static int g_heapfd = -1;           /* /dev/dma_heap/system, opened by the first CREATE_DUMB */
static int g_vdrm_heap_failed;      /* the dma-heap open failed once: do not retry it (memfd from then on) */
static unsigned g_vdrm_next = 0;    /* next slot to try: freed handles are not reused at once (like the kernel IDR) */
/* refcnt counts the handles (CREATE_DUMB, PRIME_FD_TO_HANDLE) that name the slot; 0 = free slot.
   dev/ino identify the dma-buf, so importing a buffer this table already holds returns the same handle.
   size is the byte size (0 = unknown). */
struct vdrm_bo { int fd; u64 size; u64 dev; u64 ino; u32 refcnt; };
static struct vdrm_bo g_vbo[VDRM_SLOTS];

/* ---- byte helpers (no unaligned loads; struct copies go through memcpy) ---- */
/* Spinlock with load-exclusive/store-exclusive, owner = this pid. Not __atomic_exchange_n or __atomic_compare_exchange_n:
   with outline atomics those become libgcc helper calls (__aarch64_swp4_acq, __aarch64_cas4_acq), and the -nostdlib
   shim cannot resolve them. Plain loads and stores are fine.
   Fork: a child inherits the lock word. If the parent held the lock at fork time, the word holds the parent's pid, which
   is not this pid: no thread of this process can hold it, so the child takes it over. A word holding this pid means a
   sibling thread holds the lock, and we wait. */
static void vdrm_lock(void) {
    u32 me = (u32) sc(N_getpid, 0, 0, 0, 0, 0, 0);
    for (;;) {
        u32 old, st;
        __asm__ __volatile__(
            "1: ldaxr %w0, [%2]\n"
            "   cmp   %w0, %w3\n"
            "   b.eq  2f\n"
            "   stxr  %w1, %w3, [%2]\n"
            "   cbnz  %w1, 1b\n"
            "2: clrex\n"
            : "=&r"(old), "=&r"(st)
            : "r"(&g_vdrm_lock), "r"(me)
            : "memory", "cc");
        if (old != me) return;
        __asm__ __volatile__("yield");
    }
}
static void vdrm_unlock(void) {
    __atomic_store_n(&g_vdrm_lock, 0, __ATOMIC_RELEASE);
}
static void vdrm_say(const char*m) {
    if (g_trace) sc(N_write, 2, (long) m, (long) strlen(m), 0, 0, 0);
}
static u64 vdrm_rd64(const char*p) { u64 v; memcpy(&v, p, 8); return v; }
static u32 vdrm_rd32(const char*p) { u32 v; memcpy(&v, p, 4); return v; }
static void vdrm_wr64(char*p, u64 v) { memcpy(p, &v, 8); }
static void vdrm_wr32(char*p, u32 v) { memcpy(p, &v, 4); }
/* appends s to b (*n bytes used, cap bytes in all); 0 when it does not fit */
static int vdrm_put(char*b, size_t*n, size_t cap, const char*s) {
    size_t l = strlen(s);
    if (*n + l + 1 > cap) return 0;
    memcpy(b + *n, s, l + 1);
    *n += l;
    return 1;
}
static int vdrm_cat3(char*b, size_t cap, const char*a, const char*c, const char*d) {
    size_t n = 0;
    return vdrm_put(b, &n, cap, a) && vdrm_put(b, &n, cap, c) && vdrm_put(b, &n, cap, d);
}
static void vdrm_dec(char*o, u64 v) {
    char t[24];
    int k = 0;
    do {
        t[k++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    for (int i = 0; i < k; i++) o[i] = t[k - 1 - i];
    o[k] = 0;
}

/* ---- the fake tree: g_root/dev/shm/.prx_vdrm_<driver>/ (relative paths below) ---- */
static int vdrm_base(char*b, size_t*n) {
    *n = 0;
    if (!g_rl) return 0;
    memcpy(b, g_root, g_rl);
    *n = g_rl;
    b[g_rl] = 0;
    return vdrm_put(b, n, PM, "/dev/shm/.prx_vdrm_") && vdrm_put(b, n, PM, g_virt_drm_drv);
}
/* host path of a tree entry; rel "" is the tree itself */
static int vdrm_full(char*b, const char*rel) {
    size_t n;
    if (!vdrm_base(b, &n)) return 0;
    if (rel[0] && !vdrm_put(b, &n, PM, "/")) return 0;
    return vdrm_put(b, &n, PM, rel);
}
static int vdrm_mkd(const char*rel) {
    char p[PM];
    if (!vdrm_full(p, rel)) return 0;
    long r = SC3(N_mkdirat, AT_FDCWD, p, 0755);
    return r == 0 || r == -EEXIST;
}
static int vdrm_link(const char*target, const char*rel) {
    char p[PM];
    if (!vdrm_full(p, rel)) return 0;
    long r = SC3(N_symlinkat, target, AT_FDCWD, p);
    return r == 0 || r == -EEXIST;
}
/* regular file: written under a pid+tid suffixed name, then renamed over the final name, so a reader never sees a part.
   pid and tid are both in the name: two threads (or two processes) writing the same file never share a tmp name. */
static int vdrm_wfile(const char*rel, const char*body) {
    char p[PM], t[PM + 64], d[24], e[24];
    size_t n = 0, bl = strlen(body);
    if (!vdrm_full(p, rel)) return 0;
    vdrm_dec(d, (u64) sc(N_getpid, 0, 0, 0, 0, 0, 0));
    vdrm_dec(e, (u64) sc(N_gettid, 0, 0, 0, 0, 0, 0));
    if (!vdrm_put(t, &n, sizeof t, p) || !vdrm_put(t, &n, sizeof t, ".") || !vdrm_put(t, &n, sizeof t, d) || !vdrm_put(t, &n, sizeof t, ".") || !vdrm_put(t, &n, sizeof t, e) || !vdrm_put(t, &n, sizeof t, ".tmp")) return 0;
    long fd = SC4(N_openat, AT_FDCWD, t, O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    long w = sc(N_write, fd, (long) body, (long) bl, 0, 0, 0);
    sc(N_close, fd, 0, 0, 0, 0, 0);
    if (w != (long) bl || SC4(N_renameat, AT_FDCWD, t, AT_FDCWD, p) != 0) {
        SC3(N_unlinkat, AT_FDCWD, t, 0);
        return 0;
    }
    return 1;
}
/* the render node: an empty regular file; its identity is recorded for the stat patches and fd checks */
static int vdrm_placeholder(void) {
    char p[PM];
    u64 st[16];
    if (!vdrm_full(p, "dev/dri/renderD128")) return 0;
    long fd = SC4(N_openat, AT_FDCWD, p, O_CREAT | O_WRONLY | O_CLOEXEC, 0666);
    if (fd < 0) return 0;
    sc(N_close, fd, 0, 0, 0, 0, 0);
    if (SC4(N_newfstatat, AT_FDCWD, p, st, 0) != 0) return 0;
    g_vdrm_dev = st[0];
    g_vdrm_ino = st[1];
    return 1;
}
static int vdrm_build(void) {
    static const char*const dirs[] = {
        "dev", "dev/dri", "dev/char", "dev/char/226:128",
        "class", "class/drm",
        "devices", "devices/platform", "devices/platform/prx-drm", "devices/platform/prx-drm/drm",
        "devices/platform/prx-drm/drm/renderD128",
        "bus", "bus/platform", "bus/platform/drivers",
    };
    char rel[PM], body[PM], tg[PM];
    if (!vdrm_mkd("")) return 0;
    for (unsigned i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        if (!vdrm_mkd(dirs[i])) return 0;
    }
    if (!vdrm_cat3(rel, sizeof rel, "bus/platform/drivers/", g_virt_drm_drv, "") || !vdrm_mkd(rel)) return 0;
    if (!vdrm_wfile("dev/char/226:128/uevent", "MAJOR=226\nMINOR=128\nDEVNAME=dri/renderD128\nDEVTYPE=drm_minor\n")) return 0;
    if (!vdrm_wfile("dev/char/226:128/dev", "226:128\n")) return 0;
    if (!vdrm_cat3(body, sizeof body, "DRIVER=", g_virt_drm_drv, "\nOF_NAME=prx-drm\nOF_FULLNAME=/prx-drm\nOF_COMPATIBLE_N=1\nOF_COMPATIBLE_0=qcom,adreno\n")) return 0;
    if (!vdrm_wfile("devices/platform/prx-drm/uevent", body)) return 0;
    if (!vdrm_link("../../../bus/platform", "dev/char/226:128/subsystem")) return 0;
    if (!vdrm_link("../../../devices/platform/prx-drm", "dev/char/226:128/device")) return 0;
    /* libdrm picks the bus from device/subsystem (the device's own bus link, as on real sysfs), not from the char node's */
    if (!vdrm_link("../../../bus/platform", "devices/platform/prx-drm/subsystem")) return 0;
    if (!vdrm_cat3(tg, sizeof tg, "../../../bus/platform/drivers/", g_virt_drm_drv, "") || !vdrm_link(tg, "devices/platform/prx-drm/driver")) return 0;
    if (!vdrm_link("../../devices/platform/prx-drm/drm/renderD128", "class/drm/renderD128")) return 0;
    return vdrm_placeholder();
}
/* builds the tree once per process (lazily, on first use); the result is cached in g_vdrm_state.
   Double-checked: the unlocked load is the fast path; the build runs under the lock, and the state is read again there,
   so two threads that both see 0 do not build the tree twice. vdrm_build() takes no lock itself. */
static int vdrm_ready(void) {
    int s = __atomic_load_n(&g_vdrm_state, __ATOMIC_ACQUIRE);
    if (!s) {
        vdrm_lock();
        s = __atomic_load_n(&g_vdrm_state, __ATOMIC_ACQUIRE);
        if (!s) {
            s = vdrm_build() ? 1 : -1;
            if (s < 0) vdrm_say("prx-vdrm: cannot set up the render node\n");
            __atomic_store_n(&g_vdrm_state, s, __ATOMIC_RELEASE);
        }
        vdrm_unlock();
    }
    return s > 0;
}

/* ---- path mapping (tr_canon, realpath) ---- */
/* guest path prefix -> place in the fake tree. An exact row matches only the whole path. */
struct vdrm_row { const char*guest; const char*rel; int exact; };
static const struct vdrm_row g_vdrm_rows[] = {
    { "/dev/dri", "dev/dri", 0 },
    { "/sys/dev/char/226:128", "dev/char/226:128", 0 },
    { "/sys/class/drm/renderD128", "class/drm/renderD128", 0 },
    { "/sys/devices/platform/prx-drm", "devices/platform/prx-drm", 0 },
    { "/sys/bus/platform/drivers", "bus/platform/drivers", 0 },
    { "/sys/bus/platform", "bus/platform", 1 },
};
/* true when s has a "." or ".." component (s is split at '/'). The row prefix is fixed, so only the rest is checked.
   path.h has_dotdot() is defined later in the unity build, so this is the local copy. */
static int vdrm_dots(const char*s) {
    while (*s) {
        while (*s == '/') s++;
        const char*t = s;
        while (*s && *s != '/') s++;
        size_t l = (size_t) (s - t);
        if ((l == 1 && t[0] == '.') || (l == 2 && t[0] == '.' && t[1] == '.')) return 1;
    }
    return 0;
}
/* guest absolute path -> host path in the fake tree; 0 when the path is not one of the rows, or when the part after
   the row has a "." / ".." component. tr_canon() calls this on the raw path first, and again on the canonical path. */
static int vdrm_map(const char*g, char*h) {
    for (unsigned i = 0; i < sizeof g_vdrm_rows / sizeof g_vdrm_rows[0]; i++) {
        const struct vdrm_row*r = &g_vdrm_rows[i];
        size_t gl = strlen(r->guest);
        if (r->exact ? strcmp(g, r->guest) != 0 : (strncmp(g, r->guest, gl) != 0 || (g[gl] && g[gl] != '/'))) continue;
        if (vdrm_dots(g + gl)) return 0;
        if (!vdrm_ready() || !vdrm_full(h, r->rel)) return 0;
        size_t n = strlen(h);
        return vdrm_put(h, &n, PM, g + gl);
    }
    return 0;
}
/* host path inside the fake tree -> guest path (the inverse of vdrm_map) */
static int vdrm_unmap(const char*h, char*g) {
    char f[PM];
    if (!vdrm_full(f, "")) return 0;
    size_t fl = strlen(f);
    if (strncmp(h, f, fl) != 0 || h[fl] != '/') return 0;
    const char*r = h + fl + 1;
    for (unsigned i = 0; i < sizeof g_vdrm_rows / sizeof g_vdrm_rows[0]; i++) {
        const struct vdrm_row*row = &g_vdrm_rows[i];
        size_t rl = strlen(row->rel);
        if (strncmp(r, row->rel, rl) != 0 || (r[rl] && r[rl] != '/')) continue;
        if (row->exact && r[rl]) continue;
        size_t n = 0;
        if (!vdrm_put(g, &n, PM, row->guest) || !vdrm_put(g, &n, PM, r + rl)) return 0;
        return 1;
    }
    return 0;
}
/* realpath() of a path in the fake tree: the host result mapped back to the guest path. *handled is 0 for any
   other path, and then the caller goes on as usual. */
static char*vdrm_realpath(const char*p, char*out, int*handled) {
    static char*(*real)(const char*, char*);
    char hb[PM], tmp[PM], gp[PM];
    *handled = 0;
    if (!vdrm_map(p, hb)) return NULL;
    *handled = 1;
    if (!real) real = nextsym("realpath");
    if (!real(hb, tmp)) return NULL;
    if (!vdrm_unmap(tmp, gp)) {
        fail(ENOENT);
        return NULL;
    }
    size_t l = strlen(gp) + 1;
    if (!out) {
        out = malloc(l > PM ? l : PM);
        if (!out) {
            fail(ENOMEM);
            return NULL;
        }
    }
    memcpy(out, gp, l);
    return out;
}

/* ---- stat patches: the placeholder reports itself as the character device ---- */
/* the kernel's huge_encode_dev layout, as fs_stat.h decodes it from statx */
static u64 vdrm_dev(u32 ma, u32 mi) {
    return ((ma & 0xfffff000ULL) << 32) | ((ma & 0xfffULL) << 8) | ((mi & 0xffffff00ULL) << 12) | (mi & 0xffULL);
}
/* does a stat result (dev, ino) name the placeholder? Costs no syscall once the tree is built (the identity is cached).
   Before that, the common stat must stay cheap, so only an empty regular file (empty_reg) is checked, and then with one
   newfstatat of the placeholder path. The tree is not built here: vdrm_map() and vdrm_is_fd() still build it lazily.
   The placeholder is an empty regular file, so an inherited render-node fd can show up as one. */
static int vdrm_probe_existing(u64 dev, u64 ino, int empty_reg) {
    int s = __atomic_load_n(&g_vdrm_state, __ATOMIC_ACQUIRE);
    u64 pd, pi, st[16];
    if (s > 0) {
        pd = g_vdrm_dev;
        pi = g_vdrm_ino;
    } else {
        if (s < 0 || !empty_reg) return 0;
        char p[PM];
        if (!vdrm_full(p, "dev/dri/renderD128") || SC4(N_newfstatat, AT_FDCWD, p, st, 0) != 0) return 0;
        pd = st[0];
        pi = st[1];
    }
    return dev == pd && ino == pi;
}
/* struct stat (aarch64): st_dev@0, st_ino@OFF_INO, st_mode@MODE_OFF (u32), st_size@VDRM_OFF_SIZE, st_rdev@OFF_RDEV */
static void vdrm_fix_stat(void*b) {
    char*c = b;
    u32 m = vdrm_rd32(c + MODE_OFF);
    int empty = (m & VDRM_S_IFMT) == VDRM_S_IFREG && vdrm_rd64(c + VDRM_OFF_SIZE) == 0;
    if (!vdrm_probe_existing(vdrm_rd64(c), vdrm_rd64(c + OFF_INO), empty)) return;
    vdrm_wr32(c + MODE_OFF, VDRM_MODE);
    vdrm_wr64(c + OFF_RDEV, VDRM_RDEV);
}
/* struct statx: stx_mode u16@28, stx_ino u64@32, stx_size u64@40, stx_rdev_major/minor u32@128/132,
   stx_dev_major/minor u32@136/140 */
static void vdrm_fix_statx(void*b) {
    char*c = b;
    u16 m = VDRM_MODE, sm;
    memcpy(&sm, c + 28, 2);
    int empty = (sm & VDRM_S_IFMT) == VDRM_S_IFREG && vdrm_rd64(c + 40) == 0;
    if (!vdrm_probe_existing(vdrm_dev(vdrm_rd32(c + 136), vdrm_rd32(c + 140)), vdrm_rd64(c + 32), empty)) return;
    memcpy(c + 28, &m, 2);
    vdrm_wr32(c + 128, VDRM_MAJOR);
    vdrm_wr32(c + 132, VDRM_MINOR);
}
/* an fd is virtual when fstat gives the placeholder's identity */
static int vdrm_is_fd(int fd) {
    u64 st[16];
    if (fd < 0 || !vdrm_ready() || SC3(N_fstat, fd, st, 0) != 0) return 0;
    return st[0] == g_vdrm_dev && st[1] == g_vdrm_ino;
}

/* ---- DRM requests ---- */
/* the kernel copies a string field out: min(len, strlen) bytes, then the full length is stored */
static void vdrm_field(char*buf, u64*len, const char*src) {
    size_t sl = strlen(src);
    if (buf && *len) memcpy(buf, src, *len < sl ? (size_t) *len : sl);
    *len = sl;
}
static int vdrm_version(void*arg) {
    struct vdrm_version v;
    memcpy(&v, arg, sizeof v);
    v.major = 1;
    v.minor = 10;
    v.patch = 0;
    vdrm_field(v.name, &v.name_len, g_virt_drm_drv);
    vdrm_field(v.date, &v.date_len, "20260101");
    vdrm_field(v.desc, &v.desc_len, "prx virtual render node");
    memcpy(arg, &v, sizeof v);
    return 0;
}
static int vdrm_get_cap(void*arg) {
    struct vdrm_cap c;
    memcpy(&c, arg, sizeof c);
    switch (c.capability) {
    case 0x1: c.value = 1; break;   /* DRM_CAP_DUMB_BUFFER */
    case 0x3: c.value = 24; break;  /* DRM_CAP_DUMB_PREFERRED_DEPTH */
    case 0x4: c.value = 0; break;   /* DRM_CAP_DUMB_PREFER_SHADOW */
    case 0x5: c.value = 3; break;   /* DRM_CAP_PRIME: import | export */
    case 0x6: c.value = 1; break;   /* DRM_CAP_TIMESTAMP_MONOTONIC */
    case 0x10: c.value = 1; break;  /* DRM_CAP_ADDFB2_MODIFIERS */
    case 0x13: c.value = 0; break;  /* DRM_CAP_SYNCOBJ */
    default: return (int) fail(EINVAL);
    }
    memcpy(arg, &c, sizeof c);
    return 0;
}
/* dma-heap buffer (or memfd when no heap works): returns the fd, or -errno */
static long vdrm_alloc(u64 len) {
    /* the heap fd is opened once per process; the open runs under the lock so two threads cannot both store one.
       A failed open is remembered, so later CREATE_DUMB calls go straight to the memfd fallback. */
    int hf = __atomic_load_n(&g_heapfd, __ATOMIC_ACQUIRE);
    if (hf < 0 && !__atomic_load_n(&g_vdrm_heap_failed, __ATOMIC_ACQUIRE)) {
        vdrm_lock();
        if (g_heapfd < 0 && !g_vdrm_heap_failed) {
            long f = SC4(N_openat, AT_FDCWD, "/dev/dma_heap/system", O_RDONLY | O_CLOEXEC, 0);
            if (f >= 0) __atomic_store_n(&g_heapfd, (int) f, __ATOMIC_RELEASE);
            else __atomic_store_n(&g_vdrm_heap_failed, 1, __ATOMIC_RELEASE);
        }
        hf = g_heapfd;
        vdrm_unlock();
    }
    if (hf >= 0) {
        struct vdrm_heap_alloc a;
        memset(&a, 0, sizeof a);
        a.len = len;
        a.fd_flags = O_RDWR | O_CLOEXEC;
        if (sc(N_ioctl, hf, (long) DMA_HEAP_IOCTL_ALLOC_, (long) &a, 0, 0, 0) == 0) return (long) a.fd;
    }
    /* no heap: an anonymous memfd. CPU mapping works; a GPU driver cannot import it as a dma-buf. */
    vdrm_say("prx-vdrm: dma-heap unavailable, using memfd\n");
    long fd = sc(N_memfd_create, (long) "prx-dumb", VDRM_MFD_CLOEXEC, 0, 0, 0, 0);
    if (fd < 0) return fd;
    long t = sc(N_ftruncate, fd, (long) len, 0, 0, 0, 0);
    if (t < 0) {
        sc(N_close, fd, 0, 0, 0, 0, 0);
        return t;
    }
    return fd;
}
/* ---- BO table (the caller holds g_vdrm_lock for every helper with _locked in its name) ---- */
/* the live slot that holds buffer (dev, ino), with one reference added; 0 when there is none */
static int vdrm_ref_locked(u64 dev, u64 ino) {
    if (!ino) return 0;
    for (int i = 0; i < VDRM_SLOTS; i++) {
        if (g_vbo[i].refcnt && g_vbo[i].dev == dev && g_vbo[i].ino == ino) {
            g_vbo[i].refcnt++;
            return i + 1;
        }
    }
    return 0;
}
/* a new slot for fd, with one reference. The search starts at g_vdrm_next, so a handle freed just now is not handed
   out again at once. Returns the handle (1-based), or 0 when the table is full. */
static int vdrm_slot_locked(int fd, u64 size, u64 dev, u64 ino) {
    for (unsigned k = 0; k < VDRM_SLOTS; k++) {
        unsigned i = (g_vdrm_next + k) % VDRM_SLOTS;
        if (!g_vbo[i].refcnt) {
            g_vbo[i].fd = fd;
            g_vbo[i].size = size;
            g_vbo[i].dev = dev;
            g_vbo[i].ino = ino;
            g_vbo[i].refcnt = 1;
            g_vdrm_next = (i + 1) % VDRM_SLOTS;
            return (int) i + 1;
        }
    }
    return 0;
}
/* fstat() of a fd into st (aarch64 struct stat); -errno on failure */
static long vdrm_fstat(int fd, u64*st) {
    return SC3(N_fstat, fd, st, 0);
}
/* byte size of a dma-buf or memfd, or 0 when unknown. dma-bufs report st_size 0, so this asks lseek(SEEK_END) and then
   puts the file offset back: the fd may be the caller's own dup. */
static u64 vdrm_size_of(int fd) {
    long cur = SC3(N_lseek, fd, 0, VDRM_SEEK_CUR);
    if (cur < 0) return 0;
    long end = SC3(N_lseek, fd, 0, VDRM_SEEK_END);
    SC3(N_lseek, fd, cur, VDRM_SEEK_SET);
    return end > 0 ? (u64) end : 0;
}
static int vdrm_create_dumb(void*arg) {
    struct vdrm_create_dumb c;
    memcpy(&c, arg, sizeof c);
    if (!c.width || !c.height || !c.bpp || c.bpp > 128) return (int) fail(EINVAL);
    u64 cpp = (c.bpp + 7) / 8;
    u64 pitch = ((u64) c.width * cpp + 63) & ~63ULL;
    if (pitch > (1ULL << 32) / c.height) return (int) fail(EINVAL);   /* size = pitch * height must fit in 4 GiB */
    u64 size = pitch * c.height;
    long fd = vdrm_alloc((size + 4095) & ~4095ULL);
    if (fd < 0) return (int) fail((int) -fd);
    u64 st[16];
    long r = vdrm_fstat((int) fd, st);
    if (r != 0) {
        sc(N_close, fd, 0, 0, 0, 0, 0);
        return (int) fail((int) -r);
    }
    vdrm_lock();
    int h = vdrm_slot_locked((int) fd, size, st[0], st[1]);
    vdrm_unlock();
    if (h == 0) {
        sc(N_close, fd, 0, 0, 0, 0, 0);
        return (int) fail(ENOMEM);
    }
    c.handle = (u32) h;
    c.pitch = (u32) pitch;
    c.size = size;
    memcpy(arg, &c, sizeof c);
    return 0;
}
static int vdrm_map_dumb(void*arg) {
    struct vdrm_map_dumb m;
    memcpy(&m, arg, sizeof m);
    if (!m.handle || m.handle > VDRM_SLOTS) return (int) fail(ENOENT);
    vdrm_lock();
    u32 refs = g_vbo[m.handle - 1].refcnt;
    vdrm_unlock();
    if (!refs) return (int) fail(ENOENT);
    m.offset = (u64) m.handle << 32;   /* the offset mmap() looks for */
    memcpy(arg, &m, sizeof m);
    return 0;
}
/* GEM_CLOSE and DESTROY_DUMB: drop one reference. The last one frees the slot, then closes the fd (exports hold their
   own references). */
static int vdrm_close_handle(u32 h) {
    int fd = -1, ok = 0;
    if (!h || h > VDRM_SLOTS) return (int) fail(EINVAL);
    vdrm_lock();
    struct vdrm_bo*b = &g_vbo[h - 1];
    if (b->refcnt) {
        ok = 1;
        if (--b->refcnt == 0) {
            fd = b->fd;
            b->fd = -1;
        }
    }
    vdrm_unlock();
    if (!ok) return (int) fail(EINVAL);
    if (fd >= 0) sc(N_close, fd, 0, 0, 0, 0, 0);
    return 0;
}
static int vdrm_h2fd(void*arg) {
    struct vdrm_prime p;
    memcpy(&p, arg, sizeof p);
    if (!p.handle || p.handle > VDRM_SLOTS) return (int) fail(EINVAL);
    /* dup under the lock: a GEM_CLOSE on another thread could otherwise close the fd first */
    vdrm_lock();
    struct vdrm_bo*b = &g_vbo[p.handle - 1];
    long nfd = b->refcnt ? SC3(N_fcntl, b->fd, (p.flags & O_CLOEXEC) ? VDRM_F_DUPFD_CLOEXEC : 0, 0) : -EINVAL;
    vdrm_unlock();
    if (nfd < 0) return (int) fail((int) -nfd);
    p.fd = (int) nfd;
    memcpy(arg, &p, sizeof p);
    return 0;
}
/* PRIME_FD_TO_HANDLE: the buffer behind p.fd. A buffer this table already holds gets the same handle, with one more
   reference and no new fd. Sockets, pipes, directories and character or block devices are not buffers (-EINVAL). */
static int vdrm_fd2h(void*arg) {
    struct vdrm_prime p;
    memcpy(&p, arg, sizeof p);
    u64 st[16];
    long r = vdrm_fstat(p.fd, st);
    if (r != 0) return (int) fail((int) -r);
    const char*s = (const char*) st;
    u32 type = vdrm_rd32(s + MODE_OFF) & VDRM_S_IFMT;
    if (type == VDRM_S_IFDIR || type == VDRM_S_IFSOCK || type == VDRM_S_IFIFO || type == VDRM_S_IFCHR || type == VDRM_S_IFBLK) return (int) fail(EINVAL);
    u64 dev = vdrm_rd64(s), ino = vdrm_rd64(s + OFF_INO), size = vdrm_rd64(s + VDRM_OFF_SIZE);
    if (dev == g_vdrm_dev && ino == g_vdrm_ino) return (int) fail(EINVAL);   /* the render node itself */
    vdrm_lock();
    int h = vdrm_ref_locked(dev, ino);
    vdrm_unlock();
    if (h) {
        p.handle = (u32) h;
        memcpy(arg, &p, sizeof p);
        return 0;
    }
    /* a new buffer: our own dup (the caller keeps its fd). dma-bufs report st_size 0, so ask lseek for the size. */
    long bfd = SC3(N_fcntl, p.fd, VDRM_F_DUPFD_CLOEXEC, 0);
    if (bfd < 0) return (int) fail((int) -bfd);
    if (!size) size = vdrm_size_of((int) bfd);
    int fresh = 0;
    vdrm_lock();
    h = vdrm_ref_locked(dev, ino);   /* another thread may have imported the same buffer meanwhile */
    if (!h) {
        h = vdrm_slot_locked((int) bfd, size, dev, ino);
        fresh = h != 0;
    }
    vdrm_unlock();
    if (!fresh) sc(N_close, bfd, 0, 0, 0, 0, 0);
    if (!h) return (int) fail(ENOMEM);
    p.handle = (u32) h;
    memcpy(arg, &p, sizeof p);
    return 0;
}
static void vdrm_trace_ioctl(unsigned long req) {
    static const char pre[] = "prx-vdrm: unhandled ioctl 0x";
    char m[sizeof pre + 9];
    memcpy(m, pre, sizeof pre - 1);
    for (int i = 0; i < 8; i++) m[sizeof pre - 1 + i] = "0123456789abcdef"[(req >> (28 - 4 * i)) & 0xf];
    m[sizeof pre - 1 + 8] = '\n';
    sc(N_write, 2, (long) m, (long) (sizeof pre + 8), 0, 0, 0);
}
static int vdrm_ioctl(unsigned long req, void*arg) {
    switch (req) {
    case DRM_IOCTL_VERSION_: return vdrm_version(arg);
    case DRM_IOCTL_GET_CAP_: return vdrm_get_cap(arg);
    case DRM_IOCTL_SET_CLIENT_CAP_: return 0;
    case DRM_IOCTL_MODE_CREATE_DUMB_: return vdrm_create_dumb(arg);
    case DRM_IOCTL_MODE_MAP_DUMB_: return vdrm_map_dumb(arg);
    case DRM_IOCTL_MODE_DESTROY_DUMB_: {
        u32 h;
        memcpy(&h, arg, sizeof h);
        return vdrm_close_handle(h);
    }
    case DRM_IOCTL_GEM_CLOSE_: {
        u32 h;
        memcpy(&h, arg, sizeof h);
        return vdrm_close_handle(h);
    }
    case DRM_IOCTL_PRIME_HANDLE_TO_FD_: return vdrm_h2fd(arg);
    case DRM_IOCTL_PRIME_FD_TO_HANDLE_: return vdrm_fd2h(arg);
    default:
        if (g_trace) vdrm_trace_ioctl(req);
        return (int) fail(ENOTTY);
    }
}

/* mmap() of a dumb buffer: the offset is (handle << 32) on a virtual fd. Result in *res when handled. */
static int vdrm_mmap_hook(void*addr, size_t len, int prot, int flags, int fd, long off, void**res) {
    u64 uo = (u64) off, h = uo >> 32;
    if (!h || h > VDRM_SLOTS || (uo & 0xffffffffULL) || !vdrm_is_fd(fd)) return 0;
    vdrm_lock();
    struct vdrm_bo*b = &g_vbo[h - 1];
    if (!b->refcnt) {
        vdrm_unlock();
        return 0;
    }
    /* like the kernel: a zero length, or one past the buffer's (page-rounded) end, is EINVAL. The size is compared
       page-rounded because a mapping may cover whole pages past the byte size. */
    if (!len || (b->size && len > ((b->size + 4095) & ~4095ULL))) {
        vdrm_unlock();
        *res = (void*) fail(EINVAL);
        return 1;
    }
    /* the raw mmap runs under the lock: a GEM_CLOSE on another thread cannot close b->fd in between.
       dma-buf needs MAP_SHARED. */
    long r = sc(N_mmap, (long) addr, (long) len, (long) prot, (long) ((flags & ~VDRM_MAP_PRIVATE) | VDRM_MAP_SHARED), (long) b->fd, 0);
    vdrm_unlock();
    *res = (void*) ret(r);
    return 1;
}

/* ---- exports (aarch64 only: on other architectures ioctl and mmap stay the libc ones) ---- */
EXP int ioctl(int fd, unsigned long req, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, req);
    void*arg = __builtin_va_arg(ap, void*);
    __builtin_va_end(ap);
    prx_early();
    if (g_virt_drm && ((req >> 8) & 0xff) == 'd' && vdrm_is_fd(fd)) return vdrm_ioctl(req, arg);
    return (int) ret(sc(N_ioctl, fd, (long) req, (long) arg, 0, 0, 0));
}
EXP void*mmap(void*addr, size_t len, int prot, int flags, int fd, long off) {
    void*res;
    /* Do NOT call prx_early() here: early allocators (Chrome PartitionAlloc, jemalloc) call mmap()
       while holding their allocator lock, and prx_do_init() -> svc_setup() -> malloc() would deadlock.
       A virtual DRM BO can only exist after open()/ioctl() have already initialized the shim. */
    if (g_virt_drm && vdrm_mmap_hook(addr, len, prot, flags, fd, off, &res)) return res;
    return (void*) ret(sc(N_mmap, (long) addr, (long) len, (long) prot, (long) flags, (long) fd, off));
}
EXP void*mmap64(void*addr, size_t len, int prot, int flags, int fd, long off) {
    return mmap(addr, len, prot, flags, fd, off);
}

#else
/* not aarch64: no virtual render node. The hooks call these, and PRX_VIRT_DRM is always off here. */
static inline int vdrm_map(const char*g, char*h) {
    (void) g;
    (void) h;
    return 0;
}
static inline char*vdrm_realpath(const char*p, char*out, int*handled) {
    (void) p;
    (void) out;
    *handled = 0;
    return NULL;
}
static inline void vdrm_fix_stat(void*b) {
    (void) b;
}
static inline void vdrm_fix_statx(void*b) {
    (void) b;
}
#endif
