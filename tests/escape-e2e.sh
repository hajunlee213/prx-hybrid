#!/usr/bin/env bash
# escape-e2e.sh - end-to-end checks of the proot --prx-escape path through an installed prx.
# Needs an installed prx, a glibc rootfs (default: debian), clang and a proot-prx that answers
# `--prx-escape-version` with the current escape contract (1, PRX_ESC_CONTRACT in prx). PRX_PROOT picks
# the proot (default: proot-prx in PATH). Skips when any of them is missing, and also when the found
# proot reports another contract version (rebuild proot-prx: make install-proot-prx).
set -u
PRX="${PRX:-$HOME/.local/bin/prx}"
NAME="${PRX_E2E_ROOTFS:-debian}"
ROOT="${PRX_HOME:-$HOME/.local/share/prx}/rootfs/$NAME"
here="$(cd "$(dirname "$0")" && pwd)"
pass=0 fail=0
ok()  { pass=$((pass+1)); echo "ok   - $1"; }
bad() { fail=$((fail+1)); echo "FAIL - $1"; }
skip() { echo "skip - $1"; exit 0; }

[ -x "$PRX" ] || skip "no installed prx at $PRX"
[ -d "$ROOT/usr/bin" ] || skip "no rootfs $ROOT"
p="${PRX_PROOT:-$(command -v proot-prx || true)}"
[ -n "$p" ] && "$p" --help 2>&1 | grep -q -- --prx-escape || skip "no proot with --prx-escape"
got="$("$p" --prx-escape-version 2>/dev/null </dev/null | head -n 1 || true)"
[ "$got" = 1 ] || skip "proot at $p answers --prx-escape-version with '${got:-nothing}', this test needs contract 1 (rebuild proot-prx)"
command -v clang >/dev/null || skip "no clang"
[ "$(uname -m)" = aarch64 ] || skip "--prx-escape is aarch64 only"

# static body at a low address: N raw openat of a path, then raw execve of the rest
body="$ROOT/tmp/prx-e2e-lowbody"
clang -static -nostdlib -ffreestanding -fno-builtin -fno-stack-protector -fno-pie -O2 \
  -Wl,--image-base=0x400000 -o "$body" "$here/escape-lowbody.c" || skip "cannot build the low body"
trap 'rm -f "$body" "$ROOT/tmp/prx-e2e.sh"' EXIT
B=/tmp/prx-e2e-lowbody
run() { timeout 180 "$PRX" login "$NAME" "$@" 2>&1; }

out="$(run -- $B 3 /etc/debian_version -- /usr/bin/bash -c 'grep TracerPid /proc/self/status; echo "pre=${LD_PRELOAD:+set}"; cat /etc/debian_version >/dev/null && echo cat-ok')"
case "$out" in *"first_rc=3 errs=0"*) ok "static body: raw openat translated under proot" ;; *) bad "static body openat: $out" ;; esac
case "$out" in *"TracerPid:	0"*) ok "dynamic child escapes (TracerPid 0)" ;; *) bad "escape TracerPid: $out" ;; esac
case "$out" in *pre=set*cat-ok*) ok "escaped child runs with the shim" ;; *) bad "escaped shim: $out" ;; esac

out="$(run -e PRX_PROOT_ESCAPE=0 -- $B 1 /etc/debian_version -- /usr/bin/bash -c 'grep TracerPid /proc/self/status')"
case "$out" in *"TracerPid:	0"*) bad "PRX_PROOT_ESCAPE=0 still escapes: $out" ;; *TracerPid*) ok "PRX_PROOT_ESCAPE=0 keeps the child under proot" ;; *) bad "escape=0: $out" ;; esac

out="$(run -- $B 1 /etc/debian_version -- /usr/bin/bash -c "$B 1 /etc/debian_version -- /usr/bin/bash -c 'grep TracerPid /proc/self/status; cat /etc/debian_version >/dev/null && echo nested-ok'")"
case "$out" in *"TracerPid:	0"*nested-ok*) ok "static exec from an escaped tree gets a new proot, its child escapes" ;; *) bad "nested: $out" ;; esac

out="$(run -- $B 1 /etc/debian_version -- /usr/bin/bash -c "env -i $B 1 /etc/debian_version -- /usr/bin/cat /etc/debian_version >/dev/null; echo rc=\$?")"
case "$out" in *rc=0*) ok "env -i: escaped child still gets the shim environment" ;; *) bad "env -i: $out" ;; esac

printf '#!/bin/sh\ngrep TracerPid /proc/self/status\n' > "$ROOT/tmp/prx-e2e.sh"; chmod +x "$ROOT/tmp/prx-e2e.sh"
out="$(run -- $B 1 /etc/debian_version -- /tmp/prx-e2e.sh)"
case "$out" in *"TracerPid:	0"*) ok "#! script target escapes" ;; *) bad "script: $out" ;; esac

out="$(run -- /usr/bin/bash -c "$B 1 /etc/debian_version -- /nonexistent; echo rc=\$?")"
case "$out" in *rc=127*) ok "missing target: execve fails in the body (ENOENT)" ;; *) bad "missing: $out" ;; esac

echo "$pass passed, $fail failed"
[ "$fail" = 0 ]
