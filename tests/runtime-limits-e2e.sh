#!/usr/bin/env bash
# runtime-limits-e2e.sh - reproduction checks for the runtime limits of issue #2 (see docs/hajun/done/prx-runtime-limits-plan-2026-12-03.md).
# R1 is a regression check that passes today (shim route: sudo sees uid 0). R2-R4 are known failures (XFAIL) that
# reproduce the missing root on the proot route, the missing System D-Bus and the missing PackageKit. Each one must
# pass once its fix is present: R2 with the sudo bridge, R3 while the prx11 XFCE stack runs, R4 when the bus runs and
# the guest routes service activation through prx-dbus-helper (/etc/dbus-1/system-local.conf, plan T3).
# R3 passes while the prx11 XFCE stack runs: its xfce-session-start starts the System D-Bus (plan T2). The test does
# not start a bus of its own (it would share /run/dbus with a live stack and could leak a daemon).
# Optional bridge mode: RL_SUDO_BRIDGE_DIR=<running prx-sudo-daemon dir> and RL_SUDO_BRIDGE_GUESTBIN=<dir with the
# sudo wrapper and prx-sudo-client> run R2 through contrib/sudo-bridge, where it must pass.
# An xfail is expected to fail; an xpass (expected failure that passed) is printed loudly and is not counted as a FAIL,
# so the test can be updated when the limit is fixed. Only the summary line and the exit status decide the result.
# Needs an installed prx (default) or PRX=<wrapper> with PRX_HOME=<temp dir>, and a glibc rootfs (default: debian).
# Skips when one of them is missing, and skips a check when the guest lacks the tool it needs.
set -u
PRX="${PRX:-$HOME/.local/bin/prx}"
NAME="${PRX_E2E_ROOTFS:-debian}"
ROOT="${PRX_HOME:-$HOME/.local/share/prx}/rootfs/$NAME"
pass=0 fail=0 sk=0 xf=0 xp=0
ok()    { pass=$((pass+1)); echo "ok   - $1"; }
bad()   { fail=$((fail+1)); echo "FAIL - $1"; }
skipc() { sk=$((sk+1)); echo "skip - $1"; }
xfail() { xf=$((xf+1)); echo "xfail - $1"; }
xpass() { xp=$((xp+1)); echo "XPASS - $1: the expected failure passed, update tests/runtime-limits-e2e.sh" ; }
skip()  { echo "skip - $1"; exit 0; }

[ -x "$PRX" ] || skip "no installed prx at $PRX"
[ -d "$ROOT/usr/bin" ] || skip "no rootfs $ROOT"

work="$(mktemp -d "${TMPDIR:-/tmp}/runtime-limits-e2e.XXXXXX")" || skip "cannot create a temp dir"
cleanup() { rm -f "$work/cap"; rmdir "$work" 2>/dev/null || true; }
trap cleanup EXIT

# run: one prx login into the guest, output captured to a file in the temp dir. The outer timeout is above
# R4's own `timeout 45 pkcon` plus the login start-up, so it cannot cut R4 short.
RUN_TIMEOUT=120
run() {
  timeout "$RUN_TIMEOUT" "$PRX" login "$NAME" "$@" >"$work/cap" 2>&1; local rc=$?
  cat "$work/cap"; return "$rc"
}
# body: the output without the marker lines, for the failure report
body() { printf '%s\n' "$1" | grep -v -E '^(TRACER=|SUDO_RC=|SUDO_UID=|SOCK=|CALL_RC=|PKCON_RC=|HAVE |NO )' ; }
# show: first 2 lines of the failure output, indented
show() {
  local b; b="$(body "$1" | head -n 2)"
  if [ -z "$b" ]; then echo "       (no output)"; else printf '%s\n' "$b" | sed 's/^/       /'; fi
}

# 0. guest preflight: which tools the guest has (one login); a missing tool skips the checks that need it
pf="$(run --no-root-id -- bash -c 'for t in sudo dbus-send busctl pkcon; do if command -v "$t" >/dev/null 2>&1; then echo "HAVE $t"; else echo "NO $t"; fi; done')"
if ! printf '%s\n' "$pf" | grep -qE '^(HAVE|NO) pkcon$'; then
  bad "preflight: prx login gave no tool list"; show "$pf"
  echo "$pass passed, $fail failed, $sk skipped, $xf xfail, $xp xpass"; exit 1
fi
have() { printf '%s\n' "$pf" | grep -qx "HAVE $1"; }

# R1 (must pass): shim route. The first line is the host uid, the sudo line is 0.
if ! have sudo; then skipc "R1 shim: no sudo in the guest"
else
  host_uid="$(id -u)"
  out="$(run --no-root-id -- bash -c 'id -u; sudo -n id -u')"; rc=$?
  l1="$(printf '%s\n' "$out" | sed -n 1p)"; l2="$(printf '%s\n' "$out" | sed -n 2p)"
  if [ "$rc" = 0 ] && [ "$host_uid" != 0 ] && [ "$l1" = "$host_uid" ] && [ "$l2" = 0 ]; then
    ok "R1 shim: id -u is the host uid ($host_uid), sudo -n id -u is 0"
  else bad "R1 shim: id -u '$l1' (host $host_uid), sudo line '$l2', rc=$rc"; show "$out"; fi
fi

# R2 (XFAIL): proot route. bash is forced under proot; it must be traced, else the check is skipped.
# Bridge mode: with RL_SUDO_BRIDGE_DIR (dir of a running prx-sudo-daemon) and RL_SUDO_BRIDGE_GUESTBIN (dir holding
# the sudo wrapper and prx-sudo-client, see contrib/sudo-bridge/README.md), sudo is the bridge wrapper and R2 must
# PASS (ok/bad, no xfail). The same holds when the wrapper is installed as the guest's /usr/local/bin/sudo.
# Otherwise R2 stays XFAIL.
if ! have sudo; then skipc "R2 proot: no sudo in the guest"
else
  bridge=0
  bargs=()
  if [ -n "${RL_SUDO_BRIDGE_DIR:-}" ] || [ -n "${RL_SUDO_BRIDGE_GUESTBIN:-}" ]; then
    if [ -S "${RL_SUDO_BRIDGE_DIR:-/nonexistent}/sudo.sock" ] && [ -f "${RL_SUDO_BRIDGE_GUESTBIN:-/nonexistent}/sudo" ] \
       && [ -f "${RL_SUDO_BRIDGE_GUESTBIN:-/nonexistent}/prx-sudo-client" ]; then
      bridge=1
      bargs=(-b "$RL_SUDO_BRIDGE_DIR:/tmp/sb" -b "$RL_SUDO_BRIDGE_GUESTBIN:/tmp/sbin"
             -e SUDO_BRIDGE_SOCK=/tmp/sb/sudo.sock -e SUDO_BRIDGE_CLIENT=/tmp/sbin/prx-sudo-client)
    else
      bad "R2 bridge: RL_SUDO_BRIDGE_DIR needs a running daemon socket (sudo.sock) and RL_SUDO_BRIDGE_GUESTBIN needs sudo and prx-sudo-client"
      echo "$pass passed, $fail failed, $sk skipped, $xf xfail, $xp xpass"; exit 1
    fi
  elif grep -q 'prx bridge' "$ROOT/usr/local/bin/sudo" 2>/dev/null; then
    bridge=1   # bridge installed in the guest (contrib/sudo-bridge): the default socket and PATH apply, R2 must PASS
  fi
  r2='t=; while IFS= read -r l; do case $l in TracerPid:*) t=${l#TracerPid:};; esac; done < /proc/self/status
t=${t//[[:space:]]/}; echo "TRACER=$t"
o=$(sudo -n id -u 2>&1); echo "SUDO_RC=$?"; echo "SUDO_UID=$o"; echo "$o"'
  if [ "$bridge" = 1 ]; then r2='PATH=/tmp/sbin:$PATH; '"$r2"; fi
  out="$(run --no-root-id -e PRX_PROOT_FORCE=/usr/bin/bash ${bargs[@]+"${bargs[@]}"} -- /usr/bin/bash -c "$r2")"; rc=$?
  tr="$(printf '%s\n' "$out" | sed -n 's/^TRACER=//p' | head -n 1)"
  src="$(printf '%s\n' "$out" | sed -n 's/^SUDO_RC=//p' | head -n 1)"
  suid="$(printf '%s\n' "$out" | sed -n 's/^SUDO_UID=//p' | head -n 1)"
  if [ -z "$tr" ]; then bad "R2 proot: no TRACER line (rc=$rc)"; show "$out"
  elif [ "$tr" = 0 ]; then skipc "R2 proot: bash not traced (TracerPid 0), no proot route here"
  elif [ "$bridge" = 1 ]; then
    if [ "$src" = 0 ] && [ "$suid" = 0 ]; then ok "R2 proot via sudo bridge: sudo -n id -u is 0 under proot (TracerPid $tr)"
    else bad "R2 proot via sudo bridge: sudo -n id -u fails under proot (TracerPid $tr, rc=$src)"; show "$out"; fi
  elif [ "$src" = 0 ] && [ "$suid" = 0 ]; then xpass "R2 proot: sudo -n id -u is 0 under proot (TracerPid $tr)"
  else xfail "R2 proot: sudo -n id -u fails under proot (TracerPid $tr, rc=$src)"; show "$out"; fi
fi

# R3 (XFAIL without the stack): System D-Bus. The socket must exist in the guest and a call on the system bus must
# succeed. The bus comes from the prx11 XFCE stack (prx11claude1); without it R3 stays XFAIL.
if ! have dbus-send && ! have busctl; then skipc "R3 system bus: neither dbus-send nor busctl in the guest"
else
  if have dbus-send; then
    call='timeout 10 dbus-send --system --print-reply --dest=org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus.ListNames'
  else
    call='timeout 10 busctl --system list'
  fi
  r3='if [ -S /run/dbus/system_bus_socket ]; then echo SOCK=yes; else echo SOCK=no; fi; '"$call"'; echo "CALL_RC=$?"'
  out="$(run --no-root-id -- bash -c "$r3")"; rc=$?
  sock="$(printf '%s\n' "$out" | sed -n 's/^SOCK=//p' | head -n 1)"
  crc="$(printf '%s\n' "$out" | sed -n 's/^CALL_RC=//p' | head -n 1)"
  if [ "$sock" = yes ] && [ "$crc" = 0 ]; then r3ok=1; ok "R3 system bus: socket exists and the system bus call succeeds"
  else xfail "R3 system bus: socket=${sock:-?}, system bus call rc=${crc:-?} (login rc=$rc); start the XFCE stack (prx11claude1) first"; show "$out"; fi
fi

# R4 (XFAIL without the fix): PackageKit. pkcon backend-details must exit 0 and must not report "Failed to contact
# PackageKit" (pkcon exits 0 even when it cannot reach the daemon, so the exit status alone would give a false pass).
# With a live system bus (R3 ok) and prx-dbus-helper set as the bus service helper, R4 must PASS: activation starts
# polkitd and packagekitd. The first activation loads the apt backend, hence the longer timeout.
if ! have pkcon; then skipc "R4 pkcon: no pkcon in the guest"
else
  out="$(run --no-root-id -- bash -c 'timeout 45 pkcon backend-details; echo "PKCON_RC=$?"')"; rc=$?
  prc="$(printf '%s\n' "$out" | sed -n 's/^PKCON_RC=//p' | head -n 1)"
  helper=0
  [ "${r3ok:-0}" = 1 ] && grep -q prx-dbus-helper "$ROOT/etc/dbus-1/system-local.conf" 2>/dev/null && helper=1
  if [ "$prc" = 0 ] && ! printf '%s\n' "$out" | grep -q 'Failed to contact PackageKit'; then
    if [ "$helper" = 1 ]; then ok "R4 pkcon backend-details exits 0 with a backend list (prx-dbus-helper)"
    else xpass "R4 pkcon backend-details exits 0 with a backend list"; fi
  elif [ "$helper" = 1 ]; then bad "R4 pkcon backend-details exits ${prc:-?} with the bus and prx-dbus-helper present (login rc=$rc)"; show "$out"
  else xfail "R4 pkcon backend-details exits ${prc:-?}, PackageKit not reachable (login rc=$rc)"; show "$out"; fi
fi

echo "$pass passed, $fail failed, $sk skipped, $xf xfail, $xp xpass"
[ "$fail" = 0 ]
