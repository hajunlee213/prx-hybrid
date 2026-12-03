#!/usr/bin/env bash
# go-route-e2e.sh - end-to-end checks of the Go route through an installed prx (see src/shim/route.h).
# A dynamic Go ELF (cgo, PT_INTERP) is not run on the shim: it goes to the proot fallback, fully traced,
# without --prx-escape, with LD_PRELOAD dropped and PROOT_TMP_DIR set, so it sees the guest's os-release.
# The negative control puts the same program in PRX_PROOT_SKIP (plain shim): TracerPid 0, nothing else checked.
# Optional: a static Go build goes through proot-prx --prx-escape (only with a proot that answers contract 1).
# Needs an installed prx, a glibc rootfs (default: debian) with go and gcc (cgo). Skips when one is missing.
set -u
PRX="${PRX:-$HOME/.local/bin/prx}"
NAME="${PRX_E2E_ROOTFS:-debian}"
ROOT="${PRX_HOME:-$HOME/.local/share/prx}/rootfs/$NAME"
pass=0 fail=0 sk=0
ok()  { pass=$((pass+1)); echo "ok   - $1"; }
bad() { fail=$((fail+1)); echo "FAIL - $1"; }
skipc() { sk=$((sk+1)); echo "skip - $1"; }
skip() { echo "skip - $1"; exit 0; }

[ -x "$PRX" ] || skip "no installed prx at $PRX"
[ -d "$ROOT/usr/bin" ] || skip "no rootfs $ROOT"
[ -x "$ROOT/usr/bin/go" ] || skip "no go in the rootfs ($NAME)"
[ -x "$ROOT/usr/bin/gcc" ] || skip "no gcc in the rootfs ($NAME): cgo needs it"
[ -x "$ROOT/usr/bin/readelf" ] || skip "no readelf in the rootfs ($NAME)"

work="$(mktemp -d "${TMPDIR:-/tmp}/go-route-e2e.XXXXXX")" || skip "cannot create a temp dir"
hostdir=""
cleanup() {
  case "$hostdir" in "$ROOT"/tmp/prxfe/wb-go-route-*) rm -rf -- "$hostdir" ;; esac
  rmdir "$work" 2>/dev/null || true
}
trap cleanup EXIT

# a new guest directory for the test; the host side of /tmp/prxfe/... is under the rootfs
mkdir -p "$ROOT/tmp/prxfe" && mkdir "$ROOT/tmp/prxfe/wb-go-route-$$" || skip "cannot create a guest tmp dir"
hostdir="$ROOT/tmp/prxfe/wb-go-route-$$"
guest="/tmp/prxfe/wb-go-route-$$"

# sources: one shared main.go, cgo only in cgo_on.go (CGO_ENABLED=1) and a no-op in cgo_off.go (CGO_ENABLED=0)
cat > "$hostdir/go.mod" <<'EOF'
module prxgoroute

go 1.24
EOF
cat > "$hostdir/cgo_on.go" <<'EOF'
//go:build cgo

package main

/*
#include <stdlib.h>
*/
import "C"

func cgoLoad() {
	C.free(C.malloc(16))
}
EOF
cat > "$hostdir/cgo_off.go" <<'EOF'
//go:build !cgo

package main

func cgoLoad() {}
EOF
cat > "$hostdir/main.go" <<'EOF'
package main

import (
	"fmt"
	"os"
	"strings"
)

func main() {
	cgoLoad()
	st, _ := os.ReadFile("/proc/self/status")
	tp := "0"
	for _, l := range strings.Split(string(st), "\n") {
		if strings.HasPrefix(l, "TracerPid:") {
			tp = strings.TrimSpace(strings.TrimPrefix(l, "TracerPid:"))
		}
	}
	cl, _ := os.ReadFile("/proc/" + tp + "/cmdline")
	fmt.Printf("TRACERPID %s\n", tp)
	fmt.Printf("TRACER_CMD %s\n", strings.TrimSpace(strings.ReplaceAll(string(cl), "\x00", " ")))
	fmt.Printf("LD_PRELOAD %v\n", os.Getenv("LD_PRELOAD") != "")
	fmt.Printf("PROOT_TMP_DIR %v\n", os.Getenv("PROOT_TMP_DIR") != "")
	osr, err := os.ReadFile("/etc/os-release")
	if err != nil {
		fmt.Printf("OS_ID ERR %v\n", err)
		os.Exit(1)
	}
	for _, l := range strings.Split(string(osr), "\n") {
		if strings.HasPrefix(l, "ID=") {
			fmt.Printf("OS_ID %s\n", l)
			break
		}
	}
}
EOF

run() { timeout 300 "$PRX" login "$NAME" "$@" 2>&1; }
gobuild() { # gobuild OUT CGO_ENABLED: build the program in the guest (go cache and GOPATH inside the test dir)
  timeout 900 "$PRX" login "$NAME" -w "$guest" -e CGO_ENABLED="$2" -e GOCACHE="$guest/cache" -e GOPATH="$guest/gopath" \
    -e GOTOOLCHAIN=local -e GOFLAGS=-buildvcs=false -- /usr/bin/go build -o "$guest/$1" . 2>&1
}

# 1. build the dynamic (cgo) program once; it is cached in the test dir and reused below
out="$(gobuild go-route-prog 1)"; rc=$?
if [ "$rc" = 0 ] && [ -x "$hostdir/go-route-prog" ]; then ok "built go-route-prog (cgo, CGO_ENABLED=1) in the guest"
else bad "build go-route-prog (rc=$rc)"; printf '%s\n' "$out" | sed 's/^/       /'; echo "$pass passed, $fail failed, $sk skipped"; exit 1
fi

# 1a. it is a dynamic ELF with PT_INTERP and a Go binary (readelf in the guest, go version reads the Go build info)
out="$(run -- /bin/sh -c "readelf -l '$guest/go-route-prog' | grep -c 'Requesting program interpreter'; go version '$guest/go-route-prog'")"
if printf '%s\n' "$out" | head -n 1 | grep -qx 1 && printf '%s\n' "$out" | grep -q 'go-route-prog: go1\.'; then
  ok "dynamic Go ELF: PT_INTERP present and go version reads its build info"
else bad "dynamic Go ELF check"; printf '%s\n' "$out" | sed 's/^/       /'; fi

# 2. default (auto) proot: the program is traced by proot without --prx-escape, LD_PRELOAD dropped, rootfs visible
out="$(run -- "$guest/go-route-prog")"; rc=$?
tp="$(printf '%s\n' "$out" | sed -n 's/^TRACERPID //p' | head -n 1)"
tcmd="$(printf '%s\n' "$out" | sed -n 's/^TRACER_CMD //p' | head -n 1)"
if [ -n "$tp" ] && [ "$tp" != 0 ] && printf '%s' "$tcmd" | grep -q proot; then ok "auto: TracerPid $tp, tracer is proot"
else bad "auto: TracerPid/tracer (TracerPid=$tp)"; printf '%s\n' "$out" | sed 's/^/       /'; fi
if printf '%s' "$tcmd" | grep -q -- '--prx-escape'; then bad "auto: tracer has --prx-escape (dynamic Go must stay traced)"; printf '%s\n' "$out" | sed 's/^/       /'
else ok "auto: tracer cmdline has no --prx-escape"; fi
if printf '%s\n' "$out" | grep -qx 'LD_PRELOAD false' && printf '%s\n' "$out" | grep -qx 'PROOT_TMP_DIR true'; then ok "auto: LD_PRELOAD unset, PROOT_TMP_DIR set"
else bad "auto: environment (LD_PRELOAD / PROOT_TMP_DIR)"; printf '%s\n' "$out" | sed 's/^/       /'; fi
if printf '%s\n' "$out" | grep -qx 'OS_ID ID=debian'; then ok "auto: os-release is the guest's (ID=debian)"
else bad "auto: os-release is not ID=debian"; printf '%s\n' "$out" | sed 's/^/       /'; fi
if [ "$rc" = 0 ]; then ok "auto: exit status 0"; else bad "auto: exit status $rc"; printf '%s\n' "$out" | sed 's/^/       /'; fi

# 3. negative control: the same program on the plain shim (PRX_PROOT_SKIP names its guest path): not traced
out="$(run -e PRX_PROOT_SKIP="$guest/go-route-prog" -- "$guest/go-route-prog")"
if printf '%s\n' "$out" | grep -qx 'TRACERPID 0'; then ok "PRX_PROOT_SKIP: TracerPid 0 (plain shim, no proot)"
else bad "PRX_PROOT_SKIP: TracerPid is not 0"; printf '%s\n' "$out" | sed 's/^/       /'; fi

# 4. optional: a static Go build (CGO_ENABLED=0) is run under proot-prx with --prx-escape
p="${PRX_PROOT:-$(command -v proot-prx || true)}"
got=""
[ -n "$p" ] && got="$("$p" --prx-escape-version 2>/dev/null </dev/null | head -n 1 || true)"
if [ "$got" != 1 ]; then
  skipc "static Go with --prx-escape (no proot-prx answering contract 1; found '${p:-none}')"
else
  out="$(gobuild go-route-static 0)"; rc=$?
  if [ "$rc" != 0 ] || [ ! -x "$hostdir/go-route-static" ]; then bad "build go-route-static (CGO_ENABLED=0, rc=$rc)"; printf '%s\n' "$out" | sed 's/^/       /'
  else
    out="$(run -- /bin/sh -c "readelf -l '$guest/go-route-static' | grep -c 'Requesting program interpreter'")"
    if [ "$(printf '%s\n' "$out" | head -n 1)" = 0 ]; then
      out="$(run -- "$guest/go-route-static")"; rc=$?
      tp="$(printf '%s\n' "$out" | sed -n 's/^TRACERPID //p' | head -n 1)"
      tcmd="$(printf '%s\n' "$out" | sed -n 's/^TRACER_CMD //p' | head -n 1)"
      if [ -n "$tp" ] && [ "$tp" != 0 ] && printf '%s' "$tcmd" | grep -q -- '--prx-escape'; then ok "static Go: traced by proot --prx-escape"
      else bad "static Go: no proot --prx-escape tracer (TracerPid=$tp)"; printf '%s\n' "$out" | sed 's/^/       /'; fi
      if [ "$rc" = 0 ] && printf '%s\n' "$out" | grep -qx 'OS_ID ID=debian'; then ok "static Go: exit 0, os-release ID=debian"
      else bad "static Go: exit $rc or os-release"; printf '%s\n' "$out" | sed 's/^/       /'; fi
    else bad "static Go build has a PT_INTERP"; fi
  fi
fi

echo "$pass passed, $fail failed, $sk skipped"
[ "$fail" = 0 ]
