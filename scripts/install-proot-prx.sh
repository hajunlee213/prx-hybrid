#!/usr/bin/env bash
# install-proot-prx.sh - fetch, build and install proot-prx, the PRoot fork
# that prx uses as its static-program fallback (prx --prx-escape).
#
# proot-prx is a SEPARATE program, licensed GPL-2.0-or-later, developed in its
# own repository (default: https://github.com/hajunlee213/proot-prx.git).
# This script only clones (or reuses an existing checkout of) that repository,
# builds it and installs its binaries. prx never vendors proot-prx source; it
# only runs proot-prx as a separate process.
#
# Usage: bash scripts/install-proot-prx.sh [--prefix DIR] [--src DIR]
#        [--repo URL] [--ref REF] [--jobs N] [--dry-run] [-h|--help]
set -eu

DEFAULT_REPO=https://github.com/hajunlee213/proot-prx.git
DEFAULT_REF=prx-escape

PREFIX_DIR=${PREFIX:-$HOME/.local}
SRC=""
REPO=$DEFAULT_REPO
REF=$DEFAULT_REF
JOBS=4
DRY_RUN=0

usage() {
	cat <<'EOF'
Usage: install-proot-prx.sh [options]

Fetch (or reuse), build and install proot-prx, the PRoot fork prx uses for
static programs. proot-prx is a separate GPL-2.0-or-later program built from
its own repository; prx only runs it as a separate process.

Options:
  --prefix DIR   install prefix (default: $PREFIX if set, else $HOME/.local)
  --src DIR      build from an existing proot-prx checkout instead of cloning
  --repo URL     git repository to clone (default: https://github.com/hajunlee213/proot-prx.git)
  --ref REF      branch, tag or commit to build (default: prx-escape)
  --jobs N       parallel make jobs (default: 4)
  --dry-run      print the commands and change nothing
  -h, --help     show this help

Without --src the checkout lives in ${XDG_CACHE_HOME:-$HOME/.cache}/prx/proot-prx
and is updated (fetch + checkout) on rerun.
EOF
}

die() {
	printf 'error: %s\n' "$*" >&2
	exit 1
}

say() {
	printf '%s\n' "$*"
}

# Run a command, or with --dry-run only print it.
run() {
	if [ "$DRY_RUN" = 1 ]; then
		printf '+'
		printf ' %q' "$@"
		printf '\n'
	else
		"$@"
	fi
}

while [ $# -gt 0 ]; do
	case $1 in
	--prefix)
		[ $# -ge 2 ] || die "--prefix needs a directory"
		PREFIX_DIR=$2
		shift 2
		;;
	--src)
		[ $# -ge 2 ] || die "--src needs a directory"
		SRC=$2
		shift 2
		;;
	--repo)
		[ $# -ge 2 ] || die "--repo needs a URL"
		REPO=$2
		shift 2
		;;
	--ref)
		[ $# -ge 2 ] || die "--ref needs a name"
		REF=$2
		shift 2
		;;
	--jobs)
		[ $# -ge 2 ] || die "--jobs needs a number"
		JOBS=$2
		shift 2
		;;
	--dry-run)
		DRY_RUN=1
		shift
		;;
	-h | --help)
		usage
		exit 0
		;;
	*)
		printf 'error: unknown option: %s\n\n' "$1" >&2
		usage >&2
		exit 1
		;;
	esac
done

case $JOBS in
'' | *[!0-9]*) die "--jobs must be a positive integer, got '$JOBS'" ;;
esac
[ "$JOBS" -ge 1 ] || die "--jobs must be at least 1"

# Termux has no /usr/bin/env and its packages live under $PREFIX.
TERMUX=0
case ${PREFIX:-}$PREFIX_DIR in
*com.termux*) TERMUX=1 ;;
esac
if [ -n "${TERMUX_VERSION:-}" ]; then
	TERMUX=1
fi

# The contract prx expects, read from the prx script next to scripts/.
SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
PRX_SCRIPT=$SCRIPT_DIR/../prx
[ -f "$PRX_SCRIPT" ] || die "cannot find $PRX_SCRIPT (this script must stay in the prx repository)"
EXPECTED=$(sed -n 's/^PRX_ESC_CONTRACT=\([^[:space:];#]*\).*/\1/p' "$PRX_SCRIPT" | head -n 1)
[ -n "$EXPECTED" ] || die "PRX_ESC_CONTRACT not found in $PRX_SCRIPT"

# Preflight: dependencies.
missing=""
if [ -z "$SRC" ] && ! command -v git >/dev/null 2>&1; then
	missing="$missing git"
fi
if ! command -v make >/dev/null 2>&1; then
	missing="$missing make"
fi
if ! command -v cc >/dev/null 2>&1 && ! command -v clang >/dev/null 2>&1; then
	missing="$missing cc/clang"
fi
talloc_dirs=("$PREFIX_DIR/include" "${PREFIX:-/nonexistent}/include" /usr/include)
if [ "$TERMUX" = 1 ]; then
	talloc_dirs+=(/data/data/com.termux/files/usr/include)
fi
have_talloc=0
for d in "${talloc_dirs[@]}"; do
	if [ -f "$d/talloc.h" ]; then
		have_talloc=1
		break
	fi
done
if [ "$have_talloc" = 0 ]; then
	missing="$missing libtalloc"
fi
if [ -n "$missing" ]; then
	printf 'error: missing dependencies:%s\n' "$missing" >&2
	printf 'hint: Termux:        pkg install git clang make libtalloc\n' >&2
	printf 'hint: Debian/Ubuntu: apt install git build-essential libtalloc-dev\n' >&2
	exit 1
fi

# Source tree: an existing checkout, or a cached clone that is updated.
if [ -n "$SRC" ]; then
	[ -f "$SRC/src/GNUmakefile" ] || [ -f "$SRC/src/Makefile" ] || die "--src $SRC has no src/GNUmakefile"
	BUILD_SRC=$SRC
else
	BUILD_SRC=${XDG_CACHE_HOME:-$HOME/.cache}/prx/proot-prx
	if [ ! -d "$BUILD_SRC/.git" ]; then
		[ ! -e "$BUILD_SRC" ] || die "$BUILD_SRC exists but is not a git checkout; pass --src DIR"
		say "Cloning $REPO into $BUILD_SRC"
		run mkdir -p "$(dirname "$BUILD_SRC")"
		run git clone --quiet "$REPO" "$BUILD_SRC"
	else
		say "Updating $BUILD_SRC"
	fi
	run git -C "$BUILD_SRC" remote set-url origin "$REPO"
	run git -C "$BUILD_SRC" fetch --quiet origin "$REF"
	run git -C "$BUILD_SRC" checkout --quiet --detach FETCH_HEAD
fi

# Build exactly as known to work on Termux; loader path is baked in.
make_args=(-C "$BUILD_SRC/src" "-j$JOBS" "PROOT_UNBUNDLE_LOADER=$PREFIX_DIR/libexec/proot-prx")
if [ "$TERMUX" = 1 ]; then
	make_args+=(PROOT_WITH_LIBANDROID_SHMEM=true)
fi
say "Building proot-prx in $BUILD_SRC"
run make "${make_args[@]}"

# Install the binaries.
BIN=$PREFIX_DIR/bin/proot-prx
LOADER_DIR=$PREFIX_DIR/libexec/proot-prx
run install -Dm755 "$BUILD_SRC/src/proot" "$BIN"
run install -Dm755 "$BUILD_SRC/src/loader/loader" "$LOADER_DIR/loader"
# The 32-bit loader is built as loader-m32 and installed under the name loader32.
if [ -f "$BUILD_SRC/src/loader/loader-m32" ]; then
	run install -Dm755 "$BUILD_SRC/src/loader/loader-m32" "$LOADER_DIR/loader32"
elif [ -f "$BUILD_SRC/src/loader/loader32" ]; then
	run install -Dm755 "$BUILD_SRC/src/loader/loader32" "$LOADER_DIR/loader32"
fi

# Verify the escape contract prx expects.
if [ "$DRY_RUN" = 1 ]; then
	run "$BIN" --prx-escape-version
	say "Dry run: expected escape contract is $EXPECTED (from $PRX_SCRIPT)."
	say "Dry run: nothing was changed. Would install proot-prx to $BIN."
	exit 0
fi

GOT=$("$BIN" --prx-escape-version 2>/dev/null) || GOT=""
GOT=${GOT%%$'\n'*}
if [ "$GOT" != "$EXPECTED" ]; then
	die "proot-prx escape contract mismatch: got '$GOT', prx expects '$EXPECTED' (build the prx-escape ref)"
fi
say "OK: proot-prx answers escape contract $GOT"

case ":$PATH:" in
*":$PREFIX_DIR/bin:"*) ;;
*) say "warning: $PREFIX_DIR/bin is not in PATH; prx needs proot-prx found there or in PATH" ;;
esac
say "Installed proot-prx to $BIN (loader in $LOADER_DIR). $PREFIX_DIR/bin must be in PATH."
