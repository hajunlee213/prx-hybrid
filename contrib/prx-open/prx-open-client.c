/* Small guest client for prx-open-daemon (aarch64, Debian glibc).
 *
 * It declares its own prototypes and does not include libc headers.
 * It defines _start itself, so link with -nostartfiles. The binary is still
 * dynamically linked against libc.so.6 (PT_INTERP /lib/ld-linux-aarch64.so.1, GLIBC_2.17).
 *
 * Build inside the guest:
 *   cc -O2 -nostartfiles -o /usr/local/bin/prx-open-client prx-open-client.c
 *
 * Exit codes:
 *   0: URL accepted and opened via bridge
 *   2: Invalid or rejected URL (caller should NOT fall back)
 *   3: Bridge socket unavailable / I/O error (caller may fall back)
 *   4: Host bridge rejected or failed to spawn browser (caller should NOT fall back)
 */

#include <stddef.h>

#define AF_UNIX 1
#define SOCK_STREAM 1
#define SOL_SOCKET 1
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#define MSG_NOSIGNAL 0x4000
#define EINTR 4
#define CLOCK_MONOTONIC 1
#define IO_TIMEOUT_MS 3000
#define MAX_URL_LEN 16384

struct sockaddr_un {
    unsigned short sun_family;
    char sun_path[108];
};

struct timeval {
    long tv_sec;
    long tv_usec;
};

struct timespec {
    long tv_sec;
    long tv_nsec;
};

extern int socket(int domain, int type, int protocol);
extern int connect(int sockfd, const struct sockaddr_un *addr, unsigned int addrlen);
extern int setsockopt(int sockfd, int level, int optname, const void *optval, unsigned int optlen);
extern long send(int sockfd, const void *buf, size_t len, int flags);
extern long read(int fd, void *buf, size_t count);
extern int close(int fd);
extern int *__errno_location(void);
extern int clock_gettime(int clk_id, struct timespec *tp);
extern void _exit(int status) __attribute__((noreturn));

static char g_req[MAX_URL_LEN + 8];

static size_t c_strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

static char to_lower(char c) {
    if (c >= 'A' && c <= 'Z') return (char)(c + ('a' - 'A'));
    return c;
}

static int starts_with_ci(const char *s, const char *prefix) {
    for (size_t i = 0; prefix[i]; i++) {
        if (!s[i] || to_lower(s[i]) != prefix[i]) return 0;
    }
    return 1;
}

static int starts_with(const char *s, size_t slen, const char *prefix) {
    size_t plen = c_strlen(prefix);
    if (slen < plen) return 0;
    for (size_t i = 0; i < plen; i++) {
        if (s[i] != prefix[i]) return 0;
    }
    return 1;
}

static int valid_port_slice(const char *p, size_t plen) {
    if (plen == 0 || plen > 5) return 0;
    unsigned int val = 0;
    for (size_t i = 0; i < plen; i++) {
        if (p[i] < '0' || p[i] > '9') return 0;
        val = val * 10U + (unsigned int)(p[i] - '0');
    }
    return val >= 1U && val <= 65535U;
}

static int valid_url(const char *url, size_t len) {
    if (len == 0 || len > MAX_URL_LEN) return 0;
    if (url[0] == '-') return 0;

    size_t host_off = 0;
    if (starts_with_ci(url, "http://")) host_off = 7;
    else if (starts_with_ci(url, "https://")) host_off = 8;
    else return 0;

    if (len <= host_off) return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)url[i];
        if (c <= 0x20 || c == 0x7f) return 0;
        if (c == 0xc2 && i + 1 < len) {
            unsigned char n = (unsigned char)url[i + 1];
            if (n >= 0x80 && n <= 0x9f) return 0;
        }
    }

    size_t auth_end = host_off;
    while (auth_end < len && url[auth_end] != '/' && url[auth_end] != '?' && url[auth_end] != '#') {
        if (url[auth_end] == '\\') return 0;
        auth_end++;
    }
    if (auth_end == host_off || url[host_off] == '-') return 0;

    size_t host_start = host_off;
    for (size_t i = host_off; i < auth_end; i++) {
        if (url[i] == '@') host_start = i + 1;
    }
    if (host_start >= auth_end || url[host_start] == '-') return 0;

    if (url[host_start] == '[') {
        size_t rb = host_start + 1;
        while (rb < auth_end && url[rb] != ']') rb++;
        if (rb >= auth_end || rb == host_start + 1) return 0;
        if (rb + 1 < auth_end) {
            if (url[rb + 1] != ':') return 0;
            if (!valid_port_slice(url + rb + 2, auth_end - (rb + 2))) return 0;
        }
    } else {
        size_t colon = auth_end;
        for (size_t i = host_start; i < auth_end; i++) {
            if (url[i] == ':') {
                colon = i;
                break;
            }
        }
        if (colon == host_start) return 0;
        if (colon < auth_end) {
            if (!valid_port_slice(url + colon + 1, auth_end - (colon + 1))) return 0;
        }
    }
    return 1;
}

static const char *find_env(char *const envp[], const char *key) {
    size_t klen = c_strlen(key);
    if (!envp) return NULL;
    for (size_t i = 0; envp[i]; i++) {
        const char *e = envp[i];
        size_t j = 0;
        while (j < klen && e[j] == key[j]) j++;
        if (j == klen && e[j] == '=') return e + klen + 1;
    }
    return NULL;
}

static long now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) return 0;
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void set_sock_timeout_ms(int fd, int opt, long rem_ms) {
    if (rem_ms < 1) rem_ms = 1;
    struct timeval tv;
    tv.tv_sec = rem_ms / 1000L;
    tv.tv_usec = (rem_ms % 1000L) * 1000L;
    setsockopt(fd, SOL_SOCKET, opt, &tv, sizeof(tv));
}

static int try_connect(const char *path) {
    size_t plen = c_strlen(path);
    if (plen == 0 || plen >= sizeof(((struct sockaddr_un *)0)->sun_path)) return -1;

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    set_sock_timeout_ms(fd, SO_SNDTIMEO, IO_TIMEOUT_MS);
    set_sock_timeout_ms(fd, SO_RCVTIMEO, IO_TIMEOUT_MS);

    struct sockaddr_un addr;
    addr.sun_family = AF_UNIX;
    for (size_t i = 0; i <= plen; i++) addr.sun_path[i] = path[i];

    int rc;
    do {
        rc = connect(fd, &addr, (unsigned int)(sizeof(addr.sun_family) + plen + 1));
    } while (rc < 0 && *__errno_location() == EINTR);

    if (rc < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int send_all(int fd, const char *buf, size_t len, long deadline_ms) {
    size_t off = 0;
    while (off < len) {
        long rem = deadline_ms - now_ms();
        if (rem <= 0) return -1;
        set_sock_timeout_ms(fd, SO_SNDTIMEO, rem);
        long n = send(fd, buf + off, len - off, MSG_NOSIGNAL);
        if (n < 0) {
            if (*__errno_location() == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        off += (size_t)n;
    }
    return 0;
}

__attribute__((used))
int c_main(int argc, char *argv[], char *envp[]) {
    if (argc != 2 || !argv[1]) return 2;

    const char *url = argv[1];
    size_t ulen = c_strlen(url);
    if (!valid_url(url, ulen)) return 2;

    int fd = -1;
    const char *override = find_env(envp, "PRX_OPEN_SOCKET");
    if (override && override[0]) {
        fd = try_connect(override);
    } else {
        fd = try_connect("/tmp/prx-open/socket");
        if (fd < 0) {
            const char *xdg = find_env(envp, "XDG_RUNTIME_DIR");
            if (xdg && xdg[0]) {
                size_t xlen = c_strlen(xdg);
                const char suffix[] = "/prx-open/socket";
                if (xlen + sizeof(suffix) <= sizeof(((struct sockaddr_un *)0)->sun_path)) {
                    char path[108];
                    for (size_t i = 0; i < xlen; i++) path[i] = xdg[i];
                    for (size_t i = 0; i < sizeof(suffix); i++) path[xlen + i] = suffix[i];
                    fd = try_connect(path);
                }
            }
        }
    }
    if (fd < 0) return 3;

    g_req[0] = 'O'; g_req[1] = 'P'; g_req[2] = 'E'; g_req[3] = 'N'; g_req[4] = ' ';
    for (size_t i = 0; i < ulen; i++) g_req[5 + i] = url[i];
    g_req[5 + ulen] = '\n';

    long deadline_ms = now_ms() + IO_TIMEOUT_MS;
    if (send_all(fd, g_req, 6 + ulen, deadline_ms) < 0) {
        close(fd);
        return 3;
    }

    char resp[64];
    size_t rlen = 0;
    while (rlen < sizeof(resp) - 1) {
        long rem = deadline_ms - now_ms();
        if (rem <= 0) break;
        set_sock_timeout_ms(fd, SO_RCVTIMEO, rem);
        long n = read(fd, resp + rlen, sizeof(resp) - 1 - rlen);
        if (n < 0) {
            if (*__errno_location() == EINTR) continue;
            break;
        }
        if (n == 0) break;
        rlen += (size_t)n;
        if (resp[rlen - 1] == '\n') break;
    }
    resp[rlen] = '\0';
    close(fd);

    if (rlen >= 2 && resp[0] == 'O' && resp[1] == 'K' && (rlen == 2 || resp[2] == '\n')) {
        return 0;
    }
    if (starts_with(resp, rlen, "ERR invalid_url")) {
        return 2;
    }
    if (starts_with(resp, rlen, "ERR ")) {
        return 4;
    }
    return 3;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "mov x29, #0\n"
        "mov x30, #0\n"
        "ldr x0, [sp]\n"
        "add x1, sp, #8\n"
        "add x2, x1, x0, lsl #3\n"
        "add x2, x2, #8\n"
        "bl c_main\n"
        "bl _exit\n"
        "brk #0\n"
    );
}
