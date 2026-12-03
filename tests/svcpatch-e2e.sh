#!/usr/bin/env bash
# svcpatch-e2e.sh - end-to-end checks of PRX_RAWSYS (svcpatch) through an installed prx.
# The raw svc sites of a dynamic program are patched, so the shim translates the guest paths they use
# (see man prx.1). Needs an installed prx, an aarch64 glibc rootfs (default: debian), clang with lld.
# Skips when one of them is missing. tests/svcpatch_t.c is built against the rootfs's libc.so.6, because
# a rootfs has no crt files or libc.so linker script.
# PRX_TEST_SVCPATCH_BIN=DIR also runs the real-tool cases; DIR holds aarch64 glibc ruff, bun and mise.
# Automatic detection (PRX_SVCPATCH unset = list + auto): cases 2-4 use a program that is not in PRX_RAWSYS.
# The baseline with -e PRX_SVCPATCH=0 -e PRX_PROOT=0 (the tool still listed in PRX_RAWSYS, svcpatch off,
# proot off) is expected to fail the raw path cases: without the patch those svc calls are not translated.
set -u
PRX="${PRX:-$HOME/.local/bin/prx}"
NAME="${PRX_E2E_ROOTFS:-debian}"
ROOT="${PRX_HOME:-$HOME/.local/share/prx}/rootfs/$NAME"
here="$(cd "$(dirname "$0")" && pwd)"
NCASES=7
pass=0 fail=0
ok()  { pass=$((pass+1)); echo "ok   - $1"; }
bad() { fail=$((fail+1)); echo "FAIL - $1"; }
skip() { echo "skip - $1"; exit 0; }

[ -x "$PRX" ] || skip "no installed prx at $PRX"
[ -d "$ROOT/usr/bin" ] || skip "no rootfs $ROOT"
command -v clang >/dev/null || skip "no clang"
command -v ld.lld >/dev/null || skip "no ld.lld (clang -fuse-ld=lld)"
[ "$(uname -m)" = aarch64 ] || skip "svcpatch is aarch64 only"
LIBC="$ROOT/usr/lib/aarch64-linux-gnu/libc.so.6"
[ -f "$LIBC" ] || skip "no glibc libc.so.6 in the rootfs ($LIBC)"

work="$(mktemp -d "${TMPDIR:-/tmp}/svcpatch-e2e.XXXXXX")" || skip "cannot create a temp dir"
hostdir=""
cleanup() {
  rm -f "$work/svcpatch_t" "$work/build.log"
  rmdir "$work" 2>/dev/null || true
  case "$hostdir" in "$ROOT"/tmp/prxfe/wb-svcpatch-*) rm -rf -- "$hostdir" ;; esac
}
trap cleanup EXIT

# build: aarch64, dynamic, PT_INTERP as the guest's own loader expects; entry and libc come from the rootfs
bin="$work/svcpatch_t"
if clang --target=aarch64-linux-gnu -fuse-ld=lld -O2 -fno-stack-protector -nostartfiles -nostdlib \
    -Wl,--dynamic-linker=/lib/ld-linux-aarch64.so.1 -o "$bin" "$here/svcpatch_t.c" "$LIBC" 2>"$work/build.log" \
    && grep -aq /lib/ld-linux-aarch64.so.1 "$bin"; then
  ok "built svcpatch_t (aarch64, dynamic, PT_INTERP /lib/ld-linux-aarch64.so.1)"
else
  cat "$work/build.log"
  bad "build svcpatch_t with clang against $LIBC"
  echo "$pass passed, $fail failed"
  exit 1
fi

# a new guest directory for the test; the host side of /tmp/prxfe/... is under the rootfs
mkdir -p "$ROOT/tmp/prxfe" && mkdir "$ROOT/tmp/prxfe/wb-svcpatch-$$" || skip "cannot create a guest tmp dir"
hostdir="$ROOT/tmp/prxfe/wb-svcpatch-$$"
guest="/tmp/prxfe/wb-svcpatch-$$"
cp "$bin" "$hostdir/svcpatch_t"

run() { timeout 180 "$PRX" login "$NAME" "$@" 2>&1; }

# 1. with PRX_RAWSYS=svcpatch_t: every case passes and the program is not traced
out="$(run -e PRX_RAWSYS=svcpatch_t -- "$guest/svcpatch_t" "$guest")"; rc=$?
case "$out" in
  *"SUMMARY pass=$NCASES fail=0"*) [ "$rc" = 0 ] && ok "svcpatch_t: all $NCASES raw svc cases pass under PRX_RAWSYS" || bad "svcpatch_t: summary ok but exit $rc" ;;
  *) bad "svcpatch_t under PRX_RAWSYS (rc=$rc)"; printf '%s\n' "$out" | sed 's/^/       /' ;;
esac
if printf '%s\n' "$out" | grep -qx 'TRACERPID 0'; then ok "svcpatch_t: TracerPid 0 (no ptrace)"; else bad "svcpatch_t: TracerPid is not 0"; printf '%s\n' "$out" | sed 's/^/       /'; fi

# 2. baseline with svcpatch off and no proot: the raw guest path calls are not translated, the controls still pass
out="$(run -e PRX_RAWSYS=svcpatch_t -e PRX_SVCPATCH=0 -e PRX_PROOT=0 -- "$guest/svcpatch_t" "$guest")"
for c in openat-abs renameat-tmp newfstatat-abs fork-raw-path; do
  if printf '%s\n' "$out" | grep -q "^FAIL $c "; then ok "without svcpatch: $c fails (raw guest path untranslated, expected)"; else bad "without svcpatch: $c should fail"; printf '%s\n' "$out" | sed 's/^/       /'; fi
done
for c in getppid-raw sigtrap-app raw-clone; do
  if printf '%s\n' "$out" | grep -qx "PASS $c"; then ok "without svcpatch: control $c still passes"; else bad "without svcpatch: control $c"; printf '%s\n' "$out" | sed 's/^/       /'; fi
done

# 2a. automatic detection: svcpatch_t is not in PRX_RAWSYS (preset off, list empty); its path sites are patched
run_nopreset() { env PRX_RAWSYS_PRESET=0 timeout 180 "$PRX" login "$NAME" "$@" 2>&1; }
out="$(run_nopreset -e PRX_RAWSYS= -e PRX_SVCPATCH_DEBUG=1 -- "$guest/svcpatch_t" "$guest")"; rc=$?
case "$out" in
  *"SUMMARY pass=$NCASES fail=0"*) [ "$rc" = 0 ] && ok "auto: unlisted svcpatch_t passes all $NCASES raw svc cases" || bad "auto: summary ok but exit $rc" ;;
  *) bad "auto: unlisted svcpatch_t (rc=$rc)"; printf '%s\n' "$out" | sed 's/^/       /' ;;
esac
if printf '%s\n' "$out" | grep -q 'svcpatch: main=.* mode=auto '; then ok "auto: svcpatch line says mode=auto"; else bad "auto: no mode=auto svcpatch line"; printf '%s\n' "$out" | sed 's/^/       /'; fi

# 2b. the same program with PRX_SVCPATCH=list: no automatic detection, so it is not patched
out="$(run_nopreset -e PRX_RAWSYS= -e PRX_SVCPATCH=list -e PRX_SVCPATCH_DEBUG=1 -- "$guest/svcpatch_t" "$guest")"
if printf '%s\n' "$out" | grep -q 'svcpatch: main='; then bad "list: unlisted svcpatch_t was patched"; printf '%s\n' "$out" | sed 's/^/       /'
elif printf '%s\n' "$out" | grep -q "^FAIL openat-abs "; then ok "list: unlisted svcpatch_t is not patched (no svcpatch line, raw path case fails)"
else bad "list: expected the raw path case to fail without a patch"; printf '%s\n' "$out" | sed 's/^/       /'; fi

# 2c. a plain glibc program: not patched, and its site scan is cached (second run is a cache hit)
out1="$(run -e PRX_SVCPATCH_DEBUG=2 -- /bin/true)"
out2="$(run -e PRX_SVCPATCH_DEBUG=2 -- /bin/true)"
if printf '%s\n%s\n' "$out1" "$out2" | grep -q 'svcpatch: main='; then bad "plain: /bin/true was patched"; printf '%s\n' "$out1" "$out2" | sed 's/^/       /'
elif printf '%s\n' "$out1" | grep -q 'svcpatch: auto skip '; then ok "plain: /bin/true is not patched (auto skip)"
else bad "plain: no auto skip line for /bin/true"; printf '%s\n' "$out1" | sed 's/^/       /'; fi
if printf '%s\n' "$out2" | grep -q 'svcpatch: auto skip .* cache=hit'; then ok "plain: second run hits the site cache"; else bad "plain: second run is not a cache hit"; printf '%s\n' "$out2" | sed 's/^/       /'; fi

# 3. real tools (optional): the same translation is needed for the tools themselves
real_tools() {
  local tb="$1" bind out rc
  case "$tb" in *:*|*=*) skip "real tools: PRX_TEST_SVCPATCH_BIN must not contain ':' or '=' (prx -b)" ;; esac
  bind="$tb:/opt/svc-tools"

  printf 'x = 1\n' > "$hostdir/clean.py"
  out="$(run -b "$bind" -- /opt/svc-tools/ruff check "$guest/clean.py")"; rc=$?
  if [ "$rc" = 0 ] && printf '%s\n' "$out" | grep -q 'All checks passed'; then ok "real tool: ruff check <absolute guest path>"; else bad "ruff check <absolute guest path> (rc=$rc)"; printf '%s\n' "$out" | sed 's/^/       /'; fi

  out="$(run -b "$bind" -- /opt/svc-tools/bun -e 'process.stdout.write(String(require("fs").readdirSync("/usr").includes("bin")))')"; rc=$?
  if [ "$rc" = 0 ] && printf '%s\n' "$out" | grep -q 'true'; then ok "real tool: bun readdirSync(\"/usr\")"; else bad "bun readdirSync(\"/usr\") (rc=$rc)"; printf '%s\n' "$out" | sed 's/^/       /'; fi

  mkdir "$hostdir/bi" || bad "cannot create $hostdir/bi"
  out="$(run -b "$bind" -w "$guest/bi" -- /opt/svc-tools/bun init -y)"; rc=$?
  if [ "$rc" = 0 ] && [ -f "$hostdir/bi/package.json" ]; then ok "real tool: bun init -y in a new guest directory"; else bad "bun init -y (rc=$rc)"; printf '%s\n' "$out" | sed 's/^/       /'; fi

  out="$(run -b "$bind" -- /opt/svc-tools/mise --version)"; rc=$?
  if [ "$rc" = 0 ] && printf '%s\n' "$out" | grep -qE '[0-9]+\.[0-9]+'; then ok "real tool: mise --version"; else bad "mise --version (rc=$rc)"; printf '%s\n' "$out" | sed 's/^/       /'; fi

  out="$(run_nopreset -b "$bind" -e PRX_RAWSYS= -e PRX_SVCPATCH_DEBUG=1 -- /opt/svc-tools/ruff check "$guest/clean.py")"; rc=$?
  if [ "$rc" = 0 ] && printf '%s\n' "$out" | grep -q 'All checks passed' && printf '%s\n' "$out" | grep -q 'svcpatch: main=.* mode=auto '; then ok "real tool: ruff not in PRX_RAWSYS is patched automatically (mode=auto)"; else bad "ruff automatic (rc=$rc)"; printf '%s\n' "$out" | sed 's/^/       /'; fi
}
if [ -z "${PRX_TEST_SVCPATCH_BIN:-}" ]; then
  echo "skip - real tools (set PRX_TEST_SVCPATCH_BIN=DIR holding ruff, bun and mise)"
elif [ ! -x "$PRX_TEST_SVCPATCH_BIN/ruff" ] || [ ! -x "$PRX_TEST_SVCPATCH_BIN/bun" ] || [ ! -x "$PRX_TEST_SVCPATCH_BIN/mise" ]; then
  echo "skip - real tools: $PRX_TEST_SVCPATCH_BIN lacks ruff, bun or mise"
else
  real_tools "$PRX_TEST_SVCPATCH_BIN"
fi

echo "$pass passed, $fail failed"
[ "$fail" = 0 ]
