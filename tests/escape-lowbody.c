/* lowbody.c - static, no-libc, non-PIE aarch64 test body (code at low addresses, inside the IP range).
 *   lowbody N PATH -- PROG ARGS...
 * Does N raw openat(PATH)+close (timed), prints a one-line summary to stderr, then raw execve(PROG).
 * Build: clang -static -nostdlib -ffreestanding -fno-builtin -fno-stack-protector -fno-pie -O2 -Wl,--image-base=0x400000 -o lowbody lowbody.c
 */
static long sc3(long n, long a, long b, long c) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    __asm__ volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
    return x0;
}
static long sc4(long n, long a, long b, long c, long d) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    __asm__ volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}
struct ts { long s, ns; };
static long now_ns(void) { struct ts t; sc3(113, 1, (long) &t, 0); return t.s * 1000000000L + t.ns; }
static long slen(const char *s) { long n = 0; while (s[n]) n++; return n; }
static void out(const char *s) { sc3(64, 2, (long) s, slen(s)); }
static void outnum(long v) {
    char b[32]; int n = 0; int neg = v < 0; unsigned long u = neg ? (unsigned long)(-v) : (unsigned long)v;
    char t[24]; int m = 0;
    do { t[m++] = (char)('0' + u % 10); u /= 10; } while (u);
    if (neg) b[n++] = '-';
    while (m) b[n++] = t[--m];
    b[n] = 0;
    out(b);
}
static int streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static long atol_(const char *s) { long v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return v; }

void lb_main(long *sp);
__asm__(".global _start\n_start:\n mov x29, #0\n mov x30, #0\n mov x0, sp\n bl lb_main\n 1: b 1b\n");

void lb_main(long *sp) {
    long argc = sp[0];
    char **argv = (char **)(sp + 1);
    char **envp = argv + argc + 1;
    if (argc < 5 || !streq(argv[3], "--")) {
        out("usage: lowbody N PATH -- PROG ARGS...\n");
        sc3(94, 2, 0, 0);
    }
    long n = atol_(argv[1]);
    const char *path = argv[2];
    long first = 0, errs = 0;
    long t0 = now_ns();
    for (long i = 0; i < n; i++) {
        long fd = sc4(56, -100 /* AT_FDCWD */, (long) path, 0 /* O_RDONLY */, 0);
        if (i == 0) first = fd;
        if (fd >= 0) sc3(57, fd, 0, 0); else errs++;
    }
    long t1 = now_ns();
    out("lowbody: n="); outnum(n); out(" first_rc="); outnum(first); out(" errs="); outnum(errs);
    out(" total_us="); outnum((t1 - t0) / 1000);
    out(" per_op_ns="); outnum(n ? (t1 - t0) / n : 0); out("\n");
    sc3(221, (long) argv[4], (long) (argv + 4), (long) envp);   /* execve(PROG, ARGS, envp) */
    /* execve failed */
    out("lowbody: execve failed\n");
    sc3(94, 127, 0, 0);
}
