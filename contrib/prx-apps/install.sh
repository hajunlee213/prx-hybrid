#!/usr/bin/env bash
# Optional installer for contrib/prx-apps: prx-run, prx-apps, prx-apps-launch and the
# "PRX Apps" entry in the XFCE app drawer. Nothing outside the chosen prefix (and the optional
# ~/.config/prx-apps.conf) is touched. Does not install prx itself.
set -eu

SRC_DIR="$(cd "$(dirname "$0")" && pwd)"
PREFIX_DIR="$HOME/.local"
DISTRO="ubuntu"
WITH_DESKTOP=1
ACTION=install

usage() {
  cat <<'EOF'
Usage: contrib/prx-apps/install.sh [options]

Options:
  --prefix DIR     install under DIR (default: $HOME/.local)
  --distro NAME    default container for prx-run / prx-apps (default: ubuntu).
                   A non-ubuntu name is written as PRX_APP_DISTRO to ~/.config/prx-apps.conf
                   only when that file does not already set PRX_APP_DISTRO.
  --no-desktop     do not install the PRX Apps .desktop entry and icon
  --uninstall      remove the files installed by this script (keeps your config file and any
                   prx-apps pins, which are reported but not removed)
  -h, --help       show this help

Installs:
  DIR/bin/prx-run  DIR/bin/prx-apps  DIR/bin/prx-apps-launch
  DIR/share/icons/prx-apps.svg  DIR/share/applications/prx-apps.desktop   (unless --no-desktop)
EOF
}

die() { echo "install.sh: $*" >&2; exit 1; }

while [ $# -gt 0 ]; do
  case "$1" in
    --prefix)     [ $# -ge 2 ] || die "--prefix needs a directory"; PREFIX_DIR="$2"; shift 2 ;;
    --prefix=*)   PREFIX_DIR="${1#--prefix=}"; shift ;;
    --distro)     [ $# -ge 2 ] || die "--distro needs a name"; DISTRO="$2"; shift 2 ;;
    --distro=*)   DISTRO="${1#--distro=}"; shift ;;
    --no-desktop) WITH_DESKTOP=0; shift ;;
    --uninstall)  ACTION=uninstall; shift ;;
    -h|--help)    usage; exit 0 ;;
    *)            die "unknown option: $1 (see --help)" ;;
  esac
done

case "$DISTRO" in
  ''|.|..|*[!A-Za-z0-9._-]*) die "invalid distro name: '$DISTRO' (use letters, digits, '.', '_' or '-')" ;;
esac

# Uninstall must not create anything: only install creates the prefix.
if [ "$ACTION" = install ]; then
  mkdir -p "$PREFIX_DIR"
fi
if [ -d "$PREFIX_DIR" ]; then
  PREFIX_DIR="$(cd "$PREFIX_DIR" && pwd)"
fi
BIN_DIR="$PREFIX_DIR/bin"
ICON_DIR="$PREFIX_DIR/share/icons"
APP_DIR="$PREFIX_DIR/share/applications"
CONF_FILE="${PRX_APPS_CONF:-$HOME/.config/prx-apps.conf}"
XDG_APPS="${XDG_DATA_HOME:-$HOME/.local/share}/applications"

refresh_desktop_db() {
  if command -v update-desktop-database >/dev/null 2>&1 && [ -d "$APP_DIR" ]; then
    update-desktop-database "$APP_DIR" >/dev/null 2>&1 || true
  fi
}

# Files that prx-apps generated (pins and CLI shortcuts) and that --uninstall leaves in place.
warn_leftover_pins() {
  local f found=""
  for f in "$XDG_APPS"/*.desktop "$BIN_DIR"/*; do
    if [ -f "$f" ] && grep -qxF -- '# Generated-By: prx-apps' "$f" 2>/dev/null; then
      found="$found  $f"$'\n'
    fi
  done
  if [ -n "$found" ]; then
    echo "warning: prx-apps generated files remain and were not removed:" >&2
    printf '%s' "$found" >&2
    echo "  remove them with 'prx-apps unpin <slug>' (or by hand) if you no longer want them" >&2
  fi
  return 0
}

if [ "$ACTION" = uninstall ]; then
  for f in "$BIN_DIR/prx-run" "$BIN_DIR/prx-apps" "$BIN_DIR/prx-apps-launch" \
           "$ICON_DIR/prx-apps.svg" "$APP_DIR/prx-apps.desktop"; do
    if [ -e "$f" ] || [ -L "$f" ]; then
      rm -f "$f"
      echo "removed $f"
    fi
  done
  refresh_desktop_db
  warn_leftover_pins
  echo "prx-apps uninstalled from $PREFIX_DIR (config $CONF_FILE kept)"
  exit 0
fi

for f in prx-run prx-apps prx-apps-launch prx-apps.svg; do
  [ -f "$SRC_DIR/$f" ] || die "missing source file: $SRC_DIR/$f"
done

mkdir -p "$BIN_DIR"
install -m 0755 "$SRC_DIR/prx-run" "$BIN_DIR/prx-run"
install -m 0755 "$SRC_DIR/prx-apps" "$BIN_DIR/prx-apps"
install -m 0755 "$SRC_DIR/prx-apps-launch" "$BIN_DIR/prx-apps-launch"

# Termux has no /usr/bin/env: point the installed copies' shebangs at the real interpreters.
# Only the installed copies are patched; the repository sources are left unchanged.
if [ ! -x /usr/bin/env ]; then
  bash_bin="$(command -v bash || true)"
  python_bin="$(command -v python3 || true)"
  [ -n "$bash_bin" ] || die "bash not found; cannot patch shebangs"
  sed -i "1s|^#!/usr/bin/env bash|#!$bash_bin|" "$BIN_DIR/prx-run" "$BIN_DIR/prx-apps-launch"
  if [ -n "$python_bin" ]; then
    sed -i "1s|^#!/usr/bin/env python3|#!$python_bin|" "$BIN_DIR/prx-apps"
  fi
fi

if [ "$WITH_DESKTOP" = 1 ]; then
  # The Exec= value is the launcher path; a path with spaces is quoted. Characters that would need
  # escaping inside Exec= are refused rather than written half-escaped.
  case "$BIN_DIR" in
    *'"'*|*'\'*|*'$'*|*'`'*|*'%'*) die "prefix path '$BIN_DIR' has characters that cannot go into Exec=; use another --prefix" ;;
  esac
  case "$BIN_DIR" in
    *' '*) EXEC_VALUE="\"$BIN_DIR/prx-apps-launch\"" ;;
    *)     EXEC_VALUE="$BIN_DIR/prx-apps-launch" ;;
  esac
  mkdir -p "$ICON_DIR" "$APP_DIR"
  install -m 0644 "$SRC_DIR/prx-apps.svg" "$ICON_DIR/prx-apps.svg"
  cat > "$APP_DIR/prx-apps.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=PRX Apps
Comment=Launch and pin prx container apps
Exec=$EXEC_VALUE
Icon=$ICON_DIR/prx-apps.svg
Terminal=false
StartupWMClass=prx-apps
Categories=System;Utility;
EOF
  chmod 0644 "$APP_DIR/prx-apps.desktop"
  refresh_desktop_db
fi

if [ "$DISTRO" != ubuntu ]; then
  if [ -f "$CONF_FILE" ] && grep -q '^[[:space:]]*\(export[[:space:]]\+\)\?PRX_APP_DISTRO=' "$CONF_FILE"; then
    echo "note: $CONF_FILE already sets PRX_APP_DISTRO; left unchanged (--distro $DISTRO not written)"
  else
    mkdir -p "$(dirname "$CONF_FILE")"
    # Keep the existing last line intact: start a new line first if the file does not end with one.
    if [ -s "$CONF_FILE" ] && [ -n "$(tail -c 1 "$CONF_FILE")" ]; then
      printf '\n' >> "$CONF_FILE"
    fi
    printf 'PRX_APP_DISTRO=%s\n' "$DISTRO" >> "$CONF_FILE"
    echo "wrote PRX_APP_DISTRO=$DISTRO to $CONF_FILE"
  fi
fi

echo "prx-apps installed under $PREFIX_DIR"
echo "  $BIN_DIR/prx-run  $BIN_DIR/prx-apps  $BIN_DIR/prx-apps-launch"
if [ "$WITH_DESKTOP" = 1 ]; then
  echo "  $APP_DIR/prx-apps.desktop  (PRX Apps in the app drawer)"
fi
case ":$PATH:" in
  *":$BIN_DIR:"*) ;;
  *) echo "note: $BIN_DIR is not in PATH" ;;
esac
