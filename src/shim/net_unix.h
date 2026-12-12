/* net_unix.h - AF_UNIX path translation, socket calls, sendmsg/recvmsg
 * Part of the prx shim (unity build: included by src/prx.c, not a standalone header). */
#define O_PATH_ 0x200000
static int un_fix(const void*a, unsigned len, int follow, u8*na, unsigned*nl, int*tfd) {
    *tfd = -1;
    if (!g_rl || !a || len<3 || *(const u16*) a != 1) return 0;
    const char*sp = (const char*) a+2;
    if (sp[0] == 0) return 0;
    char p[PM], b[PM];
    size_t n = len-2, k = 0;
    if (n>108) n = 108;
    while (k<n && sp[k]) k++;
    memcpy(p, sp, k);
    p[k] = 0;
    const char*h;
    if (tr(AT_FDCWD, p, b, follow, &h)<0) return-1;
    if (h == p) return 0;
    size_t hl = strlen(h);
    memset(na, 0, 110);
    *(u16*) na = 1;
    if (hl<108) {
        memcpy(na+2, h, hl+1);
        *nl = (unsigned)(2+hl+1);
        return 1;
    }
    size_t sl = hl;
    while (sl>0 && h[sl-1] != '/') sl--;
    char dir[PM];
    if (sl <= 1) {
        dir[0] = '/';
        dir[1] = 0;
    } else {
        memcpy(dir, h, sl-1);
        dir[sl-1] = 0;
    }
    long fd = SC4(N_openat, AT_FDCWD, dir, O_PATH_|O_CLOEXEC, 0);
    if (fd<0) {
        fail((int)-fd);
        return-1;
    }
    char fp[48];
    fdpath(fp, (int) fd);
    size_t fl = strlen(fp), bl = strlen(h+sl);
    if (fl+1+bl >= 108) {
        sc(N_close, fd, 0, 0, 0, 0, 0);
        fail(ENAMETOOLONG);
        return-1;
    }
    memcpy(na+2, fp, fl);
    na[2+fl] = '/';
    memcpy(na+3+fl, h+sl, bl+1);
    *nl = (unsigned)(2+fl+1+bl+1);
    *tfd = (int) fd;
    return 1;
}
static void un_done(int tfd) {
    if (tfd >= 0) sc(N_close, tfd, 0, 0, 0, 0, 0);
}
static void un_strip(void*a, unsigned*len) {
    if (!g_rl || !a || !len || *len<3 || *(u16*) a != 1) return;
    char*sp = (char*) a+2;
    size_t n = *len-2, k = 0;
    if (n>108) n = 108;
    while (k<n && sp[k]) k++;
    if (!k || k >= 108) return;
    char t[110], rb[PM];
    memcpy(t, sp, k);
    t[k] = 0;
    const char*g = NULL;
    if (hasroot(t)) {
        g = t+g_rl;
        if (!*g) g = "/";
    } else {
        g = rev_bind(t, rb);
    }
    if (!g) return;
    size_t gl = strlen(g);
    if (gl >= 108) return;
    memset(sp, 0, n);
    memcpy(sp, g, gl+1);
    *len = (unsigned)(2+gl+1);
}
EXP int connect(int fd, const void*a, unsigned l) {
    static int(*f)(int, const void*, unsigned);
    u8 na[110];
    unsigned nl = 0;
    int tfd, r = un_fix(a, l, 1, na, &nl, &tfd);
    if (r<0) return-1;
    if (!f) f = nextsym("connect");
    if (!f) {
        un_done(tfd);
        return (int) fail(ENOSYS);
    }
    int rv = r ? f(fd, na, nl) : f(fd, a, l);
    int e = geterr();
    un_done(tfd);
    *__errno_location() = e;
    return rv;
}
EXP int bind(int fd, const void*a, unsigned l) {
    static int(*f)(int, const void*, unsigned);
    u8 na[110];
    unsigned nl = 0;
    int tfd, r = un_fix(a, l, 0, na, &nl, &tfd);
    if (r<0) return-1;
    if (!f) f = nextsym("bind");
    if (!f) {
        un_done(tfd);
        return (int) fail(ENOSYS);
    }
    int rv = r ? f(fd, na, nl) : f(fd, a, l);
    int e = geterr();
    un_done(tfd);
    *__errno_location() = e;
    return rv;
}
EXP long sendto(int fd, const void*buf, size_t len, int fl, const void*a, unsigned al) {
    static long(*f)(int, const void*, size_t, int, const void*, unsigned);
    u8 na[110];
    unsigned nl = 0;
    int tfd, r = a ? un_fix(a, al, 1, na, &nl, &tfd) : (tfd = -1, 0);
    if (r<0) return-1;
    if (!f) f = nextsym("sendto");
    if (!f) {
        un_done(tfd);
        return fail(ENOSYS);
    }
    long rv = r ? f(fd, buf, len, fl, na, nl) : f(fd, buf, len, fl, a, al);
    int e = geterr();
    un_done(tfd);
    *__errno_location() = e;
    return rv;
}
EXP long recvfrom(int fd, void*buf, size_t len, int fl, void*a, unsigned*al) {
    static long(*f)(int, void*, size_t, int, void*, unsigned*);
    if (!f) f = nextsym("recvfrom");
    long r = f ? f(fd, buf, len, fl, a, al) : -1;
    if (r >= 0 && a && al) un_strip(a, al);
    return r;
}
EXP int getsockname(int fd, void*a, unsigned*l) {
    static int(*f)(int, void*, unsigned*);
    if (!f) f = nextsym("getsockname");
    if (!f) return (int) fail(ENOSYS);
    int r = f(fd, a, l);
    if (r == 0) un_strip(a, l);
    return r;
}
EXP int getpeername(int fd, void*a, unsigned*l) {
    static int(*f)(int, void*, unsigned*);
    if (!f) f = nextsym("getpeername");
    if (!f) return (int) fail(ENOSYS);
    int r = f(fd, a, l);
    if (r == 0) un_strip(a, l);
    return r;
}
EXP int accept4(int fd, void*a, unsigned*l, int fl) {
    static int(*f)(int, void*, unsigned*, int);
    if (!f) f = nextsym("accept4");
    if (!f) return (int) fail(ENOSYS);
    int r = f(fd, a, l, fl);
    if (r >= 0) un_strip(a, l);
    return r;
}
EXP int accept(int fd, void*a, unsigned*l) {
    return accept4(fd, a, l, 0);
}
#define SOL_SOCKET_ 1
#define SO_PASSCRED_ 16
#define SCM_CREDENTIALS_ 2
EXP int setsockopt(int fd, int level, int optname, const void*optval, unsigned int optlen) {
    static int(*real_setsockopt)(int, int, int, const void*, unsigned int);
    if (!real_setsockopt) real_setsockopt = nextsym("setsockopt");
    int r = real_setsockopt ? real_setsockopt(fd, level, optname, optval, optlen) : 0;
    /* Try SO_PASSCRED for real (Chrome's zygote needs the kernel-attached sender
       pid); only pretend success where the host refuses it. */
    if (r<0 && level == SOL_SOCKET_ && optname == SO_PASSCRED_) return 0;
    return r;
}
/* Peer ids of a prx process. Its exec-time environment (/proc/PID/environ, filled by mkenv() for every
   shimmed exec) says what it is: PRX_FAKEROOT=1 is fake root (ids 0/0); PRX_FAKEROOT=0 with PRX_CRED is
   --no-root-id, whose encoding (pwdb.h cr_encode) is ru,eu,su,fu,rg,eg,sg,fg: fields 1 and 5 are the virtual
   euid and egid. An environment without these markers belongs to a host process, and the kernel ids stand.
   The environment can be far larger than any buffer (PRX_LIBPATH alone reaches 64 KiB), so it is streamed:
   only the head of each entry is kept, and the scan stops once the answer is known. */
#define PEER_CHUNK 4096
#define PEER_ENT 160
enum { PEER_UNKNOWN, PEER_HOST, PEER_FAKE, PEER_CRED };
struct peer_env {
    char ent[PEER_ENT];   /* head of the entry being read */
    long el;              /* its length so far (may exceed PEER_ENT) */
    int fake;             /* PRX_FAKEROOT: -1 not seen, 0, 1 */
    int cr;               /* a PRX_CRED entry with its eight fields was read */
    int bad;              /* a PRX_CRED entry was malformed */
    u32 eu, eg;
};
static int peer_num(const char**p, const char*end, u32*v) {
    const char*s = *p;
    u32 r = 0;
    if (s>=end || *s<'0' || *s>'9') return 0;
    while (s<end && *s >= '0' && *s <= '9') r = r*10+(u32)(*s++-'0');
    *v = r;
    *p = s;
    return 1;
}
static void peer_entry(struct peer_env*st) {
    const char*p = st->ent;
    long n = st->el<PEER_ENT ? st->el : PEER_ENT;
    /* exactly "1": PRX_FAKEROOT=10 is not fake root (the shim writes only 0 or 1) */
    if (st->el>=13 && memcmp(p, "PRX_FAKEROOT=", 13) == 0) st->fake = (st->el == 14 && p[13] == '1');
    else if (st->el>=9 && memcmp(p, "PRX_CRED=", 9) == 0) {
        const char*q = p+9, *end = p+n;
        u32 t[8];
        for (int i = 0; i<8; i++) {
            if (!peer_num(&q, end, &t[i]) || q>=end || *q != ((i<7) ? ',' : ':')) {
                st->bad = 1;
                return;
            }
            q++;
        }
        st->cr = 1;
        st->eu = t[1];
        st->eg = t[5];
    }
}
static void peer_feed(struct peer_env*st, const char*p, long n) {
    for (long i = 0; i<n; i++) {
        if (p[i]) {
            if (st->el<PEER_ENT) st->ent[st->el] = p[i];
            st->el++;
        } else {
            peer_entry(st);
            st->el = 0;
        }
    }
}
static int peer_decided(const struct peer_env*st) {
    return st->bad || st->fake == 1 || (st->fake == 0 && st->cr);
}
static int peer_result(const struct peer_env*st) {
    if (st->bad) return PEER_UNKNOWN;
    if (st->fake == 1) return PEER_FAKE;
    if (st->fake == 0 && st->cr) return PEER_CRED;
    return PEER_HOST;
}
static int peer_ids(u32 pid, u32*eu, u32*eg) {
    if (!pid) return PEER_HOST;
    char path[32], dg[12];
    char*w = path;
    memcpy(w, "/proc/", 6);
    w += 6;
    int nd = 0;
    u32 v = pid;
    do {
        dg[nd++] = (char) ('0'+v%10);
        v /= 10;
    } while (v);
    while (nd) *w++ = dg[--nd];
    memcpy(w, "/environ", 9);
    long fd = SC4(N_openat, AT_FDCWD, path, O_RDONLY|O_CLOEXEC, 0);
    if (fd<0) return PEER_UNKNOWN;
    struct peer_env st;
    memset(&st, 0, sizeof st);
    st.fake = -1;
    char ch[PEER_CHUNK];
    int r = PEER_UNKNOWN;
    for (;;) {
        long got = SC3(N_read, fd, ch, sizeof ch);
        if (got == -EINTR) continue;
        if (got<0) break;
        if (got == 0) {
            if (st.el) peer_entry(&st);
            r = peer_result(&st);
            break;
        }
        peer_feed(&st, ch, got);
        if (peer_decided(&st)) {
            r = peer_result(&st);
            break;
        }
    }
    sc(N_close, fd, 0, 0, 0, 0, 0);
    *eu = st.eu;
    *eg = st.eg;
    return r;
}
EXP int getsockopt(int fd, int level, int optname, void*optval, unsigned int*optlen) {
    static int(*real_getsockopt)(int, int, int, void*, unsigned int*);
    if (!real_getsockopt) real_getsockopt = nextsym("getsockopt");
    if (level == SOL_SOCKET_ && optname == SO_PASSCRED_) {
        if (real_getsockopt && real_getsockopt(fd, level, optname, optval, optlen) == 0 && optval && *(int*) optval) return 0;
        if (optval && optlen && *optlen >= sizeof (int)) {
            *(int*) optval = 1;
            *optlen = sizeof (int);
            return 0;
        }
    }
    int r = real_getsockopt ? real_getsockopt(fd, level, optname, optval, optlen) : 0;
    /* SO_PEERCRED reports host ids. In a prx server the ids of a prx peer are its virtual ones (fake root
       0/0, --no-root-id euid/egid), so one bus takes both kinds of client: a SASL EXTERNAL uid the client
       sends is compared with the id the bus reads back. Host peers keep the kernel ids. If the peer's
       environment cannot be read, the old rule stands: a fake-root or emulated-root server maps the
       host ids to 0. */
    if (r == 0 && level == SOL_SOCKET_ && optname == 17 && (g_fake || g_user) && optval && optlen && *optlen >= 12) {
        u32*c = (u32*) optval;
        u32 eu = 0, eg = 0;
        /* the kernel uid of a process of this user is our real uid; any other peer gets the old rule below */
        int k = (c[1] == g_ruid) ? peer_ids(c[0], &eu, &eg) : PEER_UNKNOWN;
        if (k == PEER_FAKE) {
            c[1] = 0;
            if (c[2] == g_rgid) c[2] = 0;
        } else if (k == PEER_CRED) {
            c[1] = eu;
            if (c[2] == g_rgid) c[2] = eg;
        } else if (k == PEER_UNKNOWN && VROOT()) {
            if (c[1] == g_ruid) c[1] = 0;
            if (c[2] == g_rgid) c[2] = 0;
        }
    }
    return r;
}
struct msghdr_t {
    void*msg_name;
    unsigned int msg_namelen;
    void*msg_iov;
    size_t msg_iovlen;
    void*msg_control;
    size_t msg_controllen;
    int msg_flags;
};
struct cmsghdr_t {
    size_t cmsg_len;
    int cmsg_level;
    int cmsg_type;
};
struct ucred_t {
    u32 pid;
    u32 uid;
    u32 gid;
};
static int msg_has_creds(const struct msghdr_t*msg) {
    if (!msg || !msg->msg_control) return 0;
    const char*p = (const char*) msg->msg_control;
    size_t clen = msg->msg_controllen;
    while (clen >= sizeof (struct cmsghdr_t)) {
        const struct cmsghdr_t*cm = (const struct cmsghdr_t*) p;
        if (cm->cmsg_len<sizeof (struct cmsghdr_t) || cm->cmsg_len>clen) break;
        if (cm->cmsg_level == SOL_SOCKET_ && cm->cmsg_type == SCM_CREDENTIALS_) return 1;
        size_t step = (cm->cmsg_len+sizeof (size_t)-1)&~(sizeof (size_t)-1);
        if (step>clen) break;
        p += step;
        clen -= step;
    }
    return 0;
}
EXP ssize_t sendmsg(int sockfd, const struct msghdr_t*msg, int flags) {
    static ssize_t(*real_sendmsg)(int, const void*, int);
    if (!real_sendmsg) real_sendmsg = nextsym("sendmsg");
    if (!real_sendmsg) return fail(ENOSYS);
    struct msghdr_t m2;
    const struct msghdr_t*mp = msg;
    u8 na[110];
    unsigned nl = 0;
    int tfd = -1;
    if (msg && msg->msg_name && msg->msg_namelen >= 3) {
        int r = un_fix(msg->msg_name, msg->msg_namelen, 1, na, &nl, &tfd);
        if (r<0) return-1;
        if (r) {
            m2 = *msg;
            m2.msg_name = na;
            m2.msg_namelen = nl;
            mp = &m2;
        }
    }
    ssize_t rv = real_sendmsg(sockfd, mp, flags);
    int e = geterr();
    /* Emulated credentials (fake root, or --no-root-id ids such as a daemon that
       switched to its service user) cannot be honoured by the kernel, which
       rejects the forged SCM_CREDENTIALS with EPERM. Deliver the payload anyway:
       resend it without that control message instead of pretending success. */
    if (rv<0 && e == EPERM && (g_fake || g_user) && msg && msg_has_creds(msg)) {
        size_t cl = msg->msg_controllen;
        char*nb = malloc(cl ? cl : 1);
        if (nb) {
            size_t nlen = 0, rem = cl;
            const char*p = (const char*) msg->msg_control;
            while (rem >= sizeof (struct cmsghdr_t)) {
                const struct cmsghdr_t*cm = (const struct cmsghdr_t*) p;
                if (cm->cmsg_len<sizeof (struct cmsghdr_t) || cm->cmsg_len>rem) break;
                size_t step = (cm->cmsg_len+sizeof (size_t)-1) & ~(sizeof (size_t)-1);
                if (step>rem) step = rem;
                if (!(cm->cmsg_level == SOL_SOCKET_ && cm->cmsg_type == SCM_CREDENTIALS_)) {
                    memcpy(nb+nlen, p, step);
                    nlen += step;
                }
                p += step;
                rem -= step;
            }
            struct msghdr_t m3 = *mp;
            m3.msg_control = nlen ? nb : NULL;
            m3.msg_controllen = nlen;
            rv = real_sendmsg(sockfd, &m3, flags);
            e = geterr();
            free(nb);
        }
    }
    un_done(tfd);
    *__errno_location() = e;
    return rv;
}
EXP ssize_t recvmsg(int sockfd, struct msghdr_t*msg, int flags) {
    static ssize_t(*real_recvmsg)(int, struct msghdr_t*, int);
    if (!real_recvmsg) real_recvmsg = nextsym("recvmsg");
    ssize_t res = real_recvmsg ? real_recvmsg(sockfd, msg, flags) : -1;
    if (res >= 0 && msg && msg->msg_name && msg->msg_namelen) un_strip(msg->msg_name, &msg->msg_namelen);
    if (res >= 0 && VROOT() && msg && msg->msg_control && msg->msg_controllen >= sizeof (struct cmsghdr_t)) {
        char*cmsg_ptr = (char*) msg->msg_control;
        size_t clen = msg->msg_controllen;
        while (clen >= sizeof (struct cmsghdr_t)) {
            struct cmsghdr_t*cm = (struct cmsghdr_t*) cmsg_ptr;
            if (cm->cmsg_len<sizeof (struct cmsghdr_t) || cm->cmsg_len>clen) break;
            if (cm->cmsg_level == SOL_SOCKET_ && cm->cmsg_type == SCM_CREDENTIALS_) {
                struct ucred_t*cr = (struct ucred_t*)(cmsg_ptr+sizeof (struct cmsghdr_t));
                if (cm->cmsg_len >= sizeof (struct cmsghdr_t)+sizeof (struct ucred_t)) {
                    cr->uid = 0;
                    cr->gid = 0;
                }
            }
            size_t step = (cm->cmsg_len+sizeof (size_t)-1)&~(sizeof (size_t)-1);
            if (step>clen) break;
            cmsg_ptr += step;
            clen -= step;
        }
    }
    return res;
}
