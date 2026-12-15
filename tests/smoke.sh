#!/usr/bin/env bash
# Smoke tests: no root, no network, no real rootfs needed.
# PRX_TEST_GLIBC_ROOTFS=DIR (a glibc rootfs, only read) also runs the proot-escape checks through
# the real loader; without it those checks are skipped. The shim cannot be preloaded into bionic
# (Termux) processes, so the shim-side checks need a glibc rootfs on any host.
set -eu
HERE="$(cd "$(dirname "$0")/.." && pwd)"
T="$HERE/tests/.tmp"
rm -rf "$T"; mkdir -p "$T/home"
# on exit (also after a failed check): stop the sleep helpers this run started, then the scratch dir.
# A pid is cleared as soon as the script has reaped it, so a reused pid is never signalled.
cleanup() {
  for p in "${KG_ALIVE:-}" "${KG_D:-}"; do
    if [ -n "$p" ]; then kill -KILL "$p" 2>/dev/null || true; fi
  done
  rm -rf "$T"
}
trap cleanup EXIT
if [ -x /usr/bin/env ]; then
  PRX="$HERE/prx"
else
  sed "1s|^#!/usr/bin/env bash|#!$(command -v bash)|" "$HERE/prx" > "$T/prx"
  chmod +x "$T/prx"
  ln -s "$HERE/src" "$T/src"
  PRX="$T/prx"
fi
export HOME="$T/home"
unset PRX_HOME XDG_DATA_HOME
# hermetic: never read the caller's rawsys.conf or inherit prx knobs from the caller's shell
export XDG_CONFIG_HOME="$T/xdg"
unset PRX_KEEP PRX_QEMU PRX_PROOT PRX_PROOT_FORCE PRX_PROOT_SKIP PROOT_TMP_DIR PRX_PROOT_ESCAPE
unset PRX_RAWSYS PRX_RAWSYS_PRESET PRX_SVCPATCH PRX_SVCPATCH_DEBUG
unset PRX_CHROMIUM_COMPAT PRX_CHROMIUM_FLAGS PRX_VIRT_DRM PRX_VIRT_DRM_DRIVER
pass=0 skp=0
ok()   { pass=$((pass+1)); echo "ok   - $1"; }
skip() { skp=$((skp+1)); echo "skip - $1"; }
fail() { echo "FAIL - $1" >&2; exit 1; }

bash -n "$PRX" && ok "bash -n prx"
[ "$("$PRX" --version)" = "prx $(sed -n 's/^PRX_VERSION=//p' "$PRX")" ] && ok "--version"
"$PRX" help | grep -q 'prx install NAME' && ok "help"
[ "$("$PRX" -V)" = "$("$PRX" --version)" ] && [ "$("$PRX" version)" = "$("$PRX" --version)" ] && ok "-V and version match --version"
for w in PRX_KEEP PRX_QEMU=pemu PEMU_JIT PRX_NO_ARGV0 PRX_DNS PRX_SRCDIR '\-\-sha256' '\-\-no-root-id' '\-\-no-seccomp' PRX_SECCOMP PRX_SHIM_CFLAGS '\-\-trace' '\-V' PRX_PROOT_ESCAPE proot-prx PRX_SVCPATCH PRX_RAWSYS PRX_RAWSYS_PRESET PRX_PROOT_FORCE PRX_CHROMIUM_COMPAT PRX_CHROMIUM_FLAGS PRX_VIRT_DRM; do
  "$PRX" help | grep -q -e "$w" || fail "help does not mention $w"
done
ok "help documents every option and environment variable"
for w in PRX_KEEP PEMU_JIT PRX_QEMU QEMU_CPU PRX_NO_ARGV0 PRX_DNS PRX_SRCDIR PRX_HOME PRX_PROOT_FORCE PRX_PROOT_NODEREF PRX_PROOT_TMP PRX_PROOT_ESCAPE PRX_SVCPATCH PRX_VIRT_DRM; do
  grep -q -e "$w" "$HERE/man/prx.1" || fail "man page does not mention $w"
done
ok "man page documents the environment variables"
lim="$(awk '/^\.SH LIMITATIONS/ {f=1; next} /^\.SH / {f=0} f' "$HERE/man/prx.1")"
echo "$lim" | grep -qF 'no\-root\-id' && echo "$lim" | grep -qF sudo && ok "man page LIMITATIONS: --no-root-id and sudo under proot" || fail "man page LIMITATIONS: --no-root-id and sudo under proot"
# the shim compiles standalone, with and without seccomp support
"${CC:-cc}" -fsyntax-only -w -ffreestanding "$HERE/src/prx.c" 2>/dev/null && ok "shim compiles standalone"
"${CC:-cc}" -fsyntax-only -Wall -Werror=implicit-function-declaration -Wno-unused-function -ffreestanding -DPRX_NO_SECCOMP "$HERE/src/prx.c" 2>/dev/null && ok "shim compiles with -DPRX_NO_SECCOMP"

# default data directory (XDG)
"$PRX" build >/dev/null 2>&1 || fail "prx build"
[ -f "$HOME/.local/share/prx/lib/libprx.so" ] && [ -x "$HOME/.local/share/prx/lib/ldpatch" ] && ok "build -> XDG dir"

# installed layout: bin/prx finds ../share/prx/src
D="$T/dest"
make -s -C "$HERE" install DESTDIR="$D" PREFIX=/usr >/dev/null
PRX_HOME="$T/ph" "$D/usr/bin/prx" build >/dev/null 2>&1 && [ -f "$T/ph/lib/libprx.so" ] && ok "installed layout finds sources"
ls "$D"/usr/share/prx/src/shim/*.h >/dev/null 2>&1 && ok "shim modules installed"
[ -f "$D/usr/share/man/man1/prx.1" ] && ok "manpage installed"

# name validation
if "$PRX" login ../evil 2>"$T/err"; then fail "path traversal accepted"; fi
grep -q 'Invalid container name' "$T/err" && ok "rejects invalid container name"

# install with checksum
mkdir -p "$T/fs/etc"; echo test > "$T/fs/etc/os-release"
tar -C "$T/fs" -czf "$T/fs.tar.gz" .
good="$(sha256sum "$T/fs.tar.gz" | cut -d' ' -f1)"
if "$PRX" install bad "$T/fs.tar.gz" --sha256 "$(printf '0%.0s' $(seq 64))" 2>"$T/err"; then fail "wrong checksum accepted"; fi
grep -q 'mismatch' "$T/err" && ok "wrong --sha256 is rejected"
[ ! -e "$HOME/.local/share/prx/rootfs/bad" ] && ok "nothing extracted on mismatch"
"$PRX" install t1 "$T/fs.tar.gz" --sha256 "$good" 2>&1 | grep -q 'SHA-256 verified' && ok "correct --sha256 accepted"
"$PRX" install t2 "$T/fs.tar.gz" 2>&1 | grep -q 'not verified' && ok "warns when no checksum given"
"$PRX" list | grep -qx t1 && ok "list"

# ---- 1.0.1 regression tests -------------------------------------------
# unknown option must not be run as a command
if "$PRX" login t1 --bogus 2>"$T/err"; then fail "unknown login option accepted"; fi
grep -q "Unknown option for 'login'" "$T/err" && ok "login rejects unknown option" || fail "login rejects unknown option"

# relative -w and relative guest bind path are rejected
if "$PRX" login t1 -w rel 2>"$T/err"; then fail "relative -w accepted"; fi
grep -q 'absolute' "$T/err" && ok "login rejects relative -w"
if "$PRX" login t1 -b "$T:rel" 2>"$T/err"; then fail "relative guest bind accepted"; fi
grep -q 'absolute' "$T/err" && ok "login rejects relative guest bind path"

# -e without KEY=VALUE must be an error (env would run the word as a program)
if "$PRX" login t1 -e FOO 2>"$T/err"; then fail "-e without '=' accepted"; fi
grep -q 'KEY=VALUE' "$T/err" && ok "login rejects -e without KEY=VALUE" || fail "login rejects -e without KEY=VALUE"
if "$PRX" login t1 -e 'A-B=1' 2>"$T/err"; then fail "-e with invalid name accepted"; fi
grep -q 'KEY=VALUE\|invalid variable name' "$T/err" && ok "login rejects -e with an invalid variable name" || fail "login rejects -e with an invalid variable name"

# bind validation: too long / ambiguous ':'
long="/$(printf 'x%.0s' $(seq 1 1100))"
if "$PRX" login t1 -b "$T:$long" 2>"$T/err"; then fail "overlong bind accepted"; fi
grep -q 'too long' "$T/err" && ok "overlong --bind is rejected, not silently dropped" || fail "overlong --bind is rejected, not silently dropped"
if "$PRX" login t1 -b "$T:/a:/b" 2>"$T/err"; then fail "ambiguous bind accepted"; fi
grep -q "must not contain ':'" "$T/err" && ok "ambiguous ':' in --bind is rejected" || fail "ambiguous ':' in --bind is rejected"
# DNS list: valid IPv4/IPv6 survive, junk is dropped, '%' is never used as a printf format
PRX_DNS='1.2.3.4%s,5.6.7.8,2001:db8::1,999.1.1.1,fe80::1%eth0,[2606:4700:4700::1111],::ffff:1.2.3.4' "$PRX" install t4 "$T/fs.tar.gz" --sha256 "$good" >/dev/null 2>"$T/err"
rc4="$HOME/.local/share/prx/rootfs/t4/etc/resolv.conf"
want4="$(printf 'nameserver 5.6.7.8\nnameserver 2001:db8::1\nnameserver 2606:4700:4700::1111\nnameserver ::ffff:1.2.3.4')"
[ "$(cat "$rc4")" = "$want4" ] && ok "PRX_DNS keeps valid IPv4 and IPv6" || fail "PRX_DNS keeps valid IPv4 and IPv6"
grep -q "ignoring invalid DNS server '1.2.3.4%s'" "$T/err" && grep -q "ignoring invalid DNS server '999.1.1.1'" "$T/err" && ok "invalid DNS entries are reported" || fail "invalid DNS entries are reported"
grep -q 'zone addresses are not supported' "$T/err" && ok "scoped IPv6 DNS entry is reported" || fail "scoped IPv6 DNS entry is reported"
"$PRX" remove t4 >/dev/null 2>&1
CCB="$(command -v "${CC:-cc}" || command -v cc || command -v gcc || command -v clang || true)"
GLIBC_HOST=0
if [ -n "$CCB" ] && printf 'extern int *__errno_location(void); int main(void){return !__errno_location();}\n' | "$CCB" -x c - -o "$T/glchk" 2>/dev/null; then
  GLIBC_HOST=1; rm -f "$T/glchk"
fi
# shim: groups with >32 members, >48 KiB passwd/group, IPv6 literal parsing
if [ "$GLIBC_HOST" = 1 ]; then
mkdir -p "$T/shimroot/etc"
awk 'BEGIN {
  print "root:x:0:"
  for (i = 0; i < 3000; i++) printf "filler%d:x:%d:a,b\n", i, 2000 + i
  printf "big:x:5000:"
  for (i = 0; i < 300; i++) printf "%suser%d", (i ? "," : ""), i
  print ""
  print "last:x:5001:u1"
}' > "$T/shimroot/etc/group"
awk 'BEGIN {
  g = sprintf("%40s", ""); gsub(/ /, "G", g)
  for (i = 0; i < 2500; i++) printf "u%d:x:%d:%d:%s:/home/u%d:/bin/sh\n", i, 10000 + i, 10000 + i, g, i
  print "lastuser:x:99999:99999:Last:/home/last:/bin/bash"
}' > "$T/shimroot/etc/passwd"
if "$CCB" -w -o "$T/shim_unit" "$HERE/tests/shim_unit.c" 2>"$T/err" && "$T/shim_unit" "$T/shimroot" >"$T/shim_unit.out"; then
  ok "shim: >32 group members, >48 KiB passwd/group, IPv6 literals"
else
  cat "$T/err" >&2
  [ -s "$T/shim_unit.out" ] && cat "$T/shim_unit.out" >&2
  fail "shim: >32 group members, >48 KiB passwd/group, IPv6 literals"
fi
# kill_guard on the host (no rootfs needed): its rules and the kill/tgkill/tkill/sigqueue hooks, against a process in
# its own session (the victim) and a pid that has exited (ESRCH passes through)
setsid sleep 300 & KG_ALIVE=$!
sh -c 'exit 0' & KG_DEAD=$!; wait "$KG_DEAD" 2>/dev/null || true
{ printf '#include "%s/src/prx.c"\n' "$HERE"; cat <<'EOF'
extern int printf(const char*, ...);
static int bad;
#define CHK(c, msg) do { if (c) printf("ok   - %s\n", msg); else { printf("FAIL - %s\n", msg); bad++; } } while (0)
static long num(const char*s) { long v = 0; while (*s >= '0' && *s <= '9') v = v*10 + (*s++ - '0'); return v; }
int main(int argc, char**argv) {
    long alive, dead, self = (long) sc(N_getpid, 0, 0, 0, 0, 0, 0);
    if (argc < 3) return 255;
    alive = num(argv[1]);
    dead = num(argv[2]);
    CHK(kg_pid_ok(-1, 0) == 0, "kill(-1, 0) is refused");
    CHK(kg_pid_ok(-1, 15) == 0, "kill(-1, SIGTERM) is refused");
    CHK(kg_pid_ok(0, 15) == 1, "kill(0, SIGTERM) is allowed");
    CHK(kg_proc_ok(self, 15) == 1, "kill(self, SIGTERM) is allowed");
    CHK(kg_proc_ok(alive, 0) == 1, "signal 0 to a host process of another session is allowed");
    CHK(kg_proc_ok(alive, 15) == 0, "SIGTERM to a host process of another session is refused");
    CHK(kg_pid_ok(-alive, 15) == 0, "killpg of another session's group is refused");
    CHK(kg_proc_ok(dead, 15) == 1, "a pid that has exited passes (the kernel answers ESRCH)");
    g_kill_all = 1;
    CHK(kg_check("kill", -1, -1, 15) == 1, "PRX_ALLOW_KILL_ALL=1 lets kill(-1) through");
    g_kill_all = 0;
    CHK(tgkill((int) self, (int) self, 0) == 0, "tgkill to self with signal 0 is allowed");
    CHK(tgkill((int) alive, (int) alive, 15) == -1 && geterr() == EPERM, "tgkill to a host process is refused with EPERM");
    CHK(sigqueue((int) alive, 15, 0) == -1 && geterr() == EPERM, "sigqueue to a host process is refused with EPERM");
    CHK(syscall(N_kill, alive, 15L) == -1 && geterr() == EPERM, "raw kill syscall to a host process is refused with EPERM");
    CHK(syscall(N_tgkill, alive, alive, 15L) == -1 && geterr() == EPERM, "raw tgkill syscall to a host process is refused with EPERM");
    CHK(syscall(N_tkill, alive, 15L) == -1 && geterr() == EPERM, "raw tkill syscall to a host process is refused with EPERM");
    CHK(syscall(N_tkill, self, 0L) == 0, "raw tkill to self with signal 0 is allowed");
    return bad;
}
EOF
} > "$T/kg_unit.c"
if "$CCB" -w -o "$T/kg_unit" "$T/kg_unit.c" 2>"$T/kg.err" && "$T/kg_unit" "$KG_ALIVE" "$KG_DEAD" > "$T/kg.out" 2>>"$T/kg.err"; then
  ok "kill_guard (host side): pid, group and hook rules, PRX_ALLOW_KILL_ALL, raw syscalls"
else
  cat "$T/kg.out" "$T/kg.err" >&2; fail "kill_guard (host side): pid, group and hook rules, PRX_ALLOW_KILL_ALL, raw syscalls"
fi
kill -0 "$KG_ALIVE" 2>/dev/null && ok "kill_guard (host side): the victim process is still alive" || fail "kill_guard (host side): the victim process was signalled"
kill -KILL "$KG_ALIVE" 2>/dev/null || true; wait "$KG_ALIVE" 2>/dev/null || true; KG_ALIVE=""
else
  skip "shim_unit: skipped (non-glibc host libc)"
fi

# rootfs symlinks must not redirect writes to the host
mkdir -p "$T/fs2/etc/pam.d" "$T/fs2/var/lib/dbus" "$T/decoy"
echo keep > "$T/decoy/machine-id"; echo keep > "$T/decoy/pam-sudo"
ln -s "$T/decoy/machine-id" "$T/fs2/var/lib/dbus/machine-id"
ln -s "$T/decoy/pam-sudo"   "$T/fs2/etc/pam.d/sudo"
tar -C "$T/fs2" -czf "$T/fs2.tar.gz" .
"$PRX" install t3 "$T/fs2.tar.gz" >/dev/null 2>&1 || fail "install t3"
"$PRX" login t3 >/dev/null 2>&1 || true      # stops at 'loader not found', after the writes
[ "$(cat "$T/decoy/machine-id")" = keep ] && [ "$(cat "$T/decoy/pam-sudo")" = keep ] && ok "rootfs symlinks cannot redirect writes to the host" || fail "rootfs symlinks cannot redirect writes to the host"
grep -q pam_permit "$HOME/.local/share/prx/rootfs/t3$T/decoy/pam-sudo" && ok "write landed inside the rootfs instead" || fail "write landed inside the rootfs instead"
"$PRX" remove t3 >/dev/null 2>&1

# shim: sched_getaffinity errors and long bind paths
SHIMSO="$HOME/.local/share/prx/lib/libprx.so"
if [ "$GLIBC_HOST" = 1 ] && [ -f "$SHIMSO" ]; then
cat > "$T/aff.c" <<'CEOF'
#define _GNU_SOURCE
#include <sched.h>
#include <stdio.h>
#include <errno.h>
int main(void) {
    cpu_set_t s; unsigned char b[1];
    int r = sched_getaffinity(999999, sizeof s, &s);
    printf("pid invalid: r=%d errno=%d\n", r, errno);
    errno = 0;
    r = sched_getaffinity(0, 1, (cpu_set_t *) b);
    printf("buf 1 byte: r=%d errno=%d\n", r, errno);
    return 0;
}
CEOF
"$CCB" -o "$T/aff" "$T/aff.c"
out="$(env -i PRX_ROOTFS="$T/fs" PRX_SHIM="$SHIMSO" LD_PRELOAD="$SHIMSO" "$T/aff")"
echo "$out" | grep -q 'pid invalid: r=-1 errno=3' && ok "sched_getaffinity reports ESRCH" || fail "sched_getaffinity reports ESRCH"
echo "$out" | grep -q 'buf 1 byte: r=-1 errno=22' && ok "sched_getaffinity reports EINVAL" || fail "sched_getaffinity reports EINVAL"
# seccomp module: the guest cannot replace the SIGSYS handler, unless it is switched off
cat > "$T/sg.c" <<'CEOF'
#include <signal.h>
#include <stdio.h>
static void h(int s) { (void) s; }
int main(void) {
    struct sigaction a = {0}, o = {0};
    a.sa_handler = h;
    sigaction(SIGSYS, &a, 0);
    sigaction(SIGSYS, 0, &o);
    puts(o.sa_handler == h ? "guest-handler" : "shim-handler");
    return 0;
}
CEOF
"$CCB" -o "$T/sg" "$T/sg.c"
out="$(env -i PRX_ROOTFS="$T/fs" PRX_SHIM="$SHIMSO" LD_PRELOAD="$SHIMSO" "$T/sg")"
[ "$out" = shim-handler ] && ok "seccomp module: guest cannot replace SIGSYS handler" || fail "seccomp module: guest cannot replace SIGSYS handler"
out="$(env -i PRX_ROOTFS="$T/fs" PRX_SHIM="$SHIMSO" LD_PRELOAD="$SHIMSO" PRX_SECCOMP=0 "$T/sg")"
[ "$out" = guest-handler ] && ok "PRX_SECCOMP=0 leaves SIGSYS to the guest" || fail "PRX_SECCOMP=0 leaves SIGSYS to the guest"
bd="$T/lb"; while [ "${#bd}" -lt 400 ]; do bd="$bd/$(printf 'b%.0s' $(seq 1 60))"; done
mkdir -p "$bd"; echo bound > "$bd/f"
[ "$(env -i PRX_ROOTFS="$T/fs" PRX_SHIM="$SHIMSO" LD_PRELOAD="$SHIMSO" PRX_BIND="$bd" "$(command -v cat)" "$bd/f" 2>/dev/null)" = bound ] && ok "bind path > 159 bytes works" || fail "bind path > 159 bytes works"
# passwd lookups follow rootfs symlinks inside the rootfs, never out of it
cat > "$T/pw.c" <<'CEOF'
#include <pwd.h>
#include <stdio.h>
int main(int c, char **v) {
    struct passwd *p = c > 1 ? getpwnam(v[1]) : 0;
    puts(p ? p->pw_name : "(null)");
    return 0;
}
CEOF
"$CCB" -o "$T/pw" "$T/pw.c"
mkdir -p "$T/fsl/etc" "$T/fsl2/etc" "$T/fsl2/data"
echo 'hostonly:x:4242:4242::/h:/bin/sh' > "$T/hostpw"
ln -s "$T/hostpw" "$T/fsl/etc/passwd"
echo 'insider:x:4343:4343::/h:/bin/sh' > "$T/fsl2/data/pw"
ln -s ../data/pw "$T/fsl2/etc/passwd"
[ "$(env -i PRX_ROOTFS="$T/fsl" PRX_SHIM="$SHIMSO" LD_PRELOAD="$SHIMSO" "$T/pw" hostonly)" = "(null)" ] && ok "absolute /etc/passwd symlink cannot reach host files" || fail "absolute /etc/passwd symlink cannot reach host files"
[ "$(env -i PRX_ROOTFS="$T/fsl2" PRX_SHIM="$SHIMSO" LD_PRELOAD="$SHIMSO" "$T/pw" insider)" = "insider" ] && ok "relative /etc/passwd symlink inside the rootfs works" || fail "relative /etc/passwd symlink inside the rootfs works"
else
skip "shim: host LD_PRELOAD tests skipped (non-glibc host libc)"
fi
# ldpatch writes atomically: no temp file is left behind, also on failure
LDP="$HOME/.local/share/prx/lib/ldpatch"
if [ -x "$LDP" ]; then
cp "$(command -v cat)" "$T/ldin"
"$LDP" "$T/ldin" "$T/ldout" >/dev/null && [ -x "$T/ldout" ] && cmp -s "$T/ldin" "$T/ldout" && ok "ldpatch output written and executable" || fail "ldpatch output written and executable"
if "$LDP" "$T/ldin" "$T/nodir/out" 2>/dev/null; then fail "ldpatch ignored a write error"; fi
found=0
for f in "$T"/ldout.tmp.* "$T"/nodir; do
    if [ -e "$f" ]; then found=1; break; fi
done
if [ "$found" -eq 1 ]; then fail "ldpatch left a temp file"; else ok "ldpatch leaves no temp file behind"; fi
fi
# ------------------------------------------------------------------------

# ---- i386 guest: qemu-user only, never native ---------------------------
mkdir -p "$T/fs386/lib" "$T/fs386/bin" "$T/fs386/etc"
: > "$T/fs386/lib/ld-linux.so.2"; chmod +x "$T/fs386/lib/ld-linux.so.2"
printf '#!/bin/sh\n' > "$T/fs386/bin/sh"; chmod +x "$T/fs386/bin/sh"
tar -C "$T/fs386" -czf "$T/fs386.tar.gz" .
"$PRX" install i3 "$T/fs386.tar.gz" >/dev/null 2>&1
if PRX_QEMU=/nonexistent "$PRX" login i3 -- true 2>"$T/err"; then fail "i386 rootfs ran without qemu"; fi
grep -q 'is i386 but this host is .*qemu-i386 was not found' "$T/err" && ok "i386 rootfs requires qemu-i386 (no native mode)" || fail "i386 rootfs requires qemu-i386 (no native mode)"
cat > "$T/qstub" <<'QEOF'
#!/bin/sh
case "$*" in *--help*) echo "  --argv0 STRING"; exit 0;; esac
echo "ARGS: $*"
echo "SETENV: $QEMU_SET_ENV"
QEOF
chmod +x "$T/qstub"
if PRX_QEMU="$T/qstub" "$PRX" login i3 -- true >"$T/o386" 2>"$T/e386"; then
if grep -q 'Guest shim built' "$T/e386"; then
grep -q 'ld-linux.so.2 --library-path' "$T/o386" && grep -q 'i386-linux-gnu' "$T/o386" && ok "i386 guest launched through qemu with its own loader" || fail "i386 guest launched through qemu with its own loader"
grep -q 'SETENV: LD_PRELOAD=.*libprx-i386.so' "$T/o386" && ok "i386 shim preloaded via QEMU_SET_ENV" || fail "i386 shim preloaded via QEMU_SET_ENV"
if command -v file >/dev/null 2>&1; then file -L "$HOME/.local/share/prx/lib/libprx-i386.so" | grep -qE 'ELF 32-bit.*(80386|i386)' && ok "i386 shim is an ELF32 Intel 80386 object" || fail "i386 shim is an ELF32 Intel 80386 object"; fi
else skip "i386 shim build skipped (no 32-bit capable compiler)"; fi
else grep -q 'Cross-compiling the shim for i386 needs' "$T/e386" && skip "i386 shim build skipped (no 32-bit capable compiler)" || fail "i386 login with stub qemu"; fi
"$PRX" remove i3 >/dev/null 2>&1
# raw i386 syscall layer, run natively (needs gcc -m32 and a kernel that runs 32-bit binaries)
r386=skip
if gcc -m32 -O1 -static -nostdlib -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -no-pie -Wl,--unresolved-symbols=ignore-all -o "$T/shim_i386" "$HERE/tests/shim_i386.c" 2>/dev/null; then
r386="$("$T/shim_i386" 2>&1 </dev/null || true)"
fi
case "$r386" in
*"RESULT PASS"*) ok "i386 shim: syscalls, stat64/time64 layout, pread64, 64-bit div" ;;
*"RESULT FAIL"*|*FAIL*) echo "$r386" >&2; fail "i386 shim native test" ;;
*) skip "i386 shim native test skipped (no gcc -m32 or no 32-bit execution)" ;;
esac

# shim: libc calls that read config files internally must see the guest's files
if [ "$GLIBC_HOST" = 1 ] && [ -f "${SHIMSO:-}" ]; then
FR="$T/fsroot"; mkdir -p "$FR/etc" "$FR/dev/shm" "$FR/tmp"
printf 'prxsvc 4242/tcp prxalias\n' > "$FR/etc/services"; printf 'prxproto 250 PRXP\n' > "$FR/etc/protocols"
printf '10.9.8.7 prxhost\n127.0.0.1 localhost\n' > "$FR/etc/hosts"; printf 'prxdev /m ext4 rw 0 0\n' > "$FR/etc/mtab"
: > "$FR/etc/prxmarker"; chmod 1777 "$FR/dev/shm" "$FR/tmp"
if "$CCB" -w -o "$T/shim_fs" "$HERE/tests/shim_fs.c" 2>"$T/err"; then
env -i PRX_ROOTFS="$FR" PRX_SHIM="$SHIMSO" PRX_SECCOMP=0 LD_PRELOAD="$SHIMSO" "$T/shim_fs" "$FR" && ok "shim: services/protocols, hosts_r, shm_open, mkostemps, ftok, setmntent, scandirat use the guest's files" || fail "shim: guest file lookups (status $?)"
else cat "$T/err" >&2; fail "shim_fs test compiles"; fi
else
skip "shim_fs: skipped (non-glibc host libc)"
fi

# watcher: event-driven pipe EOF, zero polling, zero FD leak, SIGKILL reap, concurrent isolation, PRX_KEEP=1
if [ -f "${SHIMSO:-}" ]; then
mkdir -p "$T/fsw/lib" "$T/fsw/bin" "$T/fsw/etc"
: > "$T/fsw/lib/ld-linux.so.2"
printf '#!/bin/sh\n' > "$T/fsw/bin/sh"
chmod +x "$T/fsw/lib/ld-linux.so.2" "$T/fsw/bin/sh"
tar -C "$T/fsw" -czf "$T/fsw.tar.gz" .
"$PRX" install tw "$T/fsw.tar.gz" >/dev/null 2>&1 || fail "install tw"
cp "$SHIMSO" "$HOME/.local/share/prx/lib/libprx-i386.so"
touch "$HOME/.local/share/prx/lib/libprx-i386.so"
cat > "$T/wstub" <<WEOF
#!$(command -v bash)
export PATH="$PATH"
case "\$*" in *--help*) echo "  --argv0 STRING"; exit 0;; esac
mode="\${!#}"
case "\$mode" in
fds)
  for p in /proc/\$\$/fd/*; do
    fd="\${p##*/}"
    if [ "\$fd" -ge 3 ] 2>/dev/null && [ -e "\$p" ]; then echo "\$fd"; fi
  done
  ;;
rc42) exit 42 ;;
hold)
  setsid sleep 30 </dev/null >/dev/null 2>&1 &
  c=\$!
  printf '%s %s\n' "\$\$" "\$c"
  exec sleep 30
  ;;
keep)
  setsid sleep 30 </dev/null >/dev/null 2>&1 &
  printf '%s\n' "\$!"
  ;;
stderr)
  echo "guest-stderr-ok" >&2
  ;;
env)
  printf 'PRX_BIND=%s\n' "\${PRX_BIND:-}"
  ;;
esac
WEOF
chmod +x "$T/wstub"

base_fds="$("$T/wstub" fds | sort -n)"
prx_fds="$(PRX_QEMU="$T/wstub" "$PRX" login tw -- fds | sort -n)"
[ "$prx_fds" = "$base_fds" ] && ok "watcher: no FD leaked to guest" || fail "watcher: FD leaked to guest ($prx_fds vs $base_fds)"

base_fd9="$( ( exec 9</dev/null; "$T/wstub" fds ) | sort -n )"
prx_fd9="$( ( exec 9</dev/null; PRX_QEMU="$T/wstub" "$PRX" login tw -- fds ) | sort -n )"
[ "$prx_fd9" = "$base_fd9" ] && ok "watcher: caller FD preserved with zero extra FDs" || fail "watcher: caller FD mismatch ($prx_fd9 vs $base_fd9)"

rcw=0
PRX_QEMU="$T/wstub" "$PRX" login tw -- rc42 >/dev/null 2>&1 || rcw=$?
[ "$rcw" = 42 ] && ok "watcher: normal exit preserves exit status" || fail "watcher: normal exit status $rcw"

PRX_QEMU="$T/wstub" "$PRX" login tw -- hold >"$T/holdA.out" 2>"$T/holdA.err" &
prxA=$!
gpidA="" cpidA=""
for _ in $(seq 1 40); do
  if [ -s "$T/holdA.out" ]; then read -r gpidA cpidA < "$T/holdA.out" || true; fi
  [ -n "$cpidA" ] && break
  sleep 0.05
done
[ -n "$gpidA" ] && [ -n "$cpidA" ] || fail "watcher: session A failed to start"
wpidA=""
for _ in $(seq 1 20); do
  for stf in /proc/[0-9]*/stat; do
    read -r stline < "$stf" 2>/dev/null || continue
    stpid="${stline%% *}"
    strest="${stline##*) }"
    read -r _ stppid _ <<< "$strest" || continue
    if [ "$stppid" = "$prxA" ] && [ "$stpid" != "$gpidA" ]; then
      wpidA="$stpid"; break 2
    fi
  done
  sleep 0.05
done
[ -n "$wpidA" ] || fail "watcher: could not locate watcher process"
sleep 0.3
sw1="$(awk '/^(voluntary|nonvoluntary)_ctxt_switches:/ {s+=$2} END {print s+0}' "/proc/$wpidA/status" 2>/dev/null || echo -1)"
wkids=0
for stf in /proc/[0-9]*/stat; do
  read -r stline < "$stf" 2>/dev/null || continue
  strest="${stline##*) }"
  read -r _ stppid _ <<< "$strest" || continue
  if [ "$stppid" = "$wpidA" ]; then wkids=$((wkids+1)); fi
done
sleep 2.2
sw2="$(awk '/^(voluntary|nonvoluntary)_ctxt_switches:/ {s+=$2} END {print s+0}' "/proc/$wpidA/status" 2>/dev/null || echo -2)"
[ "$wkids" -eq 0 ] && [ "$sw1" -ge 0 ] && [ "$sw1" = "$sw2" ] && ok "watcher: zero polling and zero child forks while idle ($sw1 == $sw2)" || fail "watcher: polling detected (kids=$wkids sw1=$sw1 sw2=$sw2)"

PRX_QEMU="$T/wstub" "$PRX" login tw -- hold >"$T/holdB.out" 2>"$T/holdB.err" &
prxB=$!
gpidB="" cpidB=""
for _ in $(seq 1 40); do
  if [ -s "$T/holdB.out" ]; then read -r gpidB cpidB < "$T/holdB.out" || true; fi
  [ -n "$cpidB" ] && break
  sleep 0.05
done
[ -n "$gpidB" ] && [ -n "$cpidB" ] || fail "watcher: session B failed to start"

kill -KILL "$prxA" 2>/dev/null || true
wait "$prxA" 2>/dev/null || true
reapedA=0
for _ in $(seq 1 30); do
  if ! kill -0 "$cpidA" 2>/dev/null && ! kill -0 "$wpidA" 2>/dev/null; then
    reapedA=1; break
  fi
  sleep 0.05
done
[ "$reapedA" = 1 ] && ok "watcher: SIGKILL reaps session A setsid child quickly" || fail "watcher: session A child survived SIGKILL ($cpidA)"
kill -0 "$prxB" 2>/dev/null && kill -0 "$cpidB" 2>/dev/null && ok "watcher: concurrent session B stays isolated" || fail "watcher: concurrent session B was killed"

kill -KILL "$prxB" 2>/dev/null || true
wait "$prxB" 2>/dev/null || true
reapedB=0
for _ in $(seq 1 30); do
  if ! kill -0 "$cpidB" 2>/dev/null; then reapedB=1; break; fi
  sleep 0.05
done
[ "$reapedB" = 1 ] && ok "watcher: session B child reaped on SIGKILL" || fail "watcher: session B child survived SIGKILL ($cpidB)"

kpid="$(PRX_KEEP=1 PRX_QEMU="$T/wstub" "$PRX" login tw -- keep)"
[ -n "$kpid" ] && kill -0 "$kpid" 2>/dev/null && ok "watcher: PRX_KEEP=1 leaves guest child running" || fail "watcher: PRX_KEEP=1 did not preserve child"
kill -KILL "$kpid" 2>/dev/null || true

leftover_fifo=0
for f in "${TMPDIR:-/tmp}"/.prx-watch.* /tmp/.prx-watch.* "$HOME/.local/share/prx/lib"/.prx-watch.*; do
  if [ -e "$f" ]; then leftover_fifo=1; fi
done
[ "$leftover_fifo" -eq 0 ] && ok "watcher: no leftover FIFO artifacts" || fail "watcher: leftover FIFO artifacts found"

serr="$(PRX_QEMU="$T/wstub" "$PRX" login tw -- stderr 2>&1 >/dev/null)"
echo "$serr" | grep -qx "guest-stderr-ok" && ok "watcher: guest stderr preserved (no permanent fd 2 redirect)" || fail "watcher: guest stderr lost ($serr)"

# file bind creates regular file (not dir) and resolves host symlinks
echo "fbind" > "$T/hostfile"
ln -s "$T/hostfile" "$T/hostlink"
real_hostfile="$(readlink -f "$T/hostfile")"
fbind_env="$(PRX_QEMU="$T/wstub" "$PRX" login tw -b "$T/hostfile:/etc/testfile" -b "$T/hostlink:/etc/testlink" -- env)"
[ -f "$HOME/.local/share/prx/rootfs/tw/etc/testfile" ] && [ ! -d "$HOME/.local/share/prx/rootfs/tw/etc/testfile" ] && ok "file bind creates regular file in rootfs" || fail "file bind did not create regular file"
echo "$fbind_env" | grep -q "/etc/testlink=$real_hostfile" && ok "bind resolves host symlink via readlink -f" || fail "bind did not resolve host symlink ($fbind_env)"

# PRX_OPEN_AUTO auto-bind, deduplication, and opt-out
if command -v python3 >/dev/null 2>&1; then
  mkdir -p "$T/open"
  python3 -c "import socket, sys; s=socket.socket(socket.AF_UNIX); s.bind(sys.argv[1]); s.close()" "$T/open/socket"
  if [ -S "$T/open/socket" ]; then
    open_env="$(PRX_OPEN_SOCK_DIR="$T/open" PRX_QEMU="$T/wstub" "$PRX" login tw -- env)"
    echo "$open_env" | grep -q "/tmp/prx-open=$T/open" && echo "$open_env" | grep -q "/tmp/xdg/prx-open=$T/open" && ok "PRX_OPEN_AUTO binds /tmp/prx-open and /tmp/xdg/prx-open" || fail "PRX_OPEN_AUTO missing bind ($open_env)"
    open_dedup="$(PRX_OPEN_SOCK_DIR="$T/open" PRX_QEMU="$T/wstub" "$PRX" login tw -b "$T/open:/tmp/prx-open" -- env)"
    cnt_open="$(echo "$open_dedup" | grep -o '/tmp/prx-open=' | wc -l)"
    [ "$cnt_open" -eq 1 ] && echo "$open_dedup" | grep -q "/tmp/xdg/prx-open=$T/open" && ok "PRX_OPEN_AUTO deduplicates existing /tmp/prx-open bind" || fail "PRX_OPEN_AUTO dedup failed ($open_dedup)"
    open_off="$(PRX_OPEN_AUTO=0 PRX_OPEN_SOCK_DIR="$T/open" PRX_QEMU="$T/wstub" "$PRX" login tw -- env)"
    if echo "$open_off" | grep -q "/tmp/prx-open"; then fail "PRX_OPEN_AUTO=0 still bound socket ($open_off)"; else ok "PRX_OPEN_AUTO=0 disables auto-bind"; fi
  fi
fi

# PRX_PROOT error handling for nonexistent executable
if PRX_PROOT="$T/no-such-proot" "$PRX" login t1 -- true 2>"$T/err"; then fail "nonexistent PRX_PROOT accepted"; fi
grep -q "PRX_PROOT executable not found" "$T/err" && ok "PRX_PROOT rejects nonexistent executable" || fail "PRX_PROOT rejects nonexistent executable"

"$PRX" remove tw >/dev/null 2>&1
fi

# ---- proot contract: PRX_PROOT_NODEREF, PRX_PROOT_TMP, -e PRX_PROOT_FORCE merge ----
# prx builds the launch environment and then runs it. These checks read the words it hands
# to 'env -i' (bash -x). The loader of each rootfs is a file that cannot be executed, so the
# launch fails at once and no guest code runs.
SH_BIN="$(command -v sh)"
PRESET='bun:uv:uvx:ruff:mise'
mkdir -p "$T/mock" "$T/xdg/prx" "$T/tmpx" "$T/ptd"
mkmock() {  # FILE LINE...: stand-in proot whose --help prints the given lines
  local f="$1"; shift
  {
    printf '#!%s\n' "$SH_BIN"
    printf '%s\n' "cat <<'HELP'" "$@" HELP
  } > "$f"
  chmod +x "$f"
}
mkroot() {  # NAME LOADER...: rootfs with loaders that cannot run
  local r="$HOME/.local/share/prx/rootfs/$1" l
  shift
  mkdir -p "$r/lib" "$r/bin" "$r/root"
  for l in "$@"; do printf 'stub\n' > "$r/lib/$l"; done
  printf '#!%s\n' "$SH_BIN" > "$r/bin/sh"; chmod +x "$r/bin/sh"
}
nlaunch() {  # NAME PROOT [login options]: the words prx passes to 'env -i' for one launch
  local n="$1" pr="$2"; shift 2
  PRX_PROOT="$pr" PRX_OPEN_AUTO=0 bash -x "$PRX" login "$n" --no-seccomp "$@" -- true 2>&1 >/dev/null \
    | { grep -F ' env -i ' || true; } | tr ' ' '\n'
}
mkmock "$T/mock/proot-nd" "proot 5.1.107.101 (mock)" "  -b *host_path*:*guest_location!*  bind, no dereference" "  ! character: a trailing ! disables dereferencing"
mkmock "$T/mock/proot-bang" "proot 5.1.107.101 (mock)" "  ! character: a trailing ! disables dereferencing"
mkmock "$T/mock/proot-plain" "proot 5.1.107.101 (mock)" "  -b *host_path*:*guest_location*  bind host_path to guest_location"
mkroot pn ld-linux-x86-64.so.2 ld-linux-aarch64.so.1

w="$(nlaunch pn "$T/mock/proot-nd")"
if echo "$w" | grep -qxF 'PRX_PROOT_NODEREF=1'; then ok "PRX_PROOT_NODEREF=1 when proot --help shows guest_location!"; else fail "PRX_PROOT_NODEREF=1 when proot --help shows guest_location! ($w)"; fi
w="$(nlaunch pn "$T/mock/proot-bang")"
if echo "$w" | grep -qxF 'PRX_PROOT_NODEREF=1'; then ok "PRX_PROOT_NODEREF=1 when proot --help shows '! character'"; else fail "PRX_PROOT_NODEREF=1 when proot --help shows '! character' ($w)"; fi
w="$(nlaunch pn "$T/mock/proot-plain")"
if echo "$w" | grep -qE '^PRX_PROOT=' && ! echo "$w" | grep -q '^PRX_PROOT_NODEREF='; then ok "PRX_PROOT_NODEREF unset for an upstream-style proot"; else fail "PRX_PROOT_NODEREF unset for an upstream-style proot ($w)"; fi

w="$(TMPDIR="$T/tmpx" nlaunch pn "$T/mock/proot-plain")"
if echo "$w" | grep -qxF "PRX_PROOT_TMP=$T/tmpx"; then ok "PRX_PROOT_TMP passed with proot (from TMPDIR)"; else fail "PRX_PROOT_TMP passed with proot (from TMPDIR) ($w)"; fi
w="$(PROOT_TMP_DIR="$T/ptd" TMPDIR="$T/tmpx" nlaunch pn "$T/mock/proot-nd")"
if echo "$w" | grep -qxF "PRX_PROOT_TMP=$T/ptd"; then ok "PROOT_TMP_DIR takes precedence for PRX_PROOT_TMP"; else fail "PROOT_TMP_DIR takes precedence for PRX_PROOT_TMP ($w)"; fi
w="$(TMPDIR="$T/tmpx" nlaunch pn "$T/mock/proot-nd" --no-proot-fallback)"
if echo "$w" | grep -qxF "PRX_PROOT_TMP=$T/tmpx"; then ok "PRX_PROOT_TMP passed under --no-proot-fallback"; else fail "PRX_PROOT_TMP passed under --no-proot-fallback ($w)"; fi
if echo "$w" | grep -qE '^PRX_PROOT(_NODEREF)?='; then fail "--no-proot-fallback still sets proot variables ($w)"; else ok "--no-proot-fallback sets no proot variables"; fi

# PRX=1 and the default guest PATH (issue #14): PRX=1 is exported, $HOME/.local/bin leads PATH (non-login shells
# do not read ~/.bashrc), and -e comes after the defaults so it wins (the last word of a name is the value)
DEF_PATH='PATH=/root/.local/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin'
w="$(nlaunch pn "$T/mock/proot-plain")"
if [ "$(echo "$w" | grep '^PRX=' | tail -n 1)" = PRX=1 ] && echo "$w" | grep -qxF "$DEF_PATH"; then ok "login exports PRX=1 and the default guest PATH leads with /root/.local/bin"; else fail "login exports PRX=1 and the default guest PATH leads with /root/.local/bin ($w)"; fi
w="$(nlaunch pn "$T/mock/proot-plain" -e PRX=0 -e PATH=/custom/bin)"
if [ "$(echo "$w" | grep '^PRX=' | tail -n 1)" = PRX=0 ]; then ok "-e PRX=0 overrides the default PRX=1"; else fail "-e PRX=0 overrides the default PRX=1 ($w)"; fi
if [ "$(echo "$w" | grep '^PATH=' | tail -n 1)" = PATH=/custom/bin ]; then ok "-e PATH=/custom/bin overrides the default guest PATH"; else fail "-e PATH=/custom/bin overrides the default guest PATH ($w)"; fi

# QEMU sessions run the guest through qemu, not proot: no proot variables at all
mkroot pq ld-linux.so.2
printf '#!%s\nexit 0\n' "$SH_BIN" > "$T/qstub"; chmod +x "$T/qstub"
cp "$SHIMSO" "$HOME/.local/share/prx/lib/libprx-i386.so"
w="$(PRX_QEMU="$T/qstub" TMPDIR="$T/tmpx" nlaunch pq "$T/mock/proot-nd")"
if echo "$w" | grep -q '^PRX_QEMU=' && ! echo "$w" | grep -qE '^PRX_PROOT(_TMP|_NODEREF|_FORCE)?='; then ok "QEMU session gets no proot variables"; else fail "QEMU session gets no proot variables ($w)"; fi
# rawsys.conf (CRLF and comment lines included)
printf '%s\n' '# user list' '' '  confentry   # trailing comment' > "$T/xdg/prx/rawsys.conf"
printf 'crentry\r\n' >> "$T/xdg/prx/rawsys.conf"
RS_CONF="$PRESET:confentry:crentry"
# a QEMU session still gets PRX_RAWSYS (the shim gates it by arch); no svcpatch or proot-force variables
w="$(PRX_QEMU="$T/qstub" nlaunch pq "$T/mock/proot-nd")"
if echo "$w" | grep -q '^PRX_QEMU=' && echo "$w" | grep -qxF "PRX_RAWSYS=$RS_CONF" && ! echo "$w" | grep -qE '^(PRX_SVCPATCH|PRX_PROOT_FORCE)='; then ok "QEMU session gets PRX_RAWSYS, no svcpatch or proot-force variables"; else fail "QEMU session gets PRX_RAWSYS, no svcpatch or proot-force variables ($w)"; fi

# PRX_RAWSYS: one merged value (preset, rawsys.conf, host value, -e value; passed once), also without proot fallback
w="$(nlaunch pn "$T/mock/proot-plain" -e PRX_RAWSYS=mytool:bun)"
if [ "$(echo "$w" | grep -c '^PRX_RAWSYS=')" = 1 ] && echo "$w" | grep -qxF "PRX_RAWSYS=$RS_CONF:mytool"; then ok "-e PRX_RAWSYS merges with the preset and rawsys.conf, passed once"; else fail "-e PRX_RAWSYS merges with the preset and rawsys.conf, passed once ($w)"; fi
w="$(PRX_RAWSYS=hostent nlaunch pn "$T/mock/proot-plain" -e PRX_RAWSYS=)"
if [ "$(echo "$w" | grep -c '^PRX_RAWSYS=')" = 1 ] && echo "$w" | grep -qxF 'PRX_RAWSYS='; then ok "-e PRX_RAWSYS= clears the preset, rawsys.conf and the host value"; else fail "-e PRX_RAWSYS= clears the preset, rawsys.conf and the host value ($w)"; fi
w="$(PRX_RAWSYS=hostent nlaunch pn "$T/mock/proot-plain")"
if echo "$w" | grep -qxF "PRX_RAWSYS=$RS_CONF:hostent"; then ok "host PRX_RAWSYS still merges with the preset and rawsys.conf"; else fail "host PRX_RAWSYS still merges with the preset and rawsys.conf ($w)"; fi
w="$(PRX_RAWSYS_PRESET=0 nlaunch pn "$T/mock/proot-plain")"
if echo "$w" | grep -qxF 'PRX_RAWSYS=confentry:crentry'; then ok "PRX_RAWSYS_PRESET=0 leaves out only the built-in preset"; else fail "PRX_RAWSYS_PRESET=0 leaves out only the built-in preset ($w)"; fi
w="$(nlaunch pn "$T/mock/proot-plain" --no-proot-fallback)"
if echo "$w" | grep -qxF "PRX_RAWSYS=$RS_CONF"; then ok "PRX_RAWSYS is passed without proot fallback"; else fail "PRX_RAWSYS is passed without proot fallback ($w)"; fi

# PRX_PROOT_FORCE: the user's own list only (no preset, no rawsys.conf); -e merges with the host value,
# also without proot fallback; -e PRX_PROOT_FORCE= clears it
w="$(nlaunch pn "$T/mock/proot-plain" -e PRX_PROOT_FORCE=mytool:bun)"
if [ "$(echo "$w" | grep -c '^PRX_PROOT_FORCE=')" = 1 ] && echo "$w" | grep -qxF 'PRX_PROOT_FORCE=mytool:bun'; then ok "-e PRX_PROOT_FORCE is the user's list only (no preset, no rawsys.conf), passed once"; else fail "-e PRX_PROOT_FORCE is the user's list only (no preset, no rawsys.conf), passed once ($w)"; fi
w="$(PRX_PROOT_FORCE=hostent nlaunch pn "$T/mock/proot-plain" -e PRX_PROOT_FORCE=)"
if [ "$(echo "$w" | grep -c '^PRX_PROOT_FORCE=')" = 1 ] && echo "$w" | grep -qxF 'PRX_PROOT_FORCE='; then ok "-e PRX_PROOT_FORCE= clears the host value"; else fail "-e PRX_PROOT_FORCE= clears the host value ($w)"; fi
w="$(PRX_PROOT_FORCE=hostent nlaunch pn "$T/mock/proot-plain")"
if echo "$w" | grep -qxF 'PRX_PROOT_FORCE=hostent'; then ok "host PRX_PROOT_FORCE is passed, with no preset added"; else fail "host PRX_PROOT_FORCE is passed, with no preset added ($w)"; fi
w="$(PRX_PROOT_FORCE=hostent nlaunch pn "$T/mock/proot-plain" --no-proot-fallback -e PRX_PROOT_FORCE=mytool)"
if [ "$(echo "$w" | grep -c '^PRX_PROOT_FORCE=')" = 1 ] && echo "$w" | grep -qxF 'PRX_PROOT_FORCE=hostent:mytool' && ! echo "$w" | grep -q '^PRX_PROOT='; then ok "-e PRX_PROOT_FORCE is merged without proot fallback too"; else fail "-e PRX_PROOT_FORCE is merged without proot fallback too ($w)"; fi

# PRX_SVCPATCH is a switch: 0 is passed, a host value is not (it was a list), -e passes through as typed
w="$(PRX_SVCPATCH=0 nlaunch pn "$T/mock/proot-plain")"
if echo "$w" | grep -qxF 'PRX_SVCPATCH=0'; then ok "PRX_SVCPATCH=0 is passed to the shim"; else fail "PRX_SVCPATCH=0 is passed to the shim ($w)"; fi
w="$(PRX_SVCPATCH=hostsvc nlaunch pn "$T/mock/proot-plain" -e PRX_SVCPATCH=mytool:bun)"
if [ "$(echo "$w" | grep -c '^PRX_SVCPATCH=')" = 1 ] && echo "$w" | grep -qxF 'PRX_SVCPATCH=mytool:bun'; then ok "-e PRX_SVCPATCH passes through raw, and no host list is merged in"; else fail "-e PRX_SVCPATCH passes through raw, and no host list is merged in ($w)"; fi
w="$(PRX_SVCPATCH=hostsvc nlaunch pn "$T/mock/proot-plain")"
if ! echo "$w" | grep -q '^PRX_SVCPATCH='; then ok "host PRX_SVCPATCH as a list is no longer passed"; else fail "host PRX_SVCPATCH as a list is no longer passed ($w)"; fi
w="$(PRX_SVCPATCH=list nlaunch pn "$T/mock/proot-plain")"
if [ "$(echo "$w" | grep -c '^PRX_SVCPATCH=')" = 1 ] && echo "$w" | grep -qxF 'PRX_SVCPATCH=list'; then ok "PRX_SVCPATCH=list is passed to the shim (no automatic detection)"; else fail "PRX_SVCPATCH=list is passed to the shim ($w)"; fi
w="$(PRX_SVCPATCH_DEBUG=1 nlaunch pn "$T/mock/proot-plain")"
if echo "$w" | grep -qxF 'PRX_SVCPATCH_DEBUG=1'; then ok "host PRX_SVCPATCH_DEBUG is passed to the guest"; else fail "host PRX_SVCPATCH_DEBUG is passed to the guest ($w)"; fi

# proot --prx-escape, prx side (contract 4-2): the flag is passed only when proot's --help offers it,
# PRX_PROOT_ESCAPE=0 turns it off, and proot-prx in PATH is preferred to proot
mkesc() {  # FILE VERSION LOG: stand-in proot-prx. --help advertises --prx-escape; --prx-escape-version
  # prints VERSION (an old build, with no answer, when empty); every call is appended to LOG
  local f="$1" ver="$2" log="$3"
  {
    printf '#!%s\n' "$SH_BIN"
    printf 'echo "$*" >> %s\n' "$log"
    printf '%s\n' 'case "$1" in' '--help) echo "  --prx-escape      hand dynamic programs back to the shim (mock)"; exit 0 ;;'
    if [ -n "$ver" ]; then printf -- '--prx-escape-version) echo %s; exit 0 ;;\n' "$ver"
    else printf '%s\n' '--prx-escape-version) exit 1 ;;'; fi
    printf '%s\n' 'esac' 'exit 0'
  } > "$f"
  chmod +x "$f"
}
mkesc "$T/mock/proot-esc" 1 "$T/mock/proot-esc.log"
w="$(nlaunch pn "$T/mock/proot-esc")"
if echo "$w" | grep -qxF 'PRX_PROOT_ESCAPE=1'; then ok "PRX_PROOT_ESCAPE=1 when proot --help shows --prx-escape"; else fail "PRX_PROOT_ESCAPE=1 when proot --help shows --prx-escape ($w)"; fi
w="$(PRX_PROOT_ESCAPE=0 nlaunch pn "$T/mock/proot-esc")"
if echo "$w" | grep -q '^PRX_PROOT_ESCAPE='; then fail "PRX_PROOT_ESCAPE=0 disables the escape ($w)"; else ok "PRX_PROOT_ESCAPE=0 disables the escape"; fi
w="$(nlaunch pn "$T/mock/proot-esc" -e PRX_PROOT_ESCAPE=0)"
if [ "$(echo "$w" | grep '^PRX_PROOT_ESCAPE=' | tail -n 1)" = PRX_PROOT_ESCAPE=0 ]; then ok "-e PRX_PROOT_ESCAPE=0 is the last setting"; else fail "-e PRX_PROOT_ESCAPE=0 is the last setting ($w)"; fi
w="$(nlaunch pn "$T/mock/proot-plain")"
if echo "$w" | grep -q '^PRX_PROOT_ESCAPE='; then fail "no PRX_PROOT_ESCAPE for a proot without --prx-escape"; else ok "no PRX_PROOT_ESCAPE for a proot without --prx-escape"; fi
w="$(nlaunch pn "$T/mock/proot-esc" --no-proot-fallback)"
if echo "$w" | grep -q '^PRX_PROOT_ESCAPE='; then fail "--no-proot-fallback sets no escape"; else ok "--no-proot-fallback sets no escape"; fi
mkdir -p "$T/mock/bin-both" "$T/mock/bin-plain"
mkesc "$T/mock/bin-both/proot-prx" 1 "$T/mock/bin-both/proot-prx.log"
mkmock "$T/mock/bin-both/proot" "proot 5.1.107.101 (mock)"
mkmock "$T/mock/bin-plain/proot" "proot 5.1.107.101 (mock)"
autow() {  # DIR: launch words of a login whose PRX_PROOT comes from auto-detection, with DIR first in PATH
  PATH="$1:$PATH" bash -x "$PRX" login pn --no-seccomp -- true 2>&1 >/dev/null | { grep -F ' env -i ' || true; } | tr ' ' '\n'
}
w="$(autow "$T/mock/bin-both")"
if echo "$w" | grep -qxF "PRX_PROOT=$T/mock/bin-both/proot-prx" && echo "$w" | grep -qxF 'PRX_PROOT_ESCAPE=1'; then ok "proot-prx in PATH is preferred to proot (escape on)"; else fail "proot-prx in PATH is preferred to proot ($w)"; fi
if [ -z "$(command -v proot-prx 2>/dev/null || true)" ]; then
  w="$(autow "$T/mock/bin-plain")"
  if echo "$w" | grep -qxF "PRX_PROOT=$T/mock/bin-plain/proot" && ! echo "$w" | grep -q '^PRX_PROOT_ESCAPE='; then ok "proot is the auto-detected fallback (no escape)"; else fail "proot is the auto-detected fallback ($w)"; fi
fi

# version handshake: prx asks `proot --prx-escape-version` and turns the escape on only for contract 1.
# Warnings are the stderr lines of a login (the probe runs once per login).
wprobe() {  # PROOT [ENV=VAL ...]: the stderr of one login, where the proot probe warns
  local pr="$1"; shift
  { env "$@" PRX_PROOT="$pr" PRX_OPEN_AUTO=0 bash "$PRX" login pn --no-seccomp -- true >/dev/null; } 2>&1 || true
}
mkesc "$T/mock/hs-v1" 1 "$T/mock/hs-v1.log"
mkesc "$T/mock/hs-v2" 2 "$T/mock/hs-v2.log"
mkesc "$T/mock/hs-none" "" "$T/mock/hs-none.log"
w="$(nlaunch pn "$T/mock/hs-v1")"; e="$(wprobe "$T/mock/hs-v1")"
if echo "$w" | grep -qxF 'PRX_PROOT_ESCAPE=1' && grep -qxF -- --prx-escape-version "$T/mock/hs-v1.log" && ! echo "$e" | grep -q 'prx: warning'; then ok "handshake: contract 1 turns the escape on, no warning"; else fail "handshake: contract 1 ($w | $e)"; fi
w="$(nlaunch pn "$T/mock/hs-v2")"; e="$(wprobe "$T/mock/hs-v2")"
if ! echo "$w" | grep -q '^PRX_PROOT_ESCAPE=' && echo "$e" | grep -qF 'speaks escape contract 2, prx expects 1: escape off'; then ok "handshake: contract 2 is off with a mismatch warning"; else fail "handshake: contract 2 ($w | $e)"; fi
w="$(nlaunch pn "$T/mock/hs-none")"; e="$(wprobe "$T/mock/hs-none")"
if ! echo "$w" | grep -q '^PRX_PROOT_ESCAPE=' && echo "$e" | grep -qF 'speaks escape contract none, prx expects 1'; then ok "handshake: no version answer is off with a warning saying none"; else fail "handshake: no version answer ($w | $e)"; fi
e="$(wprobe "$T/mock/proot-plain")"
if echo "$e" | grep -qF "is not proot-prx: static programs and their children stay fully traced"; then ok "handshake: upstream proot without --prx-escape warns 'not proot-prx'"; else fail "handshake: not proot-prx warning ($e)"; fi
rm -f "$T/mock/hs-v2.log"
w="$(PRX_PROOT_ESCAPE=0 nlaunch pn "$T/mock/hs-v2")"; e="$(wprobe "$T/mock/hs-v2" PRX_PROOT_ESCAPE=0)"
if ! grep -qxF -- --prx-escape-version "$T/mock/hs-v2.log" 2>/dev/null && grep -qxF -- --help "$T/mock/hs-v2.log" && ! echo "$w" | grep -q '^PRX_PROOT_ESCAPE=' && ! echo "$e" | grep -q 'prx: warning'; then ok "PRX_PROOT_ESCAPE=0: no version query, no warning"; else fail "PRX_PROOT_ESCAPE=0: no version query ($(cat "$T/mock/hs-v2.log" 2>/dev/null | tr '\n' ' ') | $e)"; fi

# install must not replace the guest's ldconfig with a stub
mkdir -p "$T/fsl/etc" "$T/fsl/usr/sbin"
echo test > "$T/fsl/etc/os-release"; echo REAL-LDCONFIG > "$T/fsl/usr/sbin/ldconfig"
tar -C "$T/fsl" -czf "$T/fsl.tar.gz" .
"$PRX" install tl "$T/fsl.tar.gz" >/dev/null 2>&1 || fail "install tl (ldconfig case)"
lc="$HOME/.local/share/prx/rootfs/tl/usr/sbin/ldconfig"
if [ "$(cat "$lc")" = REAL-LDCONFIG ] && [ ! -e "$lc.REAL" ]; then ok "install leaves ldconfig untouched (no stub, no .REAL)"; else fail "install leaves ldconfig untouched (no stub, no .REAL)"; fi
"$PRX" remove tl >/dev/null 2>&1

# prx_reap(): a PRX_SESSION tracer and its traced child (which carries the same session) both die,
# and a process of another session survives. The child is ptrace-stopped at its exec, like a guest.
proc_alive() {  # PID: true while PID exists and is not a zombie
  local l
  { read -r l < "/proc/$1/stat"; } 2>/dev/null || return 1
  l="${l##*) }"
  [ "${l%% *}" != Z ] && [ "${l%% *}" != X ]
}
sed -n '/^prx_session() {/,/^}/p; /^prx_proc_rel() {/,/^}/p; /^prx_reap() {/,/^}/p' "$PRX" > "$T/reap.sh"
cat > "$T/tracer.c" <<'CEOF'
#define _GNU_SOURCE
#include <stdio.h>
#include <unistd.h>
#include <sys/ptrace.h>
#include <sys/types.h>
#include <sys/wait.h>
extern char **environ;
/* tracer PIDFILE SLEEP [clean]: forks a child that is ptrace-stopped at its exec (with an empty
   environment when "clean" is given), then waits forever */
int main(int argc, char **argv) {
    char tmp[4096];
    FILE *f;
    pid_t c;
    int st = 0;
    if (argc < 3) return 2;
    c = fork();
    if (c < 0) return 2;
    if (c == 0) {
        if (ptrace(PTRACE_TRACEME, 0, 0, 0) != 0) _exit(3);
        char *clean[] = { 0 };
        execle(argv[2], argv[2], "1000", (char *) 0, argc > 3 ? clean : environ);
        _exit(4);
    }
    if (waitpid(c, &st, 0) != c || !WIFSTOPPED(st)) return 3;
    snprintf(tmp, sizeof tmp, "%s.tmp", argv[1]);
    f = fopen(tmp, "w");
    if (!f) return 2;
    fprintf(f, "%d %d\n", (int) getpid(), (int) c);
    fclose(f);
    if (rename(tmp, argv[1]) != 0) return 2;
    for (;;) pause();
}
CEOF
# reap_case [clean]: sets reap_res to ok/fail, or leaves it at skip
reap_case() {
  local clean="${1:-}" tok rroot slp op="" tp tracer_pid child_pid child_tracer envok
  tok="reap$$.$RANDOM"; rroot="$T/reap-root"; slp="$(command -v sleep)"
  mkdir -p "$rroot"; rm -f "$T/tracer.pid"
  env -i PRX_SESSION="$tok" "$T/tracer" "$T/tracer.pid" "$slp" $clean & tp=$!
  for _ in $(seq 1 60); do [ -s "$T/tracer.pid" ] && break; kill -0 "$tp" 2>/dev/null || break; sleep 0.05; done
  if [ -s "$T/tracer.pid" ]; then
    read -r tracer_pid child_pid < "$T/tracer.pid"
    env -i PRX_SESSION="other.$tok" "$slp" 600 & op=$!
    child_tracer="$(awk '/^TracerPid:/ {print $2}' "/proc/$child_pid/status" 2>/dev/null || true)"
    envok=0
    if [ -n "$clean" ]; then
      tr '\0' '\n' < "/proc/$child_pid/environ" | grep -q '^PRX_SESSION=' || envok=1
    else
      tr '\0' '\n' < "/proc/$child_pid/environ" | grep -qxF "PRX_SESSION=$tok" && envok=1
    fi
    if [ "$child_tracer" = "$tracer_pid" ] && [ "$envok" = 1 ]; then
      ( unset PRX_KEEP; . "$T/reap.sh"; prx_reap "$tok" "$rroot" 0 )
      if proc_alive "$tracer_pid" || proc_alive "$child_pid" || ! proc_alive "$op"; then reap_res=fail; else reap_res=ok; fi
    fi
    kill -KILL "$tracer_pid" "$child_pid" "$op" 2>/dev/null || true
  fi
  kill -KILL "$tp" 2>/dev/null || true
  wait "$tp" 2>/dev/null || true
  if [ -n "$op" ]; then wait "$op" 2>/dev/null || true; fi
}
reap_report() {  # MSG
  case "$reap_res" in
  ok)   ok "$1" ;;
  fail) fail "$1" ;;
  *)    skip "prx_reap tracer/tracee: skipped (no C compiler or ptrace attach not permitted)" ;;
  esac
}
have_tracer=0
[ -n "$CCB" ] && "$CCB" -w -o "$T/tracer" "$T/tracer.c" 2>"$T/err" && have_tracer=1
reap_res=skip; [ "$have_tracer" = 1 ] && reap_case
reap_report "prx_reap kills a PRX_SESSION tracer and its traced child, and spares other sessions"
reap_res=skip; [ "$have_tracer" = 1 ] && reap_case clean
reap_report "prx_reap kills a traced child that dropped PRX_SESSION (tracer held back until tracees die)"

# proot --prx-escape, shim side (contract 4-2), through a real glibc loader. Needs a glibc rootfs with
# /usr/bin/bash and /usr/bin/true: PRX_TEST_GLIBC_ROOTFS=DIR. The rootfs is only read; everything the
# test writes goes under $T. The proot stand-in records its argv and environment instead of running.
ESC_GR="${PRX_TEST_GLIBC_ROOTFS:-}"
ESC_ARCH="$(uname -m)"
case "$ESC_ARCH" in aarch64) ESC_LDN=ld-linux-aarch64.so.1 ;; x86_64) ESC_LDN=ld-linux-x86-64.so.2 ;; *) ESC_LDN= ;; esac
if [ -n "$ESC_GR" ] && [ -d "$ESC_GR" ] && [ -n "$ESC_LDN" ] && [ -x "$ESC_GR/usr/bin/bash" ] && [ -x "$ESC_GR/usr/bin/true" ] && [ -f "$SHIMSO" ] && [ -n "$CCB" ]; then
ESC_GR="$(readlink -f "$ESC_GR")"
EG="$T/esc"; EB="$EG/bind"; EDUMP="$EG/dump"; EFAKE="$EG/mock/proot-esc"
rm -rf "$EG"; mkdir -p "$EB" "$EG/mock"
ESC_LP="$ESC_GR/usr/lib/$ESC_ARCH-linux-gnu:$ESC_GR/lib/$ESC_ARCH-linux-gnu"
ESC_LD="$ESC_GR/lib/$ESC_LDN"; [ -e "$ESC_LD" ] || ESC_LD="$ESC_GR/lib64/$ESC_LDN"
ESC_PL="$ESC_LD"
if [ "$ESC_ARCH" = aarch64 ] && [ -x "$HOME/.local/share/prx/lib/ldpatch" ]; then
  "$HOME/.local/share/prx/lib/ldpatch" "$ESC_LD" "$EG/ld-patched" >/dev/null && ESC_PL="$EG/ld-patched"
fi
ESC_NOTE='__asm__(".section .note.go.buildid,\"a\",%note\n.p2align 2\n.long 3\n.long 4\n.long 4\n.asciz \"Go\"\n.p2align 2\n.long 0x12345678\n.previous\n");'
printf 'void _start(void) { __builtin_trap(); }\n' > "$EG/static.c"
printf '%s\nvoid _start(void) { __builtin_trap(); }\n' "$ESC_NOTE" > "$EG/gostatic.c"
printf '%s\nint main(void) { return 0; }\n' "$ESC_NOTE" > "$EG/godyn.c"
"$CCB" -O2 -static -nostdlib -o "$EB/static-x" "$EG/static.c" 2>"$EG/cc.err" || { cat "$EG/cc.err" >&2; fail "escape test: static target builds"; }
"$CCB" -O2 -static -nostdlib -o "$EB/static-go" "$EG/gostatic.c" 2>"$EG/cc.err" || { cat "$EG/cc.err" >&2; fail "escape test: static Go target builds"; }
"$CCB" -O2 -o "$EB/dyn-go" "$EG/godyn.c" 2>"$EG/cc.err" || { cat "$EG/cc.err" >&2; fail "escape test: dynamic Go target builds"; }
{ printf '#!%s\n' "$(command -v bash)"
  printf '%s\n' 'case "$1" in --help) echo "  --prx-escape      (mock)"; exit 0 ;; --prx-escape-version) echo 1; exit 0 ;; esac'
  printf '%s\n' '{ for a in "$@"; do printf "ARG %s\n" "$a"; done; while IFS= read -r -d "" kv; do printf "ENV %s\n" "$kv"; done < /proc/self/environ; } > DUMPFILE'
  printf '%s\n' 'exit 0'
} > "$EFAKE"
sed -i "s|DUMPFILE|$EDUMP|" "$EFAKE"
chmod +x "$EFAKE"
esc_run() {  # [NAME=VAL ...] -- BASH_COMMAND: one glibc command started the way prx starts one (shim preloaded)
  local -a ev=()
  while [ $# -gt 0 ] && [ "$1" != -- ]; do ev+=("$1"); shift; done
  shift
  env -i PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
    "PRX_ROOTFS=$ESC_GR" "PRX_SHIM=$SHIMSO" "LD_PRELOAD=$SHIMSO" "PRX_LIBPATH=$ESC_LP" \
    "PRX_LOADER=$ESC_PL" PRX_SECCOMP=1 GLIBC_TUNABLES=glibc.pthread.rseq=0 \
    "PRX_BIND=/opt/prx-esc=$EB" "PRX_PROOT=$EFAKE" ${ev[@]+"${ev[@]}"} \
    "$ESC_PL" --library-path "$ESC_LP" "$ESC_GR/usr/bin/bash" -c "$1"
}
# the environment proot rebuilds for the trampoline from one dump: PRX_ESC__X -> X, PRX_ESC_* dropped
esc_restore() {
  local line kv
  while IFS= read -r line; do
    case "$line" in "ENV "*) ;; *) continue ;; esac
    kv="${line#ENV }"
    case "$kv" in PRX_ESC__*) printf '%s\n' "${kv#PRX_ESC__}" ;; PRX_ESC_*) ;; *) printf '%s\n' "$kv" ;; esac
  done < "$EDUMP"
}
esc_val() { sed -n "s/^ENV $1=//p" "$EDUMP" | head -n 1; }

# 1. a static target goes to proot with --prx-escape, PRX_ESC_* and the PRX_ESC__ carriers; stale values lose
rm -f "$EDUMP"
esc_run PRX_PROOT_ESCAPE=1 PRX_ESC_TRAMP=stale PRX_ESC__FOO=1 -- 'exec /opt/prx-esc/static-x' || true
if [ -f "$EDUMP" ] && grep -qxF 'ARG --prx-escape' "$EDUMP" \
   && grep -qxF "ENV PRX_ESC_TRAMP=$ESC_GR/usr/bin/true" "$EDUMP" && grep -qxF "ENV PRX_ESC_LOADER=$ESC_PL" "$EDUMP" \
   && grep -qxF "ENV PRX_ESC_LIBPATH=$ESC_LP" "$EDUMP" && grep -qxF "ENV PRX_ESC__LD_PRELOAD=$SHIMSO" "$EDUMP" \
   && grep -qxF "ENV PRX_ESC__PRX_ROOTFS=$ESC_GR" "$EDUMP" && grep -qxF 'ENV PRX_ESC__PRX_PROOT_ESCAPE=1' "$EDUMP" \
   && ! grep -Eq 'stale|PRX_ESC__FOO|^ENV (LD_PRELOAD|PRX_ROOTFS|PRX_ESC_EXEC)=' "$EDUMP"; then
  ok "static target under proot: --prx-escape, PRX_ESC_* and PRX_ESC__ carriers (stale values replaced)"
else fail "static target under proot: --prx-escape, PRX_ESC_* and PRX_ESC__ carriers ($(cat "$EDUMP" 2>/dev/null | head -n 3))"; fi
esc_restore > "$EG/restore.txt"
ESC_RENV=(); mapfile -t ESC_RENV < "$EG/restore.txt"
ESC_LDR="$(esc_val PRX_ESC_LOADER)"; ESC_LIB="$(esc_val PRX_ESC_LIBPATH)"; ESC_TRAMP="$(esc_val PRX_ESC_TRAMP)"
esc_tramp() { env -i "${ESC_RENV[@]}" PRX_ESC_EXEC=1 "$ESC_LDR" --library-path "$ESC_LIB" "$ESC_TRAMP" --prx-esc "$@"; }
# 1b. the trampoline always gets the shim, even when the guest dropped LD_PRELOAD before its exec
rm -f "$EDUMP"
esc_run PRX_PROOT_ESCAPE=1 -- 'unset LD_PRELOAD; exec /opt/prx-esc/static-x' || true
if [ -f "$EDUMP" ] && grep -qxF "ENV PRX_ESC__LD_PRELOAD=$SHIMSO" "$EDUMP"; then
  ok "escape carries the shim as LD_PRELOAD even when the guest dropped it"
else fail "escape carries the shim as LD_PRELOAD even when the guest dropped it"; fi

# 2. trampoline, dynamic guest: runs natively (no proot, TracerPid 0)
rm -f "$EDUMP"
out="$(esc_tramp /usr/bin/bash bash -c 'echo ok; grep TracerPid /proc/self/status' 2>&1)" || true
if echo "$out" | grep -qx ok && echo "$out" | grep -q 'TracerPid:[[:space:]]*0$' && [ ! -e "$EDUMP" ]; then
  ok "trampoline runs a dynamic guest natively (TracerPid 0, no proot)"
else fail "trampoline runs a dynamic guest natively ($out)"; fi

# 3. trampoline, static guest: back under proot, with the escape flag again
rm -f "$EDUMP"
esc_tramp /opt/prx-esc/static-x static-x || true
if [ -f "$EDUMP" ] && grep -qxF 'ARG --prx-escape' "$EDUMP" && grep -qxF 'ARG /opt/prx-esc/static-x' "$EDUMP"; then
  ok "trampoline sends a static guest back under proot (with --prx-escape)"
else fail "trampoline sends a static guest back under proot (with --prx-escape)"; fi

# 4. trampoline, missing guest: exit 127 and 'prx: PATH: strerror' on stderr
rc=0; err="$(esc_tramp /usr/bin/nope nope 2>&1 >/dev/null)" || rc=$?
if [ "$rc" = 127 ] && [ "$err" = "prx: /usr/bin/nope: No such file or directory" ]; then
  ok "trampoline: missing guest exits 127 with 'prx: PATH: strerror'"
else fail "trampoline: missing guest exits 127 with 'prx: PATH: strerror' (rc=$rc err=$err)"; fi

# 5. a native child (dynamic guest, started by the shim) never sees PRX_ESC_*
out="$(esc_run PRX_ESC_TRAMP=stale PRX_ESC__FOO=1 PRX_ESC_EXEC=1 -- 'exec /usr/bin/env' 2>&1)" || true
if echo "$out" | grep -q '^PATH=' && ! echo "$out" | grep -q PRX_ESC; then ok "native child never sees PRX_ESC_*"; else fail "native child never sees PRX_ESC_* ($out)"; fi

# 6. no escape without PRX_PROOT_ESCAPE=1: unset, and explicitly 0
for v in unset 0; do
  rm -f "$EDUMP"
  if [ "$v" = 0 ]; then esc_run PRX_PROOT_ESCAPE=0 -- 'exec /opt/prx-esc/static-x' || true; else esc_run -- 'exec /opt/prx-esc/static-x' || true; fi
  if [ -f "$EDUMP" ] && ! grep -q -e '--prx-escape' "$EDUMP" && ! grep -q '^ENV PRX_ESC' "$EDUMP"; then ok "no escape when PRX_PROOT_ESCAPE is $v"; else fail "no escape when PRX_PROOT_ESCAPE is $v"; fi
done

# 7. a dynamic target forced under proot stays traced (no escape); an unforced one runs natively
rm -f "$EDUMP"
esc_run PRX_PROOT_ESCAPE=1 PRX_PROOT_FORCE=true -- 'exec /usr/bin/true' || true
if [ -f "$EDUMP" ] && ! grep -q -e '--prx-escape' "$EDUMP" && ! grep -q '^ENV PRX_ESC' "$EDUMP"; then ok "forced dynamic target stays under proot (no escape)"; else fail "forced dynamic target stays under proot (no escape)"; fi
rm -f "$EDUMP"
esc_run PRX_PROOT_ESCAPE=1 -- 'exec /usr/bin/true' || true
if [ ! -e "$EDUMP" ]; then ok "unforced dynamic target runs natively (no proot)"; else fail "unforced dynamic target runs natively (no proot)"; fi

# 8. Go: a static Go binary escapes, a dynamic Go binary stays under proot
rm -f "$EDUMP"
esc_run PRX_PROOT_ESCAPE=1 -- 'exec /opt/prx-esc/static-go' || true
if [ -f "$EDUMP" ] && grep -qxF 'ARG --prx-escape' "$EDUMP"; then ok "static Go target escapes (--prx-escape)"; else fail "static Go target escapes (--prx-escape)"; fi
rm -f "$EDUMP"
esc_run PRX_PROOT_ESCAPE=1 -- 'exec /opt/prx-esc/dyn-go' || true
if [ -f "$EDUMP" ] && ! grep -q -e '--prx-escape' "$EDUMP"; then ok "dynamic Go target stays under proot (no --prx-escape)"; else fail "dynamic Go target stays under proot (no --prx-escape)"; fi

# 9. without PRX_LOADER, the escape loader is the guest trampoline's PT_INTERP, translated into the rootfs
rm -f "$EDUMP"
esc_run PRX_PROOT_ESCAPE=1 PRX_LOADER= -- 'exec /opt/prx-esc/static-x' || true
if [ -f "$EDUMP" ] && grep -q "^ENV PRX_ESC_LOADER=$ESC_GR/.*ld-linux" "$EDUMP"; then ok "escape loader falls back to the trampoline's PT_INTERP"; else fail "escape loader falls back to the trampoline's PT_INTERP"; fi
else
skip "proot escape, shim side: skipped (set PRX_TEST_GLIBC_ROOTFS to a glibc rootfs to run)"
fi

# ---- issue #3: generic app compatibility (/proc/self/exe, libpath cache, Chromium layer, $ORIGIN) -------------
# Real glibc programs through the real shim, as the escape checks above do. PRX_TEST_GLIBC_ROOTFS is only read; all
# test files live under $IG or are bound into the guest with PRX_BIND. tests/dynargs.c (freestanding, aarch64) prints
# exe=, arg= and env= lines. aarch64 only: it needs a compiler that targets aarch64 GNU with lld.
ISS_GR="${PRX_TEST_GLIBC_ROOTFS:-}"
if [ -n "$ISS_GR" ] && [ -d "$ISS_GR" ] && [ "$(uname -m)" = aarch64 ] && [ -f "$SHIMSO" ] && [ -n "$CCB" ]; then
ISS_GR="$(readlink -f "$ISS_GR")"
IG="$T/iss"; rm -rf "$IG"; mkdir -p "$IG"
ISS_LD="$ISS_GR/lib/ld-linux-aarch64.so.1"; [ -e "$ISS_LD" ] || ISS_LD="$ISS_GR/lib64/ld-linux-aarch64.so.1"
ISS_LIBC="$ISS_GR/usr/lib/aarch64-linux-gnu/libc.so.6"; [ -e "$ISS_LIBC" ] || ISS_LIBC="$ISS_GR/lib/aarch64-linux-gnu/libc.so.6"
[ -e "$ISS_LD" ] && [ -e "$ISS_LIBC" ] || fail "issue3 checks: rootfs lacks the aarch64 loader or libc.so.6"
ISS_LD="$(readlink -f "$ISS_LD")"; ISS_LIBC="$(readlink -f "$ISS_LIBC")"
ISS_LP="$ISS_GR/usr/lib/aarch64-linux-gnu:$ISS_GR/lib/aarch64-linux-gnu"
ISS_PL="$IG/ld-patched"
"$HOME/.local/share/prx/lib/ldpatch" "$ISS_LD" "$ISS_PL" >/dev/null || fail "issue3 checks: patch the loader"
ISS_CC=("$CCB" --target=aarch64-linux-gnu -O1 -fno-builtin -fno-stack-protector -ffreestanding -nostdlib -fuse-ld=lld "-Wl,--dynamic-linker=/lib/ld-linux-aarch64.so.1" "-Wl,--no-as-needed")
"${ISS_CC[@]}" -o "$IG/dynargs" "$HERE/tests/dynargs.c" "$ISS_LIBC" 2>"$IG/cc.err" || { cat "$IG/cc.err" >&2; fail "issue3 checks: build tests/dynargs.c"; }
printf 'int iss_origin_marker = 1;\n' > "$IG/origin.c"
"$CCB" --target=aarch64-linux-gnu -O1 -fno-builtin -ffreestanding -nostdlib -fuse-ld=lld -shared -Wl,-soname,libissorigin.so -o "$IG/libissorigin.so" "$IG/origin.c" 2>"$IG/cc.err" || { cat "$IG/cc.err" >&2; fail "issue3 checks: build the \$ORIGIN fixture library"; }
"${ISS_CC[@]}" -o "$IG/origin-prog" "$HERE/tests/dynargs.c" "$ISS_LIBC" "$IG/libissorigin.so" '-Wl,-rpath,$ORIGIN/lib-origin' 2>"$IG/cc.err" || { cat "$IG/cc.err" >&2; fail "issue3 checks: build the \$ORIGIN program"; }
# the guest tree: the real file behind a symlink, a Chromium bundle (17 MiB sparse main binary, a crashpad helper)
# and a program whose RUNPATH is $ORIGIN/lib-origin
mkdir -p "$IG/bind/test-app" "$IG/bind/links" "$IG/bind/chrome" "$IG/bind/origin/lib-origin"
cp "$IG/dynargs" "$IG/bind/test-app/real-exe"
ln -s ../lib/test-app/real-exe "$IG/bind/links/test-exe-link"
cp "$IG/dynargs" "$IG/bind/chrome/mock-chrome" && truncate -s 17M "$IG/bind/chrome/mock-chrome"
cp "$IG/dynargs" "$IG/bind/chrome/chrome_crashpad_handler"
: > "$IG/bind/chrome/resources.pak"
: > "$IG/bind/chrome/icudtl.dat"
ln -s ../../opt/mock-chrome/mock-chrome "$IG/bind/links/mock-chrome-link"
cp "$IG/origin-prog" "$IG/bind/origin/prog"
cp "$IG/libissorigin.so" "$IG/bind/origin/lib-origin/libissorigin.so"
ISS_BINDS="/usr/lib/test-app=$IG/bind/test-app:/usr/bin/test-exe-link=$IG/bind/links/test-exe-link:/usr/bin/mock-chrome-link=$IG/bind/links/mock-chrome-link:/opt/mock-chrome=$IG/bind/chrome:/opt/origin-app=$IG/bind/origin"
iss_run() {  # CMD [NAME=VAL ...]: CMD as one glibc process, started the way the shim starts one (test binds in PRX_BIND)
local cmd="$1"; shift
env -i PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
  "PRX_ROOTFS=$ISS_GR" "PRX_SHIM=$SHIMSO" "LD_PRELOAD=$SHIMSO" "PRX_LIBPATH=$ISS_LP" \
  "PRX_LOADER=$ISS_PL" PRX_SECCOMP=1 GLIBC_TUNABLES=glibc.pthread.rseq=0 "PRX_BIND=$ISS_BINDS" \
  ${@+"$@"} "$ISS_PL" --library-path "$ISS_LP" "$ISS_GR/usr/bin/bash" -c "$cmd"
}
iss_exe() { sed -n 's/^exe=//p' "$1" | head -n 1; }
iss_arg() { sed -n 's/^arg=//p' "$1"; }
iss_check() {  # NAME FILE ARG...: the program's arg= lines are exactly ARG...
local name="$1" f="$2"; shift 2
if [ "$(iss_arg "$f")" = "$(printf '%s\n' ${@+"$@"})" ]; then ok "$name"; else cat "$f" >&2; fail "$name"; fi
}

# symlinked program: /proc/self/exe names the real file, argv[0] keeps the link
iss_run 'exec /usr/bin/test-exe-link hi' > "$IG/o1" 2>&1 || true
if [ "$(iss_exe "$IG/o1")" = /usr/lib/test-app/real-exe ]; then ok "symlinked program: /proc/self/exe is the real file"; else cat "$IG/o1" >&2; fail "symlinked program: /proc/self/exe is the real file"; fi
iss_check "symlinked program: argv[0] keeps the link path" "$IG/o1" /usr/bin/test-exe-link hi

# Chromium main binary: --no-sandbox in front of the program's own arguments, then PRX_CHROMIUM_FLAGS
iss_run 'exec /opt/mock-chrome/mock-chrome --probe' > "$IG/c1" 2>&1 || true
iss_check "Chromium: --no-sandbox is added" "$IG/c1" /opt/mock-chrome/mock-chrome --no-sandbox --probe
iss_run 'exec /opt/mock-chrome/mock-chrome --probe' PRX_CHROMIUM_FLAGS='--test-type --use-gl=angle --use-angle=vulkan' > "$IG/c2" 2>&1 || true
iss_check "Chromium: PRX_CHROMIUM_FLAGS tokens are added" "$IG/c2" /opt/mock-chrome/mock-chrome --no-sandbox --test-type --use-gl=angle --use-angle=vulkan --probe
iss_run 'exec /opt/mock-chrome/mock-chrome --type=renderer' PRX_CHROMIUM_FLAGS='--test-type' > "$IG/c3" 2>&1 || true
iss_check "Chromium: a --type= child gets no flags" "$IG/c3" /opt/mock-chrome/mock-chrome --type=renderer
iss_run 'exec /opt/mock-chrome/mock-chrome --version' PRX_CHROMIUM_FLAGS='--test-type' > "$IG/c4" 2>&1 || true
iss_check "Chromium: --version gets no flags" "$IG/c4" /opt/mock-chrome/mock-chrome --version
iss_run 'exec /opt/mock-chrome/mock-chrome --disable-gpu' PRX_CHROMIUM_FLAGS='--test-type --use-gl=angle --use-angle=vulkan --ignore-gpu-blocklist --enable-features=Vulkan' > "$IG/c5" 2>&1 || true
iss_check "Chromium: GPU flags are left out when the command line sets --disable-gpu" "$IG/c5" /opt/mock-chrome/mock-chrome --no-sandbox --test-type --disable-gpu
iss_run 'exec /opt/mock-chrome/mock-chrome --no-sandbox --use-angle=swiftshader' PRX_CHROMIUM_FLAGS='--test-type --use-gl=angle --use-angle=vulkan' > "$IG/c6" 2>&1 || true
iss_check "Chromium: the user's --use-angle and --no-sandbox are kept, nothing repeated" "$IG/c6" /opt/mock-chrome/mock-chrome --test-type --no-sandbox --use-angle=swiftshader
iss_run 'exec /opt/mock-chrome/mock-chrome --probe' PRX_CHROMIUM_COMPAT=0 PRX_CHROMIUM_FLAGS='--test-type' > "$IG/c7" 2>&1 || true
iss_check "Chromium: PRX_CHROMIUM_COMPAT=0 turns the layer off" "$IG/c7" /opt/mock-chrome/mock-chrome --probe
iss_run 'exec /opt/mock-chrome/chrome_crashpad_handler --probe' PRX_CHROMIUM_FLAGS='--test-type' > "$IG/c8" 2>&1 || true
iss_check "Chromium: a crashpad helper in the same bundle gets no flags" "$IG/c8" /opt/mock-chrome/chrome_crashpad_handler --probe
iss_run 'exec /usr/bin/mock-chrome-link --probe' > "$IG/c9" 2>&1 || true
if [ "$(iss_exe "$IG/c9")" = /opt/mock-chrome/mock-chrome ]; then ok "Chromium: a symlink to the main binary reports the real file"; else cat "$IG/c9" >&2; fail "Chromium: a symlink to the main binary reports the real file"; fi
iss_check "Chromium: a symlink to the main binary gets --no-sandbox" "$IG/c9" /usr/bin/mock-chrome-link --no-sandbox --probe

# \$ORIGIN in RUNPATH: the bundled library loads from the program's own directory (the shim's expansion; glibc drops
# a --library-path entry that repeats the RUNPATH directory, so the loaded library is the observable result)
iss_run 'exec /opt/origin-app/prog' LD_DEBUG=libs > "$IG/o10" 2>&1 || true
if grep -qF "calling init: $IG/bind/origin/lib-origin/libissorigin.so" "$IG/o10" && grep -qxF 'exe=/opt/origin-app/prog' "$IG/o10"; then ok "\$ORIGIN in RUNPATH: the bundled library loads from the program's own directory"; else cat "$IG/o10" >&2; fail "\$ORIGIN in RUNPATH: the bundled library loads from the program's own directory"; fi

# login: libpath cache (version header, Electron/Chromium bundle and GPU stub directories and text-only .so
# directories left out, an older cache rebuilt), the initial shell's /proc/self/exe, and the Chromium variables
ISS_LPN=iss-lp; ISS_LPT="$IG/lp"
mkdir -p "$ISS_LPT/lib" "$ISS_LPT/usr/bin" "$ISS_LPT/usr/lib/aarch64-linux-gnu" "$ISS_LPT/etc" \
  "$ISS_LPT/usr/lib/fake-app/resources/hidden-gpu-drivers" "$ISS_LPT/usr/lib/fake-electron" \
  "$ISS_LPT/usr/lib/fake-stub" "$ISS_LPT/usr/lib/fake-ok"
cp -L "$ISS_LD" "$ISS_LPT/lib/ld-linux-aarch64.so.1"
cp -L "$ISS_LIBC" "$ISS_LPT/usr/lib/aarch64-linux-gnu/libc.so.6"
cp "$IG/dynargs" "$ISS_LPT/usr/bin/bash"
echo 'PRETTY_NAME="prx issue3 test"' > "$ISS_LPT/etc/os-release"
printf 'text stub\n' > "$ISS_LPT/usr/lib/fake-app/resources/hidden-gpu-drivers/libvulkan_freedreno.so"
: > "$ISS_LPT/usr/lib/fake-electron/resources.pak"
: > "$ISS_LPT/usr/lib/fake-electron/icudtl.dat"
cp -L "$ISS_LD" "$ISS_LPT/usr/lib/fake-electron/libfake.so"
printf 'text stub\n' > "$ISS_LPT/usr/lib/fake-stub/libstub.so"
cp -L "$ISS_LD" "$ISS_LPT/usr/lib/fake-ok/libok.so"
tar -C "$ISS_LPT" -czf "$IG/lp.tgz" . && "$PRX" install "$ISS_LPN" "$IG/lp.tgz" >/dev/null 2>&1 || fail "issue3 checks: install the login rootfs"
ISS_LPC="$HOME/.local/share/prx/lib/libpath-$ISS_LPN"
"$PRX" login "$ISS_LPN" -- x > "$IG/lp1" 2>&1 || true
if [ "$(head -n 1 "$ISS_LPC" 2>/dev/null)" = "# prx-libpath-v2" ]; then ok "libpath cache starts with the version header"; else cat "$IG/lp1" >&2; fail "libpath cache starts with the version header"; fi
if grep -q '/usr/lib/fake-ok$' "$ISS_LPC" && grep -q '/usr/lib/aarch64-linux-gnu$' "$ISS_LPC" && ! grep -q -e fake-electron -e hidden-gpu-drivers -e fake-stub "$ISS_LPC"; then ok "libpath cache leaves out Electron bundles, GPU stub dirs and text-only .so dirs"; else cat "$ISS_LPC" >&2; fail "libpath cache leaves out Electron bundles, GPU stub dirs and text-only .so dirs"; fi
printf '%s\n' "$ISS_LPT/usr/lib/fake-electron" > "$ISS_LPC"
"$PRX" login "$ISS_LPN" -- x > "$IG/lp2" 2>&1 || true
if [ "$(head -n 1 "$ISS_LPC" 2>/dev/null)" = "# prx-libpath-v2" ] && ! grep -q fake-electron "$ISS_LPC"; then ok "an older libpath cache is rebuilt on login"; else cat "$ISS_LPC" >&2; fail "an older libpath cache is rebuilt on login"; fi
if grep -qxF 'exe=/usr/bin/bash' "$IG/lp1"; then ok "login: the initial shell's /proc/self/exe is the real file (/usr/bin/bash)"; else cat "$IG/lp1" >&2; fail "login: the initial shell's /proc/self/exe is the real file (/usr/bin/bash)"; fi
PRX_CHROMIUM_COMPAT=0 PRX_CHROMIUM_FLAGS='--test-type --use-gl=angle' "$PRX" login "$ISS_LPN" -- x > "$IG/lp3" 2>&1 || true
if grep -qxF 'env=PRX_CHROMIUM_COMPAT=0' "$IG/lp3" && grep -qxF 'env=PRX_CHROMIUM_FLAGS=--test-type --use-gl=angle' "$IG/lp3"; then ok "login passes PRX_CHROMIUM_COMPAT and PRX_CHROMIUM_FLAGS to the guest"; else cat "$IG/lp3" >&2; fail "login passes PRX_CHROMIUM_COMPAT and PRX_CHROMIUM_FLAGS to the guest"; fi
PRX_CHROMIUM_FLAGS=from-host "$PRX" login "$ISS_LPN" -e PRX_CHROMIUM_FLAGS=from-e -- x > "$IG/lp4" 2>&1 || true
if grep -qxF 'env=PRX_CHROMIUM_FLAGS=from-e' "$IG/lp4" && ! grep -q from-host "$IG/lp4"; then ok "login: -e PRX_CHROMIUM_FLAGS wins over the caller's value"; else cat "$IG/lp4" >&2; fail "login: -e PRX_CHROMIUM_FLAGS wins over the caller's value"; fi
"$PRX" remove "$ISS_LPN" >/dev/null 2>&1 || true
# kill_guard in a real glibc guest: bash's kill builtin goes through the shim's kill(). The victim is a host process in
# its own session, so it is neither in the guest's group nor a guest process
setsid sleep 300 & KG_D=$!
iss_run 'kill -0 -1 2>&1; echo rc=$?' > "$IG/kg1" 2>&1 || true
if grep -qF 'prx: blocked kill(-1, 0)' "$IG/kg1" && grep -qxF 'rc=1' "$IG/kg1"; then ok "kill_guard: kill -0 -1 in the guest is refused with EPERM"; else cat "$IG/kg1" >&2; fail "kill_guard: kill -0 -1 in the guest is refused with EPERM"; fi
iss_run "kill -TERM $KG_D 2>&1; echo rc=\$?" > "$IG/kg2" 2>&1 || true
if grep -qxF 'rc=1' "$IG/kg2" && kill -0 "$KG_D" 2>/dev/null; then ok "kill_guard: kill -TERM to a host process is refused and the process lives"; else cat "$IG/kg2" >&2; fail "kill_guard: kill -TERM to a host process is refused and the process lives"; fi
iss_run "kill -0 $KG_D 2>&1; echo rc=\$?" > "$IG/kg3" 2>&1 || true
if grep -qxF 'rc=0' "$IG/kg3"; then ok "kill_guard: kill -0 to a host process is allowed"; else cat "$IG/kg3" >&2; fail "kill_guard: kill -0 to a host process is allowed"; fi
iss_run 'sleep 100 & c=$!; kill -TERM $c 2>&1; echo rc=$?' > "$IG/kg4" 2>&1 || true
if grep -qxF 'rc=0' "$IG/kg4"; then ok "kill_guard: the guest's own child is signalled"; else cat "$IG/kg4" >&2; fail "kill_guard: the guest's own child is signalled"; fi
iss_run 'kill -0 -1 2>&1; echo rc=$?' PRX_ALLOW_KILL_ALL=1 > "$IG/kg5" 2>&1 || true
if grep -qxF 'rc=0' "$IG/kg5"; then ok "kill_guard: PRX_ALLOW_KILL_ALL=1 allows kill -0 -1"; else cat "$IG/kg5" >&2; fail "kill_guard: PRX_ALLOW_KILL_ALL=1 allows kill -0 -1"; fi
kill -KILL "$KG_D" 2>/dev/null || true; wait "$KG_D" 2>/dev/null || true; KG_D=""
# non-interactive login (stdin is a pipe, no terminal): the guest leads its own session and process group, the stdin
# pipe reaches it and its exit status comes back. The guest is a small probe that prints its ids, copies stdin, exits 7.
PG_N=iss-pg; PG_T="$IG/pg"
mkdir -p "$PG_T/lib" "$PG_T/usr/bin" "$PG_T/usr/lib/aarch64-linux-gnu" "$PG_T/etc"
cp -L "$ISS_LD" "$PG_T/lib/ld-linux-aarch64.so.1"
cp -L "$ISS_LIBC" "$PG_T/usr/lib/aarch64-linux-gnu/libc.so.6"
echo 'PRETTY_NAME="prx pgid probe"' > "$PG_T/etc/os-release"
cat > "$IG/pgprobe.c" <<'EOF'
/* pgprobe.c - glibc test guest for tests/smoke.sh: prints "pid= pgid= sid=", copies stdin to stdout, exits 7.
 * Freestanding aarch64, linked against libc.so.6 only so that ld.so maps libc (as tests/dynargs.c). */
static long sys4(long n, long a, long b, long c) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    __asm__ volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
    return x0;
}
static void put(const char*s) {
    long n = 0;
    while (s[n]) n++;
    sys4(64, 1, (long) s, n);
}
static void putnum(long v) {
    char b[24];
    int i = sizeof b - 1;
    b[i] = 0;
    do {
        b[--i] = (char) ('0' + v % 10);
        v /= 10;
    } while (v);
    put(b + i);
}
__asm__(".text\n.global _start\n_start:\n mov x0, sp\n bl pg_main\n");
void pg_main(long*sp) __attribute__((noreturn, used));
void pg_main(long*sp) {
    char buf[256];
    long n;
    (void) sp;
    put("pid="); putnum(sys4(172, 0, 0, 0));
    put(" pgid="); putnum(sys4(155, 0, 0, 0));
    put(" sid="); putnum(sys4(156, 0, 0, 0));
    put("\n");
    while ((n = sys4(63, 0, (long) buf, sizeof buf)) > 0) sys4(64, 1, (long) buf, n);
    sys4(94, 7, 0, 0);
    for (;;) {
    }
}
EOF
if "${ISS_CC[@]}" -o "$PG_T/usr/bin/bash" "$IG/pgprobe.c" "$ISS_LIBC" 2>"$IG/cc.err" && tar -C "$PG_T" -czf "$IG/pg.tgz" . && "$PRX" install "$PG_N" "$IG/pg.tgz" >/dev/null 2>&1; then
  rc=0; echo hi | "$PRX" login "$PG_N" -- x > "$IG/pg1" 2>"$IG/pg1.err" || rc=$?
  gl="$(sed -n 's/^pid=\([0-9]*\) pgid=\([0-9]*\) sid=\([0-9]*\)$/\1 \2 \3/p' "$IG/pg1" | head -n 1)"
  caller_pg="$(awk '{print $5}' "/proc/$$/stat")"
  read -r gp gpg gs <<< "$gl" || true
  if [ "$rc" = 7 ] && grep -qxF hi "$IG/pg1" && [ -n "$gp" ] && [ "$gpg" = "$gp" ] && [ "$gs" = "$gp" ] && [ "$gpg" != "$caller_pg" ]; then
    ok "login, non-interactive: the guest leads its own session and process group, stdin reaches it, exit status 7 is kept"
  else
    cat "$IG/pg1" "$IG/pg1.err" >&2; echo "rc=$rc caller_pgid=$caller_pg" >&2; fail "login, non-interactive: the guest leads its own session and process group, stdin reaches it, exit status 7 is kept"
  fi
  "$PRX" remove "$PG_N" >/dev/null 2>&1 || true
else
  cat "$IG/cc.err" >&2; fail "login, non-interactive: build or install the pgid probe"
fi
else
skip "issue3 checks: skipped (set PRX_TEST_GLIBC_ROOTFS to a glibc rootfs to run)"
fi

# shim: /proc/sys/kernel/overflowuid and overflowgid read 65534 when the host denies them (bwrap reads them for its uid map)
grep -qF '{"/proc/sys/kernel/overflowuid", "65534\n"}' "$HERE/src/shim/procfs.h" && grep -qF '{"/proc/sys/kernel/overflowgid", "65534\n"}' "$HERE/src/shim/procfs.h" \
  && ok "shim fallback table lists overflowuid and overflowgid" || fail "shim fallback table lists overflowuid and overflowgid"
OV_GR="${PRX_TEST_GLIBC_ROOTFS:-}"; OV_ARCH="$(uname -m)"
case "$OV_ARCH" in aarch64) OV_LDN=ld-linux-aarch64.so.1 ;; x86_64) OV_LDN=ld-linux-x86-64.so.2 ;; *) OV_LDN= ;; esac
if [ -n "$OV_GR" ] && [ -d "$OV_GR" ] && [ -n "$OV_LDN" ] && [ -x "$OV_GR/usr/bin/bash" ] && [ -f "$SHIMSO" ] && [ -x "$HOME/.local/share/prx/lib/ldpatch" ]; then
OV_GR="$(readlink -f "$OV_GR")"
OV_LP="$OV_GR/usr/lib/$OV_ARCH-linux-gnu:$OV_GR/lib/$OV_ARCH-linux-gnu"
OV_LD="$OV_GR/lib/$OV_LDN"; [ -e "$OV_LD" ] || OV_LD="$OV_GR/lib64/$OV_LDN"
OV_PL="$T/ov-ld.so"
if [ "$OV_ARCH" = aarch64 ]; then "$HOME/.local/share/prx/lib/ldpatch" "$(readlink -f "$OV_LD")" "$OV_PL" >/dev/null || fail "overflowuid: patch the loader"; else cp -L "$OV_LD" "$OV_PL"; fi
# the guest's bash builtin read(2)s the files through the shim; the host may deny them (Termux/SELinux), the guest must not
ov_out="$(env -i PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
  "PRX_ROOTFS=$OV_GR" "PRX_SHIM=$SHIMSO" "LD_PRELOAD=$SHIMSO" "PRX_LIBPATH=$OV_LP" \
  "PRX_LOADER=$OV_PL" PRX_SECCOMP=1 GLIBC_TUNABLES=glibc.pthread.rseq=0 \
  "$OV_PL" --library-path "$OV_LP" "$OV_GR/usr/bin/bash" -c 'read -r u < /proc/sys/kernel/overflowuid && read -r g < /proc/sys/kernel/overflowgid && echo "uid=$u gid=$g"' 2>&1 || true)"
if [ "$ov_out" = "uid=65534 gid=65534" ]; then ok "shim: guest reads overflowuid and overflowgid as 65534"; else echo "$ov_out" >&2; fail "shim: guest reads overflowuid and overflowgid as 65534"; fi
else
skip "overflowuid/overflowgid guest check: skipped (set PRX_TEST_GLIBC_ROOTFS to a glibc rootfs to run)"
fi

# ---- issue #5 part 1: virtual DRM render node (PRX_VIRT_DRM, src/shim/drm_virt.h) ---------------------------------
# the shim exports ioctl, mmap and mmap64 on aarch64 only (no-op stubs elsewhere, so no exports there)
if [ -f "$SHIMSO" ] && command -v nm >/dev/null 2>&1; then
  vd_syms="$(nm -D --defined-only "$SHIMSO" | awk '$2=="T"{print $3}')"
  vd_ok=1
  for s in ioctl mmap mmap64; do
    if [ "$(uname -m)" = aarch64 ]; then
      echo "$vd_syms" | grep -qx "$s" || vd_ok=0
    elif echo "$vd_syms" | grep -qx "$s"; then
      vd_ok=0
    fi
  done
  if [ "$vd_ok" = 1 ] && grep -qa PRX_VIRT_DRM_DRIVER "$SHIMSO"; then ok "PRX_VIRT_DRM: ioctl, mmap, mmap64 exported on aarch64 only"; else fail "PRX_VIRT_DRM: ioctl, mmap, mmap64 exported on aarch64 only"; fi
else
  skip "PRX_VIRT_DRM symbol check: skipped (no shim or no nm)"
fi
# the launch passes PRX_VIRT_DRM and PRX_VIRT_DRM_DRIVER from the caller, and nothing when they are unset
w="$(PRX_VIRT_DRM=1 PRX_VIRT_DRM_DRIVER=kgsl nlaunch pn "$T/mock/proot-plain")"
if echo "$w" | grep -qxF 'PRX_VIRT_DRM=1' && echo "$w" | grep -qxF 'PRX_VIRT_DRM_DRIVER=kgsl'; then ok "PRX_VIRT_DRM and PRX_VIRT_DRM_DRIVER reach the guest launch"; else fail "PRX_VIRT_DRM and PRX_VIRT_DRM_DRIVER reach the guest launch ($w)"; fi
w="$(nlaunch pn "$T/mock/proot-plain")"
if echo "$w" | grep -q '^PRX_VIRT_DRM'; then fail "PRX_VIRT_DRM unset: not passed to the guest"; else ok "PRX_VIRT_DRM unset: not passed to the guest"; fi
# guest (aarch64, needs a glibc rootfs, only read): the fake tree is written to a scratch root under $T, never into
# PRX_TEST_GLIBC_ROOTFS. The checks are bash builtins: -c stats the render node as a character device, and -ef
# compares the sysfs bus link with /sys/bus/platform.
VD_GR="${PRX_TEST_GLIBC_ROOTFS:-}"; VD_ARCH="$(uname -m)"
if [ "$VD_ARCH" = aarch64 ] && [ -n "$VD_GR" ] && [ -d "$VD_GR" ] && [ -x "$VD_GR/usr/bin/bash" ] && [ -f "$SHIMSO" ] && [ -x "$HOME/.local/share/prx/lib/ldpatch" ]; then
VD_GR="$(readlink -f "$VD_GR")"
VD_LP="$VD_GR/usr/lib/aarch64-linux-gnu:$VD_GR/lib/aarch64-linux-gnu"
VD_LD="$VD_GR/lib/ld-linux-aarch64.so.1"; [ -e "$VD_LD" ] || VD_LD="$VD_GR/lib64/ld-linux-aarch64.so.1"
VD_PL="$T/vd-ld.so"
"$HOME/.local/share/prx/lib/ldpatch" "$(readlink -f "$VD_LD")" "$VD_PL" >/dev/null || fail "PRX_VIRT_DRM: patch the loader"
mkdir -p "$T/vdrm-root/dev/shm"
vd_out="$(env -i PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
  "PRX_ROOTFS=$T/vdrm-root" "PRX_SHIM=$SHIMSO" "LD_PRELOAD=$SHIMSO" "PRX_LIBPATH=$VD_LP" \
  "PRX_LOADER=$VD_PL" PRX_SECCOMP=1 GLIBC_TUNABLES=glibc.pthread.rseq=0 PRX_VIRT_DRM=1 PRX_VIRT_DRM_DRIVER=kgsl \
  "$VD_PL" --library-path "$VD_LP" "$VD_GR/usr/bin/bash" -c \
  'c=n; [ -c /dev/dri/renderD128 ] && c=y; s=n; [ /sys/dev/char/226:128/subsystem -ef /sys/bus/platform ] && s=y; echo "chr=$c subsystem=$s"' 2>&1 || true)"
if [ "$vd_out" = "chr=y subsystem=y" ]; then ok "PRX_VIRT_DRM: guest sees /dev/dri/renderD128 as a character device and its sysfs bus link"; else echo "$vd_out" >&2; fail "PRX_VIRT_DRM: guest sees /dev/dri/renderD128 as a character device and its sysfs bus link"; fi
else
skip "PRX_VIRT_DRM guest check: skipped (set PRX_TEST_GLIBC_ROOTFS to a glibc rootfs to run)"
fi

"$PRX" remove pn >/dev/null 2>&1 || true
"$PRX" remove pq >/dev/null 2>&1 || true

"$PRX" remove t1 >/dev/null 2>&1 && "$PRX" remove t2 >/dev/null 2>&1
[ "$("$PRX" list)" = "(no rootfs installed yet)" ] || [ -z "$("$PRX" list | grep -E '^t[12]$')" ] && ok "remove"

echo "all $pass checks passed, $skp skipped"
