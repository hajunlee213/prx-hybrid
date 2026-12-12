#!/usr/bin/env bash
# Isolated tests for contrib/prx-apps (prx-run, prx-apps, prx-apps-launch, install.sh).
# Everything happens under a mktemp directory: a fake HOME, fake PRX_HOME/rootfs/ubuntu, a fake
# prefix and a stub `prx`. The real $HOME, ~/.local and any real prx container are never touched.
set -u

HERE="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$HERE/contrib/prx-apps"
BASH_BIN="$(command -v bash)"

TMP="$(mktemp -d "${TMPDIR:-/tmp}/prx-apps-test.XXXXXX")" || exit 1
SOCKS="$(mktemp -d "${TMPDIR:-/tmp}/s.XXXXXX")" || exit 1
trap 'rm -rf "$TMP" "$SOCKS"' EXIT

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
mkdir -p "$HOME/.config" "$XDG_DATA_HOME" "$PRX_HOME" "$PREFIX" "$TMP/stub" "$TMP/manual" "$TMP/fakebin"

PRX_CALLS="$TMP/prx-calls.log"
cat > "$TMP/stub/prx" <<EOF
#!$BASH_BIN
printf '%s\n' "\$*" >> "$PRX_CALLS"
exit 0
EOF
chmod +x "$TMP/stub/prx"

L="$TMP/local"
LBIN="$L/bin"
ROOT="$PRX_HOME/rootfs/ubuntu"
XDG_APPS="$XDG_DATA_HOME/applications"
XDG_ICONS="$XDG_DATA_HOME/icons"

# ---- 1. syntax ---------------------------------------------------------------
echo "== syntax"
for f in "$SRC/prx-run" "$SRC/prx-apps-launch" "$SRC/install.sh" "$HERE/tests/prx-apps-test.sh"; do
  if bash -n "$f"; then ok "bash -n $(basename "$f")"; else bad "bash -n $(basename "$f")"; fi
done
if python3 -m py_compile "$SRC/prx-apps"; then ok "python3 -m py_compile prx-apps"; else bad "python3 -m py_compile prx-apps"; fi

# ---- 2. install / uninstall --------------------------------------------------
echo "== install / uninstall"
rm -f "$PRX_APPS_CONF"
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
check "default install writes no PRX_APP_DISTRO (ubuntu default)" test ! -e "$PRX_APPS_CONF"

if bash "$SRC/install.sh" --prefix "$L" --uninstall >/dev/null 2>&1; then ok "install.sh --uninstall runs"; else bad "install.sh --uninstall runs"; fi
for f in bin/prx-run bin/prx-apps bin/prx-apps-launch share/icons/prx-apps.svg share/applications/prx-apps.desktop; do
  if [ ! -e "$L/$f" ]; then ok "uninstall removed $f"; else bad "uninstall removed $f"; fi
done
bash "$SRC/install.sh" --prefix "$L" >/dev/null 2>&1 || bad "reinstall for later tests"

check "--uninstall never creates a missing prefix" bash -c \
  "bash '$SRC/install.sh' --prefix '$TMP/never-made' --uninstall >/dev/null 2>&1; test ! -e '$TMP/never-made'"
check "install.sh rejects an invalid --distro name" bash -c \
  "! bash '$SRC/install.sh' --prefix '$TMP/badd' --distro 'bad name' >/dev/null 2>&1"
check "install.sh rejects --distro .." bash -c \
  "! bash '$SRC/install.sh' --prefix '$TMP/badd' --distro .. >/dev/null 2>&1"
check "--no-desktop skips the drawer entry" bash -c \
  "bash '$SRC/install.sh' --prefix '$TMP/nodesk' --no-desktop >/dev/null 2>&1 && test -x '$TMP/nodesk/bin/prx-apps' && test ! -e '$TMP/nodesk/share/applications/prx-apps.desktop'"
check "a prefix with spaces gets a quoted Exec=" bash -c \
  "bash '$SRC/install.sh' --prefix '$TMP/sp ace' >/dev/null 2>&1 && grep -qF 'Exec=\"$TMP/sp ace/bin/prx-apps-launch\"' '$TMP/sp ace/share/applications/prx-apps.desktop'"

# --distro writes the config only when it is not already set
bash "$SRC/install.sh" --prefix "$TMP/nodesk" --distro alpine >/dev/null 2>&1
bash "$SRC/install.sh" --prefix "$TMP/nodesk" --distro other >/dev/null 2>&1
if [ "$(grep -c '^PRX_APP_DISTRO=' "$PRX_APPS_CONF" 2>/dev/null || echo 0)" = 1 ] && has "$PRX_APPS_CONF" "PRX_APP_DISTRO=alpine"; then
  ok "--distro writes PRX_APP_DISTRO once (does not overwrite)"
else
  bad "--distro writes PRX_APP_DISTRO once (does not overwrite)"
fi
rm -f "$PRX_APPS_CONF"

# A config without a trailing newline gets one before the new line is appended.
printf 'PRX_APP_LANG=en_US.UTF-8' > "$PRX_APPS_CONF"
bash "$SRC/install.sh" --prefix "$TMP/nodesk" --distro beta >/dev/null 2>&1
if grep -qx 'PRX_APP_LANG=en_US.UTF-8' "$PRX_APPS_CONF" && grep -qx 'PRX_APP_DISTRO=beta' "$PRX_APPS_CONF"; then
  ok "install.sh starts a new line before appending to a config without a final newline"
else
  bad "install.sh starts a new line before appending to a config without a final newline"
fi
rm -f "$PRX_APPS_CONF"

# ---- 3. fake guest rootfs ----------------------------------------------------
echo "== fixtures"
mkdir -p "$ROOT/usr/share/applications" "$ROOT/usr/share/applications_unused" \
         "$ROOT/root/.local/share/applications" "$ROOT/usr/local/share/applications" \
         "$ROOT/usr/share/icons/hicolor/256x256/apps" "$ROOT/usr/share/icons/hicolor/scalable/apps" \
         "$ROOT/usr/share/pixmaps" "$ROOT/usr/bin" "$ROOT/root/work" "$ROOT/etc"
printf '\211PNG\r\n\032\n-fake-' > "$ROOT/usr/share/icons/hicolor/256x256/apps/com.anthropic.Claude.png"
printf '<svg xmlns="http://www.w3.org/2000/svg"/>\n' > "$ROOT/usr/share/icons/hicolor/scalable/apps/org.xfce.mousepad.svg"
printf '#!/bin/sh\nexit 0\n' > "$ROOT/usr/bin/tryok"; chmod +x "$ROOT/usr/bin/tryok"
# A guest icon symlink that points at a host path: it must not be followed onto the host.
ln -s /etc/hostname "$ROOT/usr/share/pixmaps/evil.png"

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

# Terminal-only entry: listed with --all, never pinnable.
cat > "$ROOT/usr/share/applications/term-app.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Term App
Exec=htop
Terminal=true
Categories=Utility;
EOF

# TryExec: a missing program hides the entry; an existing guest program keeps it.
cat > "$ROOT/usr/share/applications/tryexec-missing.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Ghost App
Exec=ghost
TryExec=/usr/bin/no-such-tool
Categories=Utility;
EOF
cat > "$ROOT/usr/share/applications/tryexec-ok.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Present App
Exec=present
TryExec=tryok
Categories=Utility;
EOF

# Icon traversal and symlink attempts.
cat > "$ROOT/usr/share/applications/traversal-app.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Traversal App
Exec=trav
Icon=../../../../../../../etc/hostname
Categories=Utility;
EOF
cat > "$ROOT/usr/share/applications/symicon-app.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Symicon App
Exec=symi
Icon=/usr/share/pixmaps/evil
Categories=Utility;
EOF

# Path=: an existing guest directory is kept, a missing one is ignored.
cat > "$ROOT/usr/share/applications/workdir-app.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Workdir App
Exec=wdapp
Path=/root/work
Categories=Utility;
EOF
cat > "$ROOT/usr/share/applications/workdir-bad.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Workdir Bad
Exec=wdbad
Path=/root/missing
Categories=Utility;
EOF

# Text sanitizing: an escaped newline in Comment must not start a new key; a backslash in Name is kept.
cat > "$ROOT/usr/share/applications/inject-app.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Inject App
Exec=inj
Comment=line one\nInjected=yes
Categories=Utility;
EOF
cat > "$ROOT/usr/share/applications/slash-app.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Back\\slash
Exec=slash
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
hasnt "$TMP/list.out" "Term App" && hasnt "$TMP/list.out" "Ghost App" \
  && ok "Terminal=true and missing-TryExec entries hidden by default" \
  || bad "Terminal=true and missing-TryExec entries hidden by default"
has "$TMP/list.out" "Present App" && ok "TryExec present in the guest: entry offered" \
  || bad "TryExec present in the guest: entry offered"

"$PA" list --all > "$TMP/listall.out" 2>&1
has "$TMP/listall.out" "Settings Manager" && has "$TMP/listall.out" "Hidden App" \
  && ok "list --all shows hidden and settings entries" || bad "list --all shows hidden and settings entries"
hasnt "$TMP/listall.out" "Ghost App" && ok "list --all still hides a missing TryExec" \
  || bad "list --all still hides a missing TryExec"

env LC_ALL=ko_KR.UTF-8 LANG=ko_KR.UTF-8 "$PA" list > "$TMP/list-ko.out" 2>&1
has "$TMP/list-ko.out" "메모장" && ok "localized CJK name shown for Name[ko]" || bad "localized CJK name shown for Name[ko]"

check "default distro is ubuntu (no --distro, no PRX_APP_DISTRO: rootfs/ubuntu is read)" bash -c \
  "'$PA' list | grep -q 'Claude'"
check "list --distro debian fails when that rootfs is absent" bash -c \
  "'$PA' list --distro debian >/dev/null 2>&1; test \$? -eq 1"
check "invalid distro name is refused" bash -c \
  "'$PA' list --distro '../x' >/dev/null 2>&1; test \$? -eq 1"
check "container guard: PRX_ROOTFS refuses to run" bash -c \
  "PRX_ROOTFS=1 '$PA' list >/dev/null 2>&1; test \$? -eq 1"
check "container guard: PRX_SESSION refuses to run" bash -c \
  "PRX_SESSION=1 '$PA' list >/dev/null 2>&1; test \$? -eq 1"

# $HOME and ~ in the config's path keys
ln -sfn "$PRX_HOME" "$HOME/prx-alt"
printf 'PRX_HOME=$HOME/prx-alt\n' > "$PRX_APPS_CONF"
if env -u PRX_HOME "$PA" list > "$TMP/home-expand.out" 2>&1 && has "$TMP/home-expand.out" "Claude"; then
  ok "prx-apps.conf expands \$HOME in PRX_HOME"
else
  bad "prx-apps.conf expands \$HOME in PRX_HOME"
fi
printf 'PRX_HOME=~/prx-alt\n' > "$PRX_APPS_CONF"
if env -u PRX_HOME "$PA" list > "$TMP/tilde-expand.out" 2>&1 && has "$TMP/tilde-expand.out" "Claude"; then
  ok "prx-apps.conf expands ~ in PRX_HOME"
else
  bad "prx-apps.conf expands ~ in PRX_HOME"
fi
rm -f "$PRX_APPS_CONF" "$HOME/prx-alt"

# ---- 5. manual-file protection (before pin) -----------------------------------
echo "== manual files"
printf '#!/bin/sh\necho manual mousepad\n' > "$LBIN/mousepad-prx"
chmod +x "$LBIN/mousepad-prx"

# ---- 6. pin -------------------------------------------------------------------
echo "== pin"
if "$PA" pin claude >"$TMP/pin-claude.out" 2>&1; then ok "pin claude"; else bad "pin claude"; cat "$TMP/pin-claude.out" >&2; fi
D="$XDG_APPS/prx-app-claude.desktop"
check "pinned desktop entry exists" test -f "$D"
check "pinned entry carries the generated marker" has "$D" "# Generated-By: prx-apps"
check "pinned entry records its container" has "$D" "# PRX-Distro: ubuntu"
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
check "CLI shortcut records its container" has "$CLI" "# PRX-Distro: ubuntu"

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

echo "== pin rules"
if "$PA" pin term-app >"$TMP/pin-term.out" 2>&1; then
  bad "Terminal=true app is refused by pin"
else
  ok "Terminal=true app is refused by pin"
fi
has "$TMP/pin-term.out" "Terminal=true" && ok "Terminal=true refusal names the reason" \
  || bad "Terminal=true refusal names the reason"
check "Terminal=true app left no drawer entry" test ! -e "$XDG_APPS/prx-app-term-app.desktop"

"$PA" pin workdir-app >/dev/null 2>&1 || bad "pin workdir-app"
check "Path= existing guest dir becomes --workdir on the CLI" has "$LBIN/workdir-app-prx" "--workdir /root/work"
check "Path= existing guest dir becomes --workdir in the drawer entry" \
  has "$XDG_APPS/prx-app-workdir-app.desktop" "--workdir /root/work"
"$PA" pin workdir-bad >/dev/null 2>&1 || bad "pin workdir-bad"
check "Path= missing guest dir is ignored (no --workdir)" bash -c \
  "! grep -q -- '--workdir' '$LBIN/workdir-bad-prx'"

"$PA" pin traversal-app >"$TMP/pin-trav.out" 2>&1 || bad "pin traversal-app"
has "$TMP/pin-trav.out" "icon not found" && ok "icon with .. is not used (generic icon notice)" \
  || bad "icon with .. is not used (generic icon notice)"
check "icon with .. copied nothing" bash -c "! ls '$XDG_ICONS'/prx-app-traversal-app.* >/dev/null 2>&1"

"$PA" pin symicon-app >"$TMP/pin-sym.out" 2>&1 || bad "pin symicon-app"
has "$TMP/pin-sym.out" "icon not found" && ok "guest absolute symlink to a host file is not followed" \
  || bad "guest absolute symlink to a host file is not followed"
check "guest symlink icon copied nothing" bash -c "! ls '$XDG_ICONS'/prx-app-symicon-app.* >/dev/null 2>&1"

"$PA" pin inject-app >/dev/null 2>&1 || bad "pin inject-app"
INJ="$XDG_APPS/prx-app-inject-app.desktop"
check "escaped newline in Comment does not inject a key" bash -c "! grep -q '^Injected=' '$INJ'"
check "Comment stays on one line" has "$INJ" "Comment=line one Injected=yes"

"$PA" pin slash-app >/dev/null 2>&1 || bad "pin slash-app"
check "backslash in Name is escaped in the entry" grep -qF -- 'Name=Back\\slash (prx)' "$XDG_APPS/prx-app-slash-app.desktop"

echo "== multi-container pins"
mkdir -p "$PRX_HOME/rootfs/debian/usr/share/applications"
cp "$ROOT/usr/share/applications/com.anthropic.Claude.desktop" "$PRX_HOME/rootfs/debian/usr/share/applications/"
if "$PA" pin claude --distro debian >"$TMP/pin-deb.out" 2>&1; then
  bad "pin of an app already pinned from another distro is refused"
else
  ok "pin of an app already pinned from another distro is refused"
fi
has "$TMP/pin-deb.out" "already pinned from distro 'ubuntu'" && ok "collision message names the owning distro" \
  || bad "collision message names the owning distro"
has "$D" "# PRX-Distro: ubuntu" && has "$D" "Name=Claude (prx)" && ok "refused pin left the ubuntu entry alone" \
  || bad "refused pin left the ubuntu entry alone"
check "list --pinned --distro debian shows nothing pinned" bash -c \
  "test \$('$PA' list --pinned --distro debian 2>/dev/null | grep -c '^\\[\\*\\]') -eq 0"

if "$PA" unpin claude --distro debian >/dev/null 2>&1; then
  bad "unpin --distro debian does not remove the ubuntu pin"
else
  ok "unpin --distro debian does not remove the ubuntu pin"
fi
check "the ubuntu pin survived the foreign unpin" test -f "$D"

rm -f "$PRX_HOME/rootfs/debian/usr/share/applications/com.anthropic.Claude.desktop"

echo keep > "$TMP/victim"
cp "$TMP/victim" "$TMP/victim.orig"
printf '[Desktop Entry]\nType=Application\nName=Symlink App\nExec=sym\nCategories=Utility;\n' > "$ROOT/usr/share/applications/symlink-app.desktop"
ln -sfn "$TMP/victim" "$XDG_APPS/prx-app-symlink-app.desktop"
if "$PA" pin symlink-app >/dev/null 2>&1; then
  bad "pin refuses to replace a symlink it does not own"
else
  ok "pin refuses to replace a symlink it does not own"
fi
check "the symlink target was not written through" cmp -s "$TMP/victim" "$TMP/victim.orig"
rm -f "$XDG_APPS/prx-app-symlink-app.desktop" "$ROOT/usr/share/applications/symlink-app.desktop"

echo "== list --pinned / sync"
"$PA" list --pinned > "$TMP/pinned.out" 2>&1
[ "$(grep -c '^\[\*\]' "$TMP/pinned.out")" = 9 ] && ok "list --pinned shows the 9 pinned apps" \
  || bad "list --pinned shows the 9 pinned apps"
hasnt "$TMP/pinned.out" "Settings Manager" && ok "list --pinned excludes unpinned hidden apps" \
  || bad "list --pinned excludes unpinned hidden apps"

if "$PA" sync >"$TMP/sync.out" 2>&1; then ok "sync runs"; else bad "sync runs"; cat "$TMP/sync.out" >&2; fi
has "$OVD" "# PRX-NoGPU: 1" && ok "sync keeps the NoGPU mode" || bad "sync keeps the NoGPU mode"
check "sync keeps the CLI shortcut" test -x "$LBIN/claude-prx"
hasnt "$TMP/sync.out" "Terminal" && ok "sync does not try to re-pin Terminal=true apps" \
  || bad "sync does not try to re-pin Terminal=true apps"

# A slug change during sync: a new app takes the 'mousepad' slug, so the pinned mousepad becomes mousepad-2.
cat > "$ROOT/usr/share/applications/com.example.mousepad.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Example Mousepad
Exec=ex-mp
Categories=Utility;
EOF
"$PA" sync >/dev/null 2>&1 || bad "sync during a slug change"
check "slug change: entry moved to prx-app-mousepad-2.desktop" test -f "$XDG_APPS/prx-app-mousepad-2.desktop"
check "slug change: old prx-app-mousepad.desktop removed" test ! -e "$XDG_APPS/prx-app-mousepad.desktop"
check "slug change: old icon prx-app-mousepad.svg removed" test ! -e "$XDG_ICONS/prx-app-mousepad.svg"
check "slug change: new icon prx-app-mousepad-2.svg copied" test -f "$XDG_ICONS/prx-app-mousepad-2.svg"
rm -f "$ROOT/usr/share/applications/com.example.mousepad.desktop"
"$PA" sync >/dev/null 2>&1 || bad "sync after removing the other app"
check "slug restored: entry back at prx-app-mousepad.desktop" test -f "$XDG_APPS/prx-app-mousepad.desktop"
check "slug restored: mousepad-2 entry removed" test ! -e "$XDG_APPS/prx-app-mousepad-2.desktop"

echo "== run failures"
printf '#!%s\necho "boom from prx-run" >&2\nexit 3\n' "$BASH_BIN" > "$TMP/failrun"
chmod +x "$TMP/failrun"
if PRX_RUN_BIN="$TMP/failrun" "$PA" run override-test >"$TMP/failrun.out" 2>&1; then
  bad "run reports an immediate launch failure"
else
  ok "run reports an immediate launch failure (exit 1)"
fi
has "$TMP/failrun.out" "boom from prx-run" && ok "run shows the launcher's stderr reason" \
  || bad "run shows the launcher's stderr reason"
has "$TMP/failrun.out" "did not start" && ok "run does not claim the app started" \
  || bad "run does not claim the app started"

# ---- 7. prx-run: shortcut and direct launch -----------------------------------
echo "== prx-run"
rm -f "$PRX_CALLS"
"$CLI" --foo bar >/dev/null 2>&1
check "CLI shortcut invokes prx-run and passes the app and args" bash -c \
  "grep -qF -- '-- /usr/bin/claude --foo bar' '$PRX_CALLS' 2>/dev/null"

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
check "no Wayland socket: auto falls back to X11" has "$TMP/m-nosock.log" "-- /usr/bin/app"
check "no Wayland socket: no env -u wrapper (prx login already clears the env)" hasnt "$TMP/m-nosock.log" "env -u"
check "no Wayland socket: CHROME_OZONE=x11" has "$TMP/m-nosock.log" "-e CHROME_OZONE=x11"
check "no Wayland socket: XDG_SESSION_TYPE=x11" has "$TMP/m-nosock.log" "-e XDG_SESSION_TYPE=x11"
run_prx "$TMP/m-w-nosock.log" --wayland
check "no Wayland socket: --wayland warns and uses X11" has "$TMP/m-w-nosock.log.err" "warning: wayland requested but no"
check "no Wayland socket: --wayland still runs X11" has "$TMP/m-w-nosock.log" "-e CHROME_OZONE=x11"
PRX_APP_DISPLAY=bogus PRX_KGSL_DEV="$FAKE_KGSL" "$RUN" --no-dbus -- /usr/bin/app >/dev/null 2>"$TMP/bogus.err" || true
check "invalid PRX_APP_DISPLAY is reported" has "$TMP/bogus.err" "invalid PRX_APP_DISPLAY 'bogus'"
check "invalid PRX_APP_DISPLAY falls back to auto (X11 here)" bash -c \
  "grep -qF -- '-e CHROME_OZONE=x11' '$PRX_CALLS'"

run_prx "$TMP/m-wd.log" --workdir /root/work
check "--workdir sets the guest working directory" has "$TMP/m-wd.log" "-w /root/work"
run_prx "$TMP/m-wd-default.log"
check "default guest working directory is /root" has "$TMP/m-wd-default.log" "-w /root"
check "relative --workdir is refused" bash -c \
  "! PRX_KGSL_DEV='$FAKE_KGSL' '$RUN' --no-dbus --workdir rel -- /usr/bin/app >/dev/null 2>&1"

# Config precedence: environment beats prx-apps.conf for PRX_NOGPU and PRX_KGSL_DEV.
printf 'PRX_NOGPU=0\nPRX_KGSL_DEV=/nonexistent/kgsl\n' > "$PRX_APPS_CONF"
rm -f "$PRX_CALLS"
PRX_NOGPU=1 PRX_KGSL_DEV="$FAKE_KGSL" "$RUN" --no-dbus -- /usr/bin/app >/dev/null 2>&1 || true
cp "$PRX_CALLS" "$TMP/nogpu-env.log" 2>/dev/null || : > "$TMP/nogpu-env.log"
check "env PRX_NOGPU=1 beats conf PRX_NOGPU=0" bash -c \
  "grep -qF -- 'LIBGL_ALWAYS_SOFTWARE=1' '$TMP/nogpu-env.log' && ! grep -qF -- '-b $FAKE_KGSL' '$TMP/nogpu-env.log'"
rm -f "$PRX_CALLS"
PRX_KGSL_DEV="$FAKE_KGSL" "$RUN" --no-dbus -- /usr/bin/app >/dev/null 2>&1 || true
cp "$PRX_CALLS" "$TMP/kgsl-env.log" 2>/dev/null || : > "$TMP/kgsl-env.log"
check "env PRX_KGSL_DEV beats conf PRX_KGSL_DEV" has "$TMP/kgsl-env.log" "-b $FAKE_KGSL"
printf 'PRX_NOGPU=1\n' > "$PRX_APPS_CONF"
run_prx "$TMP/conf-nogpu.log"
check "conf PRX_NOGPU=1 applies when the environment does not set it" has "$TMP/conf-nogpu.log" "LIBGL_ALWAYS_SOFTWARE=1"
rm -f "$PRX_APPS_CONF"

# Wayland socket present (tnland): Wayland is the default.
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
check "Wayland socket: no env -u wrapper" hasnt "$TMP/m-wl.log" "env -u"
check "Wayland socket: CHROME/CLAUDE/ANTIGRAVITY_OZONE=wayland" bash -c \
  "grep -qF -- '-e CHROME_OZONE=wayland' '$TMP/m-wl.log' && grep -qF -- '-e CLAUDE_OZONE=wayland' '$TMP/m-wl.log' && grep -qF -- '-e ANTIGRAVITY_OZONE=wayland' '$TMP/m-wl.log'"
check "Wayland GPU: PRX_VIRT_DRM=1 and FD_MESA_DEBUG=noubwc,notile" bash -c \
  "grep -qF -- '-e PRX_VIRT_DRM=1' '$TMP/m-wl.log' && grep -qF -- '-e FD_MESA_DEBUG=noubwc,notile' '$TMP/m-wl.log'"
check "Wayland GPU: kgsl Turnip env" bash -c \
  "grep -qF -- '-e MESA_LOADER_DRIVER_OVERRIDE=kgsl' '$TMP/m-wl.log' && grep -qF -- '-e TURNIP_KMD=kgsl' '$TMP/m-wl.log' && grep -qF -- '-e FD_FORCE_KGSL=1' '$TMP/m-wl.log'"
check "Wayland GPU: KGSL node bound into the guest" has "$TMP/m-wl.log" "-b $FAKE_KGSL"
check "Wayland GPU: ANGLE GLES + zwp_text_input_v3 chromium flags" has "$TMP/m-wl.log" \
  "-e PRX_CHROMIUM_FLAGS=--test-type --disable-crash-reporter --ignore-gpu-blocklist --use-gl=angle --use-angle=gles --ozone-platform=wayland --enable-wayland-ime --wayland-text-input-version=3"
check "Wayland GPU: exactly one PRX_CHROMIUM_FLAGS" bash -c \
  "test \$(grep -o -- '-e PRX_CHROMIUM_FLAGS=' '$TMP/m-wl.log' | wc -l) -eq 1"
check "Wayland GPU: no X11-only WSI workaround" hasnt "$TMP/m-wl.log" "MESA_VK_WSI_DEBUG=sw"
check "guest HOME=/root and XDG dirs are guest-internal" bash -c \
  "grep -qF -- '-e HOME=/root' '$TMP/m-wl.log' && grep -qF -- '-e XDG_CONFIG_HOME=/root/.config' '$TMP/m-wl.log' && grep -qF -- '-e XDG_DATA_HOME=/root/.local/share' '$TMP/m-wl.log' && grep -qF -- '-e XDG_CACHE_HOME=/root/.cache' '$TMP/m-wl.log' && grep -qF -- '-w /root' '$TMP/m-wl.log'"
check "no host HOME path reaches the guest" hasnt "$TMP/m-wl.log" "$HOME"

run_prx "$TMP/m-wl-nogpu.log" --nogpu
check "Wayland --nogpu: no KGSL bind and software GL" bash -c \
  "! grep -qF -- '-b $FAKE_KGSL' '$TMP/m-wl-nogpu.log' && grep -qF -- '-e LIBGL_ALWAYS_SOFTWARE=1' '$TMP/m-wl-nogpu.log'"
check "Wayland --nogpu still uses Wayland" has "$TMP/m-wl-nogpu.log" "-e WAYLAND_DISPLAY=wayland-0"
check "Wayland --nogpu chromium flags are Wayland without ANGLE" has "$TMP/m-wl-nogpu.log" \
  "-e PRX_CHROMIUM_FLAGS=--test-type --disable-crash-reporter --ozone-platform=wayland --enable-wayland-ime --wayland-text-input-version=3"

run_prx "$TMP/m-x11.log" --x11
check "--x11 overrides the Wayland default" hasnt "$TMP/m-x11.log" "-e WAYLAND_DISPLAY=wayland-0"
check "--x11: CHROME_OZONE=x11 and XDG_SESSION_TYPE=x11" bash -c \
  "grep -qF -- '-e CHROME_OZONE=x11' '$TMP/m-x11.log' && grep -qF -- '-e XDG_SESSION_TYPE=x11' '$TMP/m-x11.log'"
check "--x11: wayland socket not bound" hasnt "$TMP/m-x11.log" "-b $WL_SOCK:/tmp/xdg/wayland-0"
check "--x11 GPU chromium flags: ANGLE Vulkan on X11" has "$TMP/m-x11.log" \
  "-e PRX_CHROMIUM_FLAGS=--test-type --disable-crash-reporter --ignore-gpu-blocklist --use-gl=angle --use-angle=vulkan --enable-features=Vulkan --ozone-platform=x11"
run_prx "$TMP/m-x11-nogpu.log" --x11 --nogpu
check "--x11 --nogpu chromium flags: plain X11" has "$TMP/m-x11-nogpu.log" \
  "-e PRX_CHROMIUM_FLAGS=--test-type --disable-crash-reporter --ozone-platform=x11"

run_prx "$TMP/m-w.log" --wayland
check "--wayland with a socket selects Wayland" has "$TMP/m-w.log" "-e WAYLAND_DISPLAY=wayland-0"

# Helper daemons: a fast one runs, a hanging one is bounded by timeout and does not block the launch.
printf '#!%s\necho open-ensure >> "%s"\n' "$BASH_BIN" "$TMP/helper.log" > "$TMP/stub/prx-open-daemon"
printf '#!%s\nsleep 30\n' "$BASH_BIN" > "$TMP/stub/prx-sudo-daemon"
chmod +x "$TMP/stub/prx-open-daemon" "$TMP/stub/prx-sudo-daemon"
start_s=$SECONDS
run_prx "$TMP/m-helpers.log"
elapsed=$((SECONDS - start_s))
check "helper daemon ensure is run before launch" grep -qF -- 'open-ensure' "$TMP/helper.log"
if [ "$elapsed" -lt 10 ]; then ok "a hanging helper daemon does not block the launch"; else bad "a hanging helper daemon does not block the launch"; fi
rm -f "$TMP/stub/prx-open-daemon" "$TMP/stub/prx-sudo-daemon"

check "prx-apps with no tty prints a hint and exits 2" bash -c \
  "'$PA' </dev/null >/dev/null 2>&1; test \$? -eq 2"
check "prx-apps list without a rootfs fails cleanly" bash -c \
  "PRX_HOME='$TMP/none' '$PA' list >/dev/null 2>&1; test \$? -eq 1"

# ---- prx-run: shared D-Bus per display mode ------------------------------------
echo "== prx-run shared D-Bus"
DBUS_DIR="$ROOT/tmp/xdg"
mkdir -p "$DBUS_DIR"
# The rootfs path is too long for AF_UNIX, so a real socket is bound in $SOCKS and linked into place
# (prx-run tests with -S, which follows the link).
mksock() {
  rm -f "$1"
  local real="$SOCKS/s$RANDOM$RANDOM"
  python3 -c 'import socket, sys; s = socket.socket(socket.AF_UNIX); s.bind(sys.argv[1]); s.close()' "$real" && ln -s "$real" "$1"
}
# A real process whose comm is "dbus-daemon" (a copy of sleep), and an unrelated process (comm "sleep").
# A shell script takes its basename as comm, so this process reads as dbus-daemon.
printf '#!%s\ntrap '"'"'kill $! 2>/dev/null'"'"' TERM\nsleep 300 & wait\n' "$BASH_BIN" > "$TMP/fakebin/dbus-daemon"
chmod +x "$TMP/fakebin/dbus-daemon"
"$TMP/fakebin/dbus-daemon" & DPID=$!
sleep 300 & SPID=$!
sleep 0.2
[ "$(cat /proc/$DPID/comm 2>/dev/null)" = dbus-daemon ] && ok "fixture: fake bus process has comm dbus-daemon" \
  || bad "fixture: fake bus process has comm dbus-daemon"

mksock "$DBUS_DIR/prx-run-dbus-wayland.sock"; echo "$DPID" > "$DBUS_DIR/prx-run-dbus-wayland.pid"
"$RUN" --wayland --dbus-status >"$TMP/st-w.out" 2>&1; rc_w=$?
[ "$rc_w" = 0 ] && ok "--wayland --dbus-status: wayland bus running (exit 0)" || bad "--wayland --dbus-status: wayland bus running (exit 0)"
"$RUN" --x11 --dbus-status >/dev/null 2>&1 && bad "--x11 --dbus-status ignores the wayland bus" \
  || ok "--x11 --dbus-status ignores the wayland bus (exit 1)"
"$RUN" --dbus-status >"$TMP/st-both.out" 2>&1
[ "$?" = 0 ] && ok "--dbus-status with no mode flag: exit 0 when any mode bus runs" \
  || bad "--dbus-status with no mode flag: exit 0 when any mode bus runs"
has "$TMP/st-both.out" "(wayland) running" && has "$TMP/st-both.out" "(x11) stopped" \
  && ok "--dbus-status reports each mode bus separately" || bad "--dbus-status reports each mode bus separately"

# PID reuse: an x11 pidfile naming a live non-dbus process must read as stopped, and must not be killed.
mksock "$DBUS_DIR/prx-run-dbus-x11.sock"; echo "$SPID" > "$DBUS_DIR/prx-run-dbus-x11.pid"
"$RUN" --x11 --dbus-status >/dev/null 2>&1 && bad "pidfile of a reused pid is not trusted" \
  || ok "pidfile of a reused pid is not trusted (x11 reads stopped)"
"$RUN" --dbus-stop --x11 >/dev/null 2>&1
check "--dbus-stop never signals a reused pid" kill -0 "$SPID"
check "--dbus-stop removes the x11 socket and pidfile" bash -c \
  "test ! -e '$DBUS_DIR/prx-run-dbus-x11.sock' && test ! -e '$DBUS_DIR/prx-run-dbus-x11.pid'"

# --dbus-stop with no mode flag stops the real wayland bus.
"$RUN" --dbus-stop >/dev/null 2>&1
wait "$DPID" 2>/dev/null
check "--dbus-stop ends the wayland bus process" bash -c "! kill -0 $DPID 2>/dev/null"
check "--dbus-stop removes the wayland socket and pidfile" bash -c \
  "test ! -e '$DBUS_DIR/prx-run-dbus-wayland.sock' && test ! -e '$DBUS_DIR/prx-run-dbus-wayland.pid'"
kill "$SPID" 2>/dev/null; wait "$SPID" 2>/dev/null

# Stale lock: the holder is dead, so the lock is reclaimed at once and the bus start is attempted.
rm -rf "$DBUS_DIR"; mkdir -p "$DBUS_DIR"
LOCKX="$DBUS_DIR/prx-run-dbus-x11.lock"
mkdir "$LOCKX"
( exit 0 ) & DEAD=$!; wait "$DEAD" 2>/dev/null
echo "$DEAD" > "$LOCKX/pid"
rm -f "$PRX_CALLS"
"$RUN" --x11 --dbus-ensure >/dev/null 2>&1; rc_e=$?
check "stale lock with a dead holder: bus start is attempted" has "$PRX_CALLS" "dbus-daemon"
check "stale lock with a dead holder: lock is released" test ! -d "$LOCKX"
[ "$rc_e" = 1 ] && ok "--dbus-ensure reports failure when the stub starts no bus (exit 1)" \
  || bad "--dbus-ensure reports failure when the stub starts no bus (exit 1)"

# A failed bus start is a warning, not a silent skip.
rm -f "$PRX_CALLS"
"$RUN" --x11 -- /usr/bin/app >/dev/null 2>"$TMP/dbus-warn.err" || true
check "failed shared D-Bus start prints a warning" has "$TMP/dbus-warn.err" "warning: shared D-Bus (x11) could not start"
check "app still launches without the bus" has "$PRX_CALLS" "-- /usr/bin/app"
rm -rf "$DBUS_DIR"

# ---- unpin: generated files only ----------------------------------------------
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
"$PA" unpin workdir-app >/dev/null 2>&1 || bad "unpin workdir-app"
"$PA" unpin inject-app >/dev/null 2>&1 || bad "unpin inject-app"
"$PA" unpin slash-app >/dev/null 2>&1 || bad "unpin slash-app"
"$PA" unpin traversal-app >/dev/null 2>&1 || bad "unpin traversal-app"
"$PA" unpin workdir-bad >/dev/null 2>&1 || bad "unpin workdir-bad"
"$PA" unpin symicon-app >/dev/null 2>&1 || bad "unpin symicon-app"
"$PA" unpin symlink-app >/dev/null 2>&1 || true

if "$PA" unpin nothing-here >/dev/null 2>&1; then bad "unpin of an unknown app fails"; else ok "unpin of an unknown app fails"; fi

# ---- install.sh --uninstall with leftover pins ---------------------------------
echo "== uninstall warns about leftover pins"
"$PA" pin claude >/dev/null 2>&1 || bad "re-pin claude for the uninstall check"
bash "$SRC/install.sh" --prefix "$L" --uninstall >"$TMP/uninst-pins.out" 2>&1
has "$TMP/uninst-pins.out" "prx-app-claude.desktop" && has "$TMP/uninst-pins.out" "remain" \
  && ok "--uninstall warns about remaining pins" || bad "--uninstall warns about remaining pins"
has "$TMP/uninst-pins.out" "claude-prx" && ok "--uninstall lists the leftover CLI shortcut" \
  || bad "--uninstall lists the leftover CLI shortcut"
check "--uninstall did not delete the pins" test -f "$XDG_APPS/prx-app-claude.desktop"
check "--uninstall did not delete the CLI shortcut" test -x "$CLI"
bash "$SRC/install.sh" --prefix "$L" >/dev/null 2>&1 || bad "reinstall after the uninstall check"
"$PA" unpin claude >/dev/null 2>&1 || bad "unpin claude after the uninstall check"

# ---- summary ------------------------------------------------------------------
echo
echo "prx-apps tests: $pass passed, $fails failed"
[ "$fails" -eq 0 ]
