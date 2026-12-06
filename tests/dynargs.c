/* dynargs.c - glibc test program for tests/smoke.sh (issue #3 checks), aarch64 Linux only.
 * It prints one line per fact: exe=<readlinkat(/proc/self/exe)>, arg=<each argv entry>, env=<each environment entry>.
 * Freestanding: no libc calls. It is linked against libc.so.6 only so that ld.so maps libc, which the shim
 * (LD_PRELOAD) needs for its own imports.
 * Build: cc --target=aarch64-linux-gnu -O1 -fno-builtin -fno-stack-protector -ffreestanding -nostdlib -fuse-ld=lld
 *          -Wl,--dynamic-linker=/lib/ld-linux-aarch64.so.1 -Wl,--no-as-needed -o dynargs dynargs.c /path/libc.so.6
 */
static long sys4(long n, long a, long b, long c, long d) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    __asm__ volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}
static long slen(const char*s) {
    long n = 0;
    while (s[n]) n++;
    return n;
}
static void put(const char*s) {
    sys4(64, 1, (long) s, slen(s), 0);
}
__asm__(".text\n.global _start\n_start:\n mov x0, sp\n bl dynargs_main\n");
void dynargs_main(long*sp) __attribute__((noreturn, used));
void dynargs_main(long*sp) {
    long argc = sp[0];
    char**argv = (char**) (sp+1);
    char**envp = argv+argc+1;
    char buf[512];
    long n = sys4(78, -100, (long) "/proc/self/exe", (long) buf, sizeof buf);
    put("exe=");
    if (n > 0) sys4(64, 1, (long) buf, n, 0);
    put("\n");
    for (long i = 0; i<argc; i++) {
        put("arg=");
        put(argv[i]);
        put("\n");
    }
    for (char**e = envp; *e; e++) {
        put("env=");
        put(*e);
        put("\n");
    }
    sys4(94, 0, 0, 0, 0);
    for (;;) {
    }
}
