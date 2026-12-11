#!/usr/bin/env bash
# Isolated tests for contrib/prx-apps (prx-run, prx-apps, prx-apps-launch, install.sh).
# Everything happens under a mktemp directory: a fake HOME, fake PRX_HOME/rootfs/debian, a fake
# prefix and a stub `prx`. The real $HOME, ~/.local and any real prx container are never touched.
set -u

HERE="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$HERE/contrib/prx-apps"
BASH_BIN="$(command -v bash)"

TMP="$(mktemp -d "${TMPDIR:-/tmp}/prx-apps-test.XXXXXX")" || exit 1
trap 'rm -rf "$TMP"' EXIT

pass=0
fails=0
ok()  { pass=$((pass + 1)); echo "ok   - $1"; }
bad() { fails=$((fails + 1)); echo "FAIL - $1" >&2; }
check() {  # check "description" command...
  local desc="$1"; shift
  if "$@" >/dev/null 2>&1; then ok "$desc"; else bad "$desc"; fi
}
has()  { grep -qF -- "$2" "$1"; }   # has FILE TEXT
hasnt() { ! grep -qF -- "$2" "$1"; }

# ---- isolated environment ----------------------------------------------------
export HOME="$TMP/home"
export XDG_DATA_HOME="$HOME/.local/share"
export XDG_CONFIG_HOME="$HOME/.config"
export PRX_APPS_CONF="$HOME/.config/prx-apps.conf"
export PRX_HOME="$TMP/prx"
export PREFIX="$TMP/usr"                      # no $PREFIX/tmp/* here: no X11/nimf binds
export PRX_APPS_BINDIR="$TMP/local/bin"
export PRX_RUN_BIN="$TMP/local/bin/prx-run"
export PRX_BIN="$TMP/stub/prx"                # stub: logs its arguments and exits 0
export PYTHONPYCACHEPREFIX="$TMP/pycache"     # keep bytecode out of the repository
export PYTHONIOENCODING=utf-8
export LANG=C LC_ALL=C LC_MESSAGES=C          # default names; the CJK check sets its own locale
unset PRX_ROOTFS PRX_SESSION PRX_APP_DISTRO PRX_APP_LANG PRX_APP_LC_ALL PRX_NOGPU PRX_APP_DISPLAY PRX_KGSL_DEV
mkdir -p "$HOME/.config" "$XDG_DATA_HOME" "$PRX_HOME" "$PREFIX" "$TMP/stub" "$TMP/manual"

PRX_CALLS="$TMP/prx-calls.log"
cat > "$TMP/stub/prx" <<EOF
#!$BASH_BIN
printf '%s\n' "\$*" >> "$PRX_CALLS"
exit 0
EOF
chmod +x "$TMP/stub/prx"

L="$TMP/local"
LBIN="$L/bin"
ROOT="$PRX_HOME/rootfs/debian"

# ---- 1. syntax ---------------------------------------------------------------
echo "== syntax"
for f in "$SRC/prx-run" "$SRC/prx-apps-launch" "$SRC/install.sh" "$HERE/tests/prx-apps-test.sh"; do
  if bash -n "$f"; then ok "bash -n $(basename "$f")"; else bad "bash -n $(basename "$f")"; fi
done
if python3 -m py_compile "$SRC/prx-apps"; then ok "python3 -m py_compile prx-apps"; else bad "python3 -m py_compile prx-apps"; fi

# ---- 2. install / uninstall --------------------------------------------------
echo "== install / uninstall"
if bash "$SRC/install.sh" --prefix "$L" >"$TMP/install.out" 2>&1; then
  ok "install.sh --prefix installs"
else
  bad "install.sh --prefix installs"; cat "$TMP/install.out" >&2
fi
L_ABS="$(cd "$L" && pwd)"
for f in bin/prx-run bin/prx-apps bin/prx-apps-launch share/icons/prx-apps.svg share/applications/prx-apps.desktop; do
  check "installed $f" test -f "$L/$f"
done
check "installed prx-run is executable" test -x "$LBIN/prx-run"
check "installed prx-apps is executable" test -x "$LBIN/prx-apps"
check "installed prx-apps-launch is executable" test -x "$LBIN/prx-apps-launch"
if [ ! -x /usr/bin/env ]; then
  if head -1 "$LBIN/prx-run" | grep -q "^#!/.*bash$" && ! head -1 "$LBIN/prx-run" | grep -q env; then
    ok "Termux shebang patched (prx-run)"
  else bad "Termux shebang patched (prx-run)"; fi
  if head -1 "$LBIN/prx-apps" | grep -q "python3$" && ! head -1 "$LBIN/prx-apps" | grep -q env; then
    ok "Termux shebang patched (prx-apps)"
  else bad "Termux shebang patched (prx-apps)"; fi
fi
DESK="$L/share/applications/prx-apps.desktop"
if has "$DESK" "Exec=$L_ABS/bin/prx-apps-launch" && has "$DESK" "Name=PRX Apps" \
   && has "$DESK" "StartupWMClass=prx-apps" && has "$DESK" "Icon=$L_ABS/share/icons/prx-apps.svg"; then
  ok "prx-apps.desktop points at \$PREFIX/bin/prx-apps-launch"
else
  bad "prx-apps.desktop points at \$PREFIX/bin/prx-apps-launch"
fi

if bash "$SRC/install.sh" --prefix "$L" --uninstall >/dev/null 2>&1; then ok "install.sh --uninstall runs"; else bad "install.sh --uninstall runs"; fi
for f in bin/prx-run bin/prx-apps bin/prx-apps-launch share/icons/prx-apps.svg share/applications/prx-apps.desktop; do
  if [ ! -e "$L/$f" ]; then ok "uninstall removed $f"; else bad "uninstall removed $f"; fi
done
bash "$SRC/install.sh" --prefix "$L" >/dev/null 2>&1 || bad "reinstall for later tests"

check "--no-desktop skips the drawer entry" bash -c \
  "bash '$SRC/install.sh' --prefix '$TMP/nodesk' --no-desktop >/dev/null 2>&1 && test -x '$TMP/nodesk/bin/prx-apps' && test ! -e '$TMP/nodesk/share/applications/prx-apps.desktop'"

# --distro writes the config only when it is not already set
bash "$SRC/install.sh" --prefix "$TMP/nodesk" --distro alpine >/dev/null 2>&1
bash "$SRC/install.sh" --prefix "$TMP/nodesk" --distro other >/dev/null 2>&1
if [ "$(grep -c '^PRX_APP_DISTRO=' "$PRX_APPS_CONF" 2>/dev/null || echo 0)" = 1 ] && has "$PRX_APPS_CONF" "PRX_APP_DISTRO=alpine"; then
  ok "--distro writes PRX_APP_DISTRO once (does not overwrite)"
else
  bad "--distro writes PRX_APP_DISTRO once (does not overwrite)"
fi
rm -f "$PRX_APPS_CONF"

# ---- 3. fake guest rootfs ----------------------------------------------------
echo "== fixtures"
mkdir -p "$ROOT/usr/share/applications" "$ROOT/usr/share/applications_unused" \
         "$ROOT/root/.local/share/applications" "$ROOT/usr/local/share/applications" \
         "$ROOT/usr/share/icons/hicolor/256x256/apps" "$ROOT/usr/share/icons/hicolor/scalable/apps"
printf '\211PNG\r\n\032\n-fake-' > "$ROOT/usr/share/icons/hicolor/256x256/apps/com.anthropic.Claude.png"
printf '<svg xmlns="http://www.w3.org/2000/svg"/>\n' > "$ROOT/usr/share/icons/hicolor/scalable/apps/org.xfce.mousepad.svg"

cat > "$ROOT/usr/share/applications/com.anthropic.Claude.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Claude
Exec=/usr/bin/claude %U
Icon=com.anthropic.Claude
StartupWMClass=com.anthropic.Claude
Categories=Development;

[Desktop Action NewChat]
Name=New Chat
Exec=/usr/bin/claude --new %U
EOF

cat > "$ROOT/usr/share/applications/org.xfce.mousepad.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Mousepad
Name[ko]=메모장
Exec=mousepad %F
Icon=org.xfce.mousepad
Categories=Utility;TextEditor;
EOF

cat > "$ROOT/usr/share/applications/xfce-settings-manager.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Settings Manager
Exec=xfce4-settings-manager
Categories=Settings;
EOF

cat > "$ROOT/usr/share/applications/hidden-app.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Hidden App
Exec=hidden-app
NoDisplay=true
EOF

cat > "$ROOT/usr/share/applications/override-test.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Override System
Exec=sys-override
Categories=Utility;
EOF
cat > "$ROOT/root/.local/share/applications/override-test.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Override Local
Exec=local-override
Categories=Utility;
EOF
ok "fixtures created"

# ---- 4. list ------------------------------------------------------------------
echo "== list"
PA="$LBIN/prx-apps"
OUT="$("$PA" list 2>&1)"
printf '%s\n' "$OUT" > "$TMP/list.out"
has "$TMP/list.out" "Claude" && has "$TMP/list.out" "Mousepad" && has "$TMP/list.out" "Override Local" \
  && ok "list shows regular apps and the /root/.local override" || bad "list shows regular apps and the /root/.local override"
hasnt "$TMP/list.out" "Override System" && ok "system override hidden by /root/.local precedence" \
  || bad "system override hidden by /root/.local precedence"
hasnt "$TMP/list.out" "Settings Manager" && hasnt "$TMP/list.out" "Hidden App" \
  && ok "settings and NoDisplay entries hidden by default" || bad "settings and NoDisplay entries hidden by default"
hasnt "$TMP/list.out" "New Chat" && ok "[Desktop Action] name does not leak into the entry" \
  || bad "[Desktop Action] name does not leak into the entry"

"$PA" list --all > "$TMP/listall.out" 2>&1
has "$TMP/listall.out" "Settings Manager" && has "$TMP/listall.out" "Hidden App" \
  && ok "list --all shows hidden and settings entries" || bad "list --all shows hidden and settings entries"

env LC_ALL=ko_KR.UTF-8 LANG=ko_KR.UTF-8 "$PA" list > "$TMP/list-ko.out" 2>&1
has "$TMP/list-ko.out" "메모장" && ok "localized CJK name shown for Name[ko]" || bad "localized CJK name shown for Name[ko]"

# ---- 5. manual-file protection (before pin) -----------------------------------
echo "== manual files"
printf '#!/bin/sh\necho manual mousepad\n' > "$LBIN/mousepad-prx"
chmod +x "$LBIN/mousepad-prx"

# ---- 6. pin -------------------------------------------------------------------
echo "== pin"
XDG_APPS="$XDG_DATA_HOME/applications"
XDG_ICONS="$XDG_DATA_HOME/icons"
if "$PA" pin claude >"$TMP/pin-claude.out" 2>&1; then ok "pin claude"; else bad "pin claude"; cat "$TMP/pin-claude.out" >&2; fi
D="$XDG_APPS/prx-app-claude.desktop"
check "pinned desktop entry exists" test -f "$D"
check "pinned entry carries the generated marker" has "$D" "# Generated-By: prx-apps"
check "pinned entry keeps %U" grep -q ' %U$' "$D"
check "pinned entry launches the [Desktop Entry] command, not the action" bash -c "grep -q -- '-- /usr/bin/claude %U' '$D' && ! grep -q -- '--new' '$D'"
check "pinned entry Name is Claude (prx) (not New Chat)" has "$D" "Name=Claude (prx)"
check "pinned entry preserves StartupWMClass" has "$D" "StartupWMClass=com.anthropic.Claude"
check "icon copied to XDG icons dir" test -f "$XDG_ICONS/prx-app-claude.png"
check "pinned entry points at the copied icon" has "$D" "Icon=$XDG_ICONS/prx-app-claude.png"
CLI="$LBIN/claude-prx"
check "CLI shortcut claude-prx created and executable" test -x "$CLI"
check "CLI shortcut carries the generated marker" has "$CLI" "# Generated-By: prx-apps"
check "CLI shortcut uses prx-run" has "$CLI" "prx-run"

"$PA" pin mousepad >"$TMP/pin-mp.out" 2>&1 || bad "pin mousepad"
check "pin mousepad did not overwrite the manual mousepad-prx" has "$LBIN/mousepad-prx" "manual mousepad"
check "mousepad CLI fell back to mousepad-prx-app" test -x "$LBIN/mousepad-prx-app"
check "mousepad drawer entry keeps %F" grep -q ' %F$' "$XDG_APPS/prx-app-mousepad.desktop"
check "mousepad svg icon copied" test -f "$XDG_ICONS/prx-app-mousepad.svg"

"$PA" pin override-test --nogpu >"$TMP/pin-ov.out" 2>&1 || bad "pin override-test --nogpu"
OVD="$XDG_APPS/prx-app-override-test.desktop"
check "pin --nogpu records PRX-NoGPU: 1" has "$OVD" "# PRX-NoGPU: 1"
check "pin --nogpu puts --nogpu on the command" grep -q -- '--nogpu --' "$OVD"
check "override resolves to /root/.local (local-override)" grep -q -- '-- local-override' "$OVD"
check "override CLI shortcut created (override-test-prx)" test -x "$LBIN/override-test-prx"

if "$PA" pin claude --cli-name mousepad-prx >/dev/null 2>&1; then
  bad "--cli-name onto a manual file is refused"
else
  ok "--cli-name onto a manual file is refused"
fi
check "refused --cli-name left the manual file alone" has "$LBIN/mousepad-prx" "manual mousepad"

echo "== list --pinned / sync"
"$PA" list --pinned > "$TMP/pinned.out" 2>&1
[ "$(grep -c '^\[\*\]' "$TMP/pinned.out")" = 3 ] && ok "list --pinned shows the 3 pinned apps" \
  || bad "list --pinned shows the 3 pinned apps"
hasnt "$TMP/pinned.out" "Settings Manager" && ok "list --pinned excludes unpinned hidden apps" \
  || bad "list --pinned excludes unpinned hidden apps"

if "$PA" sync >"$TMP/sync.out" 2>&1; then ok "sync runs"; else bad "sync runs"; cat "$TMP/sync.out" >&2; fi
has "$OVD" "# PRX-NoGPU: 1" && ok "sync keeps the NoGPU mode" || bad "sync keeps the NoGPU mode"
check "sync keeps the CLI shortcut" test -x "$LBIN/claude-prx"

# ---- 7. prx-run: shortcut and direct launch -----------------------------------
echo "== prx-run"
rm -f "$PRX_CALLS"
"$CLI" --foo bar >/dev/null 2>&1
# No Wayland socket exists in the fixture PREFIX, so prx-run is in X11 mode and clears WAYLAND_DISPLAY in the guest.
check "CLI shortcut invokes prx-run and passes the app and args" bash -c \
  "grep -qF -- '-- env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET /usr/bin/claude --foo bar' '$PRX_CALLS' 2>/dev/null"

"$PA" run override-test --nogpu -- extra-arg >"$TMP/run.out" 2>&1 || bad "prx-apps run exits 0"
waited=0
until grep -qF -- 'local-override extra-arg' "$PRX_CALLS" 2>/dev/null || [ "$waited" -ge 100 ]; do
  sleep 0.1; waited=$((waited + 1))
done
check "prx-apps run launches through prx-run (detached)" grep -qF -- 'local-override extra-arg' "$PRX_CALLS"

check "prx-run refuses inside a container" bash -c \
  "! PRX_ROOTFS=1 '$LBIN/prx-run' -- true >/dev/null 2>&1"
check "prx-run --help exits 0" "$LBIN/prx-run" --help
check "prx-run --dbus-status reports stopped (exit 1)" bash -c "! '$LBIN/prx-run' --dbus-status >/dev/null 2>&1"
check "prx-run --dbus-stop exits 0 when nothing is running" "$LBIN/prx-run" --dbus-stop

# ---- prx-run: display mode and guest-only environment --------------------------
# Each run goes against the stub prx with --no-dbus; the stub's call line is copied to OUT.
echo "== prx-run display modes / guest env"
RUN="$LBIN/prx-run"
WL_SOCK="$PREFIX/tmp/run/wayland-0"
FAKE_KGSL="$TMP/fake-kgsl"; : > "$FAKE_KGSL"   # stands in for /dev/kgsl-3d0 so GPU mode is deterministic
run_prx() {  # run_prx OUT [prx-run options...]
  local out="$1"; shift
  rm -f "$PRX_CALLS"
  PRX_KGSL_DEV="$FAKE_KGSL" "$RUN" --no-dbus "$@" -- /usr/bin/app >/dev/null 2>"$out.err" || true
  if [ -f "$PRX_CALLS" ]; then cp "$PRX_CALLS" "$out"; else : > "$out"; fi
}

# No compositor socket yet: auto and explicit --wayland must both end up on X11.
run_prx "$TMP/m-nosock.log"
check "no Wayland socket: auto falls back to X11" has "$TMP/m-nosock.log" "env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET /usr/bin/app"
check "no Wayland socket: CHROME_OZONE=x11" has "$TMP/m-nosock.log" "-e CHROME_OZONE=x11"
run_prx "$TMP/m-w-nosock.log" --wayland
check "no Wayland socket: --wayland warns and uses X11" has "$TMP/m-w-nosock.log.err" "warning: --wayland but no"
check "no Wayland socket: --wayland still runs X11" has "$TMP/m-w-nosock.log" "env -u WAYLAND_DISPLAY"

# Compositor socket present (tnland): Wayland is the default.
mkdir -p "$PREFIX/tmp/run"
if python3 -c 'import socket, sys; s = socket.socket(socket.AF_UNIX); s.bind(sys.argv[1]); s.close()' "$WL_SOCK" && [ -S "$WL_SOCK" ]; then
  ok "fixture: Wayland socket created"
else
  bad "fixture: Wayland socket created"
fi
run_prx "$TMP/m-wl.log"
check "Wayland socket: auto defaults to Wayland" has "$TMP/m-wl.log" "-e WAYLAND_DISPLAY=wayland-0"
check "Wayland socket: XDG_SESSION_TYPE=wayland" has "$TMP/m-wl.log" "-e XDG_SESSION_TYPE=wayland"
check "Wayland socket: socket bound at guest /tmp/xdg/wayland-0" has "$TMP/m-wl.log" "-b $WL_SOCK:/tmp/xdg/wayland-0"
check "Wayland socket: WAYLAND_DISPLAY is not cleared" hasnt "$TMP/m-wl.log" "env -u WAYLAND_DISPLAY"
check "Wayland socket: CHROME/CLAUDE/ANTIGRAVITY_OZONE=wayland" bash -c \
  "grep -qF -- '-e CHROME_OZONE=wayland' '$TMP/m-wl.log' && grep -qF -- '-e CLAUDE_OZONE=wayland' '$TMP/m-wl.log' && grep -qF -- '-e ANTIGRAVITY_OZONE=wayland' '$TMP/m-wl.log'"
check "Wayland GPU: PRX_VIRT_DRM=1 and FD_MESA_DEBUG=noubwc,notile" bash -c \
  "grep -qF -- '-e PRX_VIRT_DRM=1' '$TMP/m-wl.log' && grep -qF -- '-e FD_MESA_DEBUG=noubwc,notile' '$TMP/m-wl.log'"
check "Wayland GPU: kgsl Turnip env" bash -c \
  "grep -qF -- '-e MESA_LOADER_DRIVER_OVERRIDE=kgsl' '$TMP/m-wl.log' && grep -qF -- '-e TURNIP_KMD=kgsl' '$TMP/m-wl.log' && grep -qF -- '-e FD_FORCE_KGSL=1' '$TMP/m-wl.log'"
check "Wayland GPU: KGSL node bound into the guest" has "$TMP/m-wl.log" "-b $FAKE_KGSL"
check "Wayland GPU: ANGLE GLES + zwp_text_input_v3 chromium flags" has "$TMP/m-wl.log" \
  "-e PRX_CHROMIUM_FLAGS=--test-type --disable-crash-reporter --ignore-gpu-blocklist --use-gl=angle --use-angle=gles --ozone-platform=wayland --enable-wayland-ime --wayland-text-input-version=3"
check "Wayland GPU: no X11-only WSI workaround" hasnt "$TMP/m-wl.log" "MESA_VK_WSI_DEBUG=sw"
check "guest HOME=/root and XDG dirs are guest-internal" bash -c \
  "grep -qF -- '-e HOME=/root' '$TMP/m-wl.log' && grep -qF -- '-e XDG_CONFIG_HOME=/root/.config' '$TMP/m-wl.log' && grep -qF -- '-e XDG_DATA_HOME=/root/.local/share' '$TMP/m-wl.log' && grep -qF -- '-e XDG_CACHE_HOME=/root/.cache' '$TMP/m-wl.log' && grep -qF -- '-w /root' '$TMP/m-wl.log'"
check "no host HOME path reaches the guest" hasnt "$TMP/m-wl.log" "$HOME"

run_prx "$TMP/m-wl-nogpu.log" --nogpu
check "Wayland --nogpu: no KGSL bind and software GL" bash -c \
  "! grep -qF -- '-b $FAKE_KGSL' '$TMP/m-wl-nogpu.log' && grep -qF -- '-e LIBGL_ALWAYS_SOFTWARE=1' '$TMP/m-wl-nogpu.log'"
check "Wayland --nogpu still uses Wayland" has "$TMP/m-wl-nogpu.log" "-e WAYLAND_DISPLAY=wayland-0"

run_prx "$TMP/m-x11.log" --x11
check "--x11 overrides the Wayland default" has "$TMP/m-x11.log" "env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET /usr/bin/app"
check "--x11: CHROME_OZONE=x11 and XDG_SESSION_TYPE=x11" bash -c \
  "grep -qF -- '-e CHROME_OZONE=x11' '$TMP/m-x11.log' && grep -qF -- '-e XDG_SESSION_TYPE=x11' '$TMP/m-x11.log'"
check "--x11: wayland socket not bound" hasnt "$TMP/m-x11.log" "-b $WL_SOCK:/tmp/xdg/wayland-0"

run_prx "$TMP/m-w.log" --wayland
check "--wayland with a socket selects Wayland" has "$TMP/m-w.log" "-e WAYLAND_DISPLAY=wayland-0"

check "prx-apps with no tty prints a hint and exits 2" bash -c \
  "'$PA' </dev/null >/dev/null 2>&1; test \$? -eq 2"
check "prx-apps list without a rootfs fails cleanly" bash -c \
  "PRX_HOME='$TMP/none' '$PA' list >/dev/null 2>&1; test \$? -eq 1"

# ---- 8. unpin: generated files only ------------------------------------------
echo "== unpin"
"$PA" unpin mousepad >/dev/null 2>&1 || bad "unpin mousepad"
check "unpin removed the drawer entry" test ! -e "$XDG_APPS/prx-app-mousepad.desktop"
check "unpin removed the copied icon" test ! -e "$XDG_ICONS/prx-app-mousepad.svg"
check "unpin removed the generated mousepad-prx-app" test ! -e "$LBIN/mousepad-prx-app"
check "unpin did NOT delete the manual mousepad-prx" has "$LBIN/mousepad-prx" "manual mousepad"

"$PA" unpin claude >/dev/null 2>&1 || bad "unpin claude"
check "unpin removed claude-prx" test ! -e "$CLI"
check "unpin removed the claude icon" test ! -e "$XDG_ICONS/prx-app-claude.png"
"$PA" unpin override-test >/dev/null 2>&1 || bad "unpin override-test"
check "unpin removed override-test-prx" test ! -e "$LBIN/override-test-prx"

if "$PA" unpin nothing-here >/dev/null 2>&1; then bad "unpin of an unknown app fails"; else ok "unpin of an unknown app fails"; fi

# ---- summary ------------------------------------------------------------------
echo
echo "prx-apps tests: $pass passed, $fails failed"
[ "$fails" -eq 0 ]
