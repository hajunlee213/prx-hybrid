# prx-hybrid

prx-hybrid is a fork of [prx](https://github.com/HilmiRidho/prx) by HilmiCode (Apache-2.0). The command is still `prx`.

`prx` is a user-space container / path-translation engine (glibc rootfs, no root needed). It runs a glibc-based Linux root filesystem as an unprivileged user, without root, namespaces or ptrace. Paths are translated by an `LD_PRELOAD` shim, and the guest's dynamic loader and libc are patched at run time. prx-hybrid adds two fallbacks for code the shim cannot see: an in-process patcher (svcpatch) and a proot-based route with the proot-prx escape.

Current version: **1.1.0** (see [Changelog](#changelog)).

## Architecture

Three routes run a program. The shim is the default. The other two cover what the shim cannot see.

    prx starts a program
          |
          +-- dynamic glibc ELF (PT_INTERP) ------------> [1] shim
          |                                               LD_PRELOAD shim + patched loader
          |                                               children stay in the shim
          |
          +-- dynamic ELF with raw svc path calls ------> [2] svcpatch (aarch64)
          |   (detected, or listed in PRX_RAWSYS)         svc sites patched to in-process
          |                                               traps; children stay in the shim
          |
          +-- static ELF, dynamic Go, PRX_PROOT_FORCE ---> [3] proot-prx (ptrace)
                                                          --prx-escape for static ELF:
                                                          dynamic children go back to [1]

Name lists (`PRX_PROOT_SKIP`, `PRX_PROOT_FORCE`, `PRX_RAWSYS`) override detection. Outside aarch64, or with `PRX_SVCPATCH=0`, a `PRX_RAWSYS` program takes route [3] instead of [2]. The table in [How it works](#how-it-works) lists every case.

## How it works

The shim and the patched loader are the default path for every program. Only code the shim cannot see goes to a fallback: static ELF files, and raw syscalls in a program's own code. A dynamic program started under a fallback is handed back to the shim. The in-process fallback (svcpatch) is preferred over the out-of-process one (proot, with the escape).

On aarch64, raw syscalls are also detected from the binary: when a dynamic program's own code has a raw `svc #0` whose number is a path syscall, svcpatch turns on for it without any list (the first run scans the binary; the result is cached per binary). Go programs are not detected this way; they stay under proot. The name lists (`PRX_RAWSYS`, `PRX_PROOT_FORCE`, `PRX_PROOT_SKIP`) remain for what detection misses and for overrides. The table shows which path each kind of target takes.

| Target | How it is detected | Path | Children |
| --- | --- | --- | --- |
| Dynamic glibc ELF | `PT_INTERP` present | patched loader + shim (default) | stay in the shim |
| Dynamic ELF named in `PRX_RAWSYS`, aarch64 | name match | shim, with its raw `svc #0` sites patched to in-process traps (svcpatch) | stay in the shim |
| Dynamic non-Go ELF with a raw path syscall in its own code, aarch64 | `svc #0` with a known path-syscall number found by the scan (`PRX_SVCPATCH` not `0` or `list`) | shim + svcpatch, as above | stay in the shim |
| Dynamic ELF named in `PRX_RAWSYS`, svcpatch unavailable (`PRX_SVCPATCH=0` or not aarch64) | name match; proot enabled (otherwise the default path) | proot, fully traced | stay traced |
| Dynamic Go ELF | Go runtime detected; proot enabled | proot, fully traced | stay traced (no escape) |
| Dynamic ELF named in `PRX_PROOT_FORCE` | name match; proot enabled | proot, fully traced | stay traced |
| Static ELF, `proot-prx` | no `PT_INTERP`; proot accepts `--prx-escape` | proot with the escape | dynamic children return to the shim |
| Static ELF, upstream proot | no `PT_INTERP`; no escape | proot, fully traced | stay traced |
| Static ELF, no proot | no `PT_INTERP`; `PRX_PROOT=0` or no proot found | runs on the host, no path translation | none |
| Dynamic ELF with the Android linker as interpreter | `PT_INTERP` is `/system/bin/linker64` or `linker`; program in an identity bind | runs on the host | none (`PRX_PROOT_FORCE` overrides this) |
| Dynamic ELF in an identity bind whose interpreter is not in the rootfs | `PT_INTERP` not found under the rootfs | runs on the host | none |
| Named in `PRX_PROOT_SKIP` | name match | the rules above are ignored: dynamic programs use the shim only, static ones run on the host | none |
| QEMU or pemu session | rootfs of another architecture, or `PRX_QEMU` set | run under qemu-user or pemu; proot and svcpatch off | none |

When a name is in several lists, the precedence is `PRX_PROOT_SKIP` > `PRX_PROOT_FORCE` > `PRX_RAWSYS`.

A child started with an empty environment (`env -i`) keeps the session's proot, svcpatch and list settings unless it sets those variables itself, because unset values fall back to the session's values.

For the design history, see [docs/design.md](docs/design.md).

## Requirements

- Linux on x86_64 or aarch64 (including Termux on Android).
- `bash` 4.3+, `coreutils`, `tar`, `findutils`, `sed`, `grep`.
- `gcc` or `clang` (compiles the shim).
- `proot-prx`: the supported fallback for static programs (see [proot fallback](#proot-fallback)). Install it with `make install-proot-prx PREFIX=...` (see [Install](#install)). To build it by hand, use the [prx-escape fork of PRoot](https://github.com/hajunlee213/proot-prx) (branch `prx-escape`) and install the binary as `proot-prx` in `PATH`.
  - prx checks the build with `proot-prx --prx-escape-version`, which must print the escape contract prx expects (`1`). Any other answer turns the escape off with a warning. Rebuild `proot-prx` after updating prx or proot-prx.
  - Upstream `proot` also works, in a degraded mode: static programs and everything they start stay fully traced under ptrace, which is slower. prx warns about it once per `prx login`; `PRX_PROOT_ESCAPE=0` silences the warning.
  - Without any proot, static programs run on the host without path translation.
- Optional:
  - `curl`: install from a URL.
  - `xz`, `zstd`, `bzip2`: extract rootfs archives in those formats.
  - `qemu-user`: run a rootfs of the other architecture (or i386), or use the built-in [pemu](#pemu-built-in-emulator-experimental).

## Install

From source, with the proot-prx fallback (recommended):

    make install PREFIX="$HOME/.local"                    # prx
    make install-proot-prx PREFIX="$HOME/.local"          # proot-prx and its loader
    prx build                                             # shim, loader patcher, emulator

`make install-proot-prx` runs `scripts/install-proot-prx.sh`. It clones [proot-prx](https://github.com/hajunlee213/proot-prx) into `~/.cache/prx/proot-prx`, builds it, installs `$PREFIX/bin/proot-prx` and `$PREFIX/libexec/proot-prx/loader`, and checks `proot-prx --prx-escape-version` against the contract (`1`). When the script runs directly, it also takes `--src DIR`, `--repo URL`, `--ref REF`, `--jobs N` and `--dry-run`.

Build dependencies:

- Termux: `pkg install git clang make libtalloc`
- Debian / Ubuntu: `sudo apt install git build-essential libtalloc-dev`

`make check` also runs `check-proot-prx` when proot-prx is installed; it is skipped otherwise. For a manual build of proot-prx, see the README in the proot-prx repository.

### Option 1: `.deb` package

Download the package from the releases page, or build it yourself:

    packaging/build-deb.sh debian    # -> prx_<ver>_all.deb        (Debian/Ubuntu, prefix /usr)
    packaging/build-deb.sh termux    # -> prx_<ver>_termux_all.deb (Termux)

Then install it:

    sudo apt install ./prx_<ver>_all.deb          # Debian / Ubuntu
    apt install ./prx_<ver>_termux_all.deb        # Termux

### Option 2: Manual (from source)

    make install                                  # PREFIX=/usr/local by default
    make install PREFIX=/usr DESTDIR=pkgroot      # for packagers
    make uninstall                                # same PREFIX / DESTDIR
    make check                                    # lint + smoke tests + emulator self-tests

The shim is compiled per user on the first `prx login` (or with `prx build`) and rebuilt automatically when its sources change.

## Quick start

    prx install debian rootfs.tar.gz --sha256 <HEX>   # or a URL instead of a file
    prx login debian                                  # shell as fake root
    prx login debian -- uname -a                      # run one command
    prx login debian --no-root-id -b /sdcard          # run as host user, bind a host path
    prx list                                          # installed containers

Always pass `--sha256`; without it the archive's integrity is not verified. See `man prx` or `prx help` for everything else.

## Commands

| Command | Purpose |
| --- | --- |
| `prx build` | Compile the shim, loader patcher and (if possible) the built-in emulator. |
| `prx install NAME FILE\|URL [--sha256 HEX]` | Extract a rootfs archive as container `NAME`. |
| `prx login NAME [options] [-- cmd]` | Start a shell, or run one command, in the container. |
| `prx list` | List installed containers. |
| `prx fixperm NAME` | Repair permissions and flush the library-path cache. |
| `prx remove NAME` | Delete a container. |
| `prx --version` / `prx help` | Print version / usage. |

`prx login` options:

| Option | Meaning |
| --- | --- |
| `-b, --bind PATH` / `HOST:GUEST` | Bind a host path into the guest (max 50; no `:` or `=` in paths). |
| `-w, --workdir DIR` | Initial working directory (default `/root`). |
| `-e, --env KEY=VAL` | Pass an environment variable. |
| `--no-root-id` | Run as the host user instead of fake root. |
| `--no-seccomp` | Skip the host-seccomp workarounds. |
| `--trace` | Debug syscall and seccomp tracing. |

## Environment

| Variable | Meaning |
| --- | --- |
| `PRX_HOME` | Data directory (default `~/.local/share/prx`). |
| `PRX_SRCDIR` | Directory with `prx.c`, `ldpatch.c` and `shim/`. |
| `PRX_SECCOMP` | `0` disables the seccomp workarounds (same as `--no-seccomp`). |
| `PRX_SHIM_CFLAGS` | Extra shim compiler flags; run `prx build` afterwards. |
| `PRX_DNS` | Guest nameservers (IPv4/IPv6), separated by `,`, `;` or blanks. |
| `PRX_QEMU` | Specific `qemu-user` binary; `PRX_QEMU=pemu` selects the built-in emulator. |
| `PRX_PROOT` | proot binary for the static and Go fallback; `0` disables it. Default: `proot-prx` in `PATH`, else `proot-prx` next to the prx script, else `proot`. |
| `PRX_PROOT_ESCAPE` | `0` turns off the proot escape (see [proot fallback](#proot-fallback)). |
| `PRX_PROOT_SKIP` | Colon list of guest paths or names excluded from the proot fallback and from svcpatch: they run on the plain shim. Checked first (see [How it works](#how-it-works)). |
| `PRX_PROOT_FORCE` | Colon list of guest paths or names that always run under proot (full trace). Your list only: no preset and no conf file. Use it for a program that svcpatch handles badly. |
| `PRX_RAWSYS` | Colon list of guest paths or names of programs that make raw syscalls. One list, merged from the built-in preset `bun:uv:uvx:ruff:mise`, `${XDG_CONFIG_HOME:-~/.config}/prx/rawsys.conf` (one name or path per line, `#` starts a comment), the inherited value and `-e PRX_RAWSYS=...`. `-e PRX_RAWSYS=` (empty) clears the list for that session. On aarch64 these run with svcpatch; otherwise under proot, fully traced, when proot is available. |
| `PRX_RAWSYS_PRESET` | `0` leaves out the built-in `PRX_RAWSYS` preset. Default `1`. |
| `PRX_SVCPATCH` | A switch, not a list. `0` turns svcpatch off, so `PRX_RAWSYS` programs go to proot instead. `list` keeps svcpatch for `PRX_RAWSYS` programs only (no detection from the binary). Default `1`: the list plus detection. |
| `PRX_CHROMIUM_COMPAT` | `0` disables automatic `--no-sandbox` and `PRX_CHROMIUM_FLAGS` injection for Chromium/Electron/CEF main binaries (detected by sibling `resources.pak` + `icudtl.dat` and ELF size ≥ 16 MiB). Default `1`. |
| `PRX_CHROMIUM_FLAGS` | Space-separated extra flags (up to 32) injected into detected Chromium/Electron/CEF main binaries (skipping duplicates, child `--type=*` processes, `--version`/`--help`, helper binaries, and GPU flags when the command line overrides GPU mode). |
| `PRX_NO_ARGV0` | `1` never passes `--argv0` to the loader (auto-detected for glibc < 2.33). |
| `PRX_KEEP` | `1` leaves guest processes running after `prx login` exits. |
| `PEMU_JIT` | `0` disables the pemu JIT (pass with `-e PEMU_JIT=0`). |
| `CC` | C compiler used to build the shim. |

Set inside the guest by `prx login` (not a host variable): `PRX=1` tells guest tools that they run in a prx container, so they can skip nested user-namespace or `bwrap` sandboxes. The default guest `PATH` is `$HOME/.local/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin`; the `$HOME/.local/bin` entry is there because non-login shells (such as `bash -c`) do not read `~/.bashrc`. `-e PRX=0` and `-e PATH=...` override both defaults.

Desktop integration knobs (`PRX_OPEN_AUTO`, `PRX_OPEN_SOCK_DIR`) are described in [Desktop integration](#desktop-integration-optional).

Debugging: `PRX_SVCPATCH_DEBUG`, `--trace`.

Variables prx passes to the shim internally are listed in prx(1).

## Layout

    prx            shell front-end (pure bash)
    src/prx.c      shim entry point (includes src/shim/*.h)
    src/ldpatch.c  glibc loader/libc patcher
    src/pemu.c     built-in emulator: aarch64 guest on x86_64 hosts
    src/pemu_x64.c built-in emulator: x86_64 guest on aarch64 hosts
    man/prx.1      manual page
    tests/         smoke tests, shim tests, emulator self-tests and fuzzers
    packaging/     build-deb.sh [debian|termux]
    scripts/       install-proot-prx.sh (fetch, build and install proot-prx)
    contrib/       opt-in desktop helpers (pipewire, prx-apps, prx-open, sudo-bridge, system-bus)
    examples/      example Termux launcher script
    LICENSE, NOTICE  Apache-2.0 license and upstream attribution
    .github/       CI workflow (make check, .deb build, releases)
    Makefile       install / uninstall / lint / check / pemu targets

## pemu: built-in emulator (experimental)

A small user-mode emulator that can stand in for `qemu-user` when running a rootfs of the *other* architecture. qemu stays the default; pemu is used only when requested.

| Host | Guest rootfs | Source | Notes |
| --- | --- | --- | --- |
| x86_64 | aarch64 | `src/pemu.c` | JIT + interpreter; integer ISA, scalar FP, small NEON subset; no threads |
| aarch64 | x86_64 | `src/pemu_x64.c` | JIT + interpreter; integer ISA, MMX, SSE2 to SSE4.2 (no AVX), x87 subset; threads |

    prx build                       # also builds $PRX_HOME/lib/pemu
    PRX_QEMU=pemu prx login debian

- The aarch64-host build has not been run on real aarch64 hardware or Android/Termux.
- Without the JIT (`PEMU_JIT=0`) it is a plain interpreter, 50-1000x slower than native.
- Not implemented: threads in `pemu.c`, AVX/AVX2/FMA/BMI/AES, most NEON/SVE, 32-bit guests.
- Not a security boundary; use `qemu-user` for anything serious.

## proot fallback

A static or Go binary bypasses the shim (no libc to preload, or raw syscalls), so `prx` runs it under [proot](https://github.com/termux/proot). Everything that process starts stays under proot's ptrace, which costs a lot on file-heavy or exec-heavy work.

With `proot-prx`, a proot build that accepts `--prx-escape`, a dynamically linked program started under proot is handed back to the shim and runs natively. Only static and Go programs stay traced. The escape is on when proot's `--help` offers `--prx-escape`, `proot --prx-escape-version` answers the contract prx expects (`1`), and `PRX_PROOT_ESCAPE` is not `0`. On a mismatch, or a proot with `--prx-escape` but no version answer, the escape stays off and prx warns once per login. `PRX_PROOT_ESCAPE=0` turns it off. Upstream and Termux proot keep the whole tree under ptrace.

## Reference desktop

Ubuntu 26.04 with KDE Plasma (KWin on Wayland), shown through the [Anland](https://github.com/lfdevs/anland-termux) display app, is the reference workload of prx-hybrid. The runtime is tested against it and it is maintained with each release. The setup lives in its own repository, [prx-ubuntu-termux](https://github.com/hajunlee213/prx-ubuntu-termux), with a one-command installer and the `puland` launcher.

## Desktop integration (optional)

If a prx-open daemon socket exists, `prx login` binds its directory into the guest at `/tmp/prx-open` and `/tmp/xdg/prx-open`, so guest programs can reach the host's open bridge. prx looks for the socket (a file named `socket`) in the first of these directories that has one:

1. `$PRX_OPEN_SOCK_DIR`
2. `$PREFIX/tmp/prx-open`
3. `$TMPDIR/prx-open`

The daemon and the guest `xdg-open` wrapper are in [contrib/prx-open](contrib/prx-open/README.md): a guest program that opens an http(s) URL gets it opened on the Android side (`termux-open-url` by default).

- `PRX_OPEN_AUTO=0` disables the binding.
- Set both variables in prx's own environment, not with `-e`: prx reads them before it starts the guest.
- A `-b` bind of the same guest path takes precedence over the automatic one.

## Known limits

- Not a security boundary: LD_PRELOAD + loader patching can be bypassed by static or raw-syscall binaries.
- glibc rootfs only (no musl). A rootfs of the other architecture needs `qemu-user` (or pemu); i386 needs `qemu-i386`.
- Guest PAM is `pam_permit` and `sudo` is `NOPASSWD`. Do not run untrusted code in it.
- With `--no-root-id`, `sudo` fails in processes on the proot fallback that have no shim (for example children of a dynamic Go program). An opt-in workaround is the sudo bridge in `contrib/sudo-bridge/`.
- Namespaces: reproduced on an Android 5.10 aarch64 kernel (issue #14). The kernel has no unprivileged user namespaces (`unshare(CLONE_NEWUSER)` → `EINVAL`) and no landlock (syscall 444 → `ENOSYS`); a non-root process cannot create `CLONE_NEWNS`, `PID`, `IPC`, `NET` or `UTS` namespaces (`EPERM`). So `bwrap` fails (`Creating new namespace failed: Operation not permitted`, or `kernel does not support user namespaces` with `--unshare-user`), and Antigravity's terminal sandbox fails with `fork/exec .../language_server: operation not permitted` (also reported in issue #2). Under the proot fallback, namespace syscalls may report success without any real isolation, so do not rely on them as a boundary. Check `PRX=1` in the guest and, when it is set, turn the nested sandbox off: use `--no-bwrap` for tools that take it, or `BypassSandbox: true` for Antigravity's terminal.
- Internal `PRX_*` variables (`PRX_PROOT_TMP`, `PRX_BIND`) can contain host path strings such as `/data/data/com.termux/files/usr/tmp`. The shim and proot need them for re-exec. The host directory itself is not reachable from the guest (`ENOENT`).
- No systemd and no logind: systemd cannot be PID 1 inside an Android app, so nothing starts the System D-Bus or system services. A desktop session can start the bus itself and activate polkit and PackageKit (gnome-software, `pkcon`) with the opt-in files in `contrib/system-bus/`.
- No RTKit and `RLIMIT_RTTIME` is 0: a program that makes a thread real-time is killed with `SIGKILL`. For PipeWire clients (desktop audio), turn the RT module off with the file in `contrib/pipewire/`.
- Loader patching depends on glibc machine code and may fail on some versions.
- With proot 5.4.0 on some newer kernels (seen on Linux 7.0), proot's seccomp acceleration makes the proot fallback exit with status 255 and no message. Pass `-e PROOT_NO_SECCOMP=1` to `prx login`; setting it in the host environment is not forwarded to proot.

## Changelog

### 1.1.0 (2026-12-15)

First release as prx-hybrid. Adds the proot-prx installer (`make install-proot-prx`), the `contrib/prx-open` and `contrib/pipewire` helpers, and the fixes below.

- **Added:** `prx login` exports `PRX=1` inside the guest (issue #14), so guest tools can detect a prx container and skip nested sandboxes; `-e PRX=0` overrides it.
- **Changed:** the default guest `PATH` starts with `$HOME/.local/bin` (issue #14), so non-login shells such as `bash -c` find user-installed tools; `-e PATH=...` overrides it.
- **Fixed:** `/proc/self/exe` (`PRX_SELF_EXE`) now resolves symlinks to the canonical guest path while preserving `argv[0]`, fixing resource lookups (such as Chromium/Electron `icudtl.dat`) for symlink-invoked programs (issue #3).
- **Fixed:** `libpath-<name>` cache (format `# prx-libpath-v2`, old caches rebuilt automatically) excludes non-ELF `.so` text stubs (such as Electron `resources/hidden-gpu-drivers`) and app-private Chromium/Electron bundle directories (`resources.pak`/`icudtl.dat`); `build_libpath` expands `$ORIGIN`/`${ORIGIN}` in `DT_RUNPATH`/`DT_RPATH`.
- **Added:** automatic Chromium/Electron/CEF compatibility in the shim (`PRX_CHROMIUM_COMPAT`, default `1`; `PRX_CHROMIUM_FLAGS`): detected main binaries automatically receive `--no-sandbox` and optional session flags without per-app wrappers or `.desktop` edits (issue #3).
- **Fixed:** shim `capget()` answers libcap-ng's version probe (`hdr.version` 0) like the kernel. `dbus-daemon --system` under fake root failed with "Failed to drop capabilities: Success".
- **Changed:** shim maps SO_PEERCRED to the peer's prx identity (fake root 0/0, `--no-root-id` virtual ids, host ids for non-prx peers), read from the peer's exec-time environment. One D-Bus bus now accepts fake-root, `--no-root-id` and `sudo` clients; before, a client whose mode differed from the bus was rejected.
- **Fixed:** shim guards `kill()`, `killpg()` and `syscall(SYS_kill)` (`src/shim/kill_guard.h`). A guest can no longer signal pid `-1` (every process of the uid, which took down Termux and Claude Code) or a process group that is neither its own nor led by a guest process; such calls fail with `EPERM` and are logged to stderr and `usr/tmp/prx-kill-guard.log`. `PRX_ALLOW_KILL_ALL=1` restores the old behaviour. Raw svc kill sites (static and Go programs) are not covered.
- **Fixed:** shim resends a message without a forged SCM_CREDENTIALS under `--no-root-id` too (it did so only under fake root). GDBus clients running as a service user (polkitd) could not reach the system bus.
- **Added:** `contrib/system-bus/`: System D-Bus, polkit and PackageKit in a guest desktop session (opt-in).
- **Added:** proot escape: with a proot that takes `--prx-escape` (`proot-prx`), dynamic programs started under the proot fallback run natively again; `PRX_PROOT_ESCAPE=0` disables it. `PRX_PROOT` auto-detection tries `proot-prx` before `proot`.
- **Added:** proot escape handshake: prx asks `proot --prx-escape-version` and turns the escape on only for contract `1`. A mismatch or a missing answer turns it off with a warning; a proot without `--prx-escape` (upstream or Termux proot) gets a "not proot-prx" warning. `PRX_PROOT_ESCAPE=0` skips the query and the warnings.
- **Added:** svcpatch: on aarch64, dynamic programs named in `PRX_RAWSYS` (preset `bun`, `uv`, `uvx`, `ruff`, `mise`, plus `rawsys.conf`) have their raw `svc #0` sites patched to traps that the shim handles in-process, instead of running under proot. Measured about 1.5–2.8× faster than proot. `PRX_SVCPATCH_DEBUG=1` prints diagnostics.
- **Added:** svcpatch detects raw path syscalls on aarch64: a dynamic non-Go program with a raw `svc #0` for a path syscall in its own code gets svcpatch without being listed. The scan result is cached per binary (cache format v2; old cache files are rescanned), including programs that need nothing. `PRX_SVCPATCH=list` restores list-only behaviour.
- **Changed:** the raw-syscall program lists were renamed and reduced. `PRX_SVCPATCH` as a list is now `PRX_RAWSYS`; `PRX_SVCPATCH` is an on/off switch (`0` sends `PRX_RAWSYS` programs to proot); `PRX_SVCPATCH_PRESET` is now `PRX_RAWSYS_PRESET`; `svcpatch.conf` is now `rawsys.conf`; `PRX_PROOT_FORCE` has no preset and no `proot-force.conf`; `PRX_PROOT_PRESET` is removed; the precedence is now `PRX_PROOT_SKIP` > `PRX_PROOT_FORCE` > `PRX_RAWSYS`. No compatibility aliases: the old names have no effect.

### 1.0.1

- **Added:** experimental emulator `pemu`; Debian and Termux `.deb` packaging with a CI workflow; a warning when `prx install` has no `--sha256`.
- **Safer:** writing into a rootfs no longer follows symlinks out of it; the patched loader is written atomically.
- **Fixed:** `--bind` path limits and validation; mistyped options are now errors; glibc < 2.33 rootfs; `sched_getaffinity` errors; URL installs with `#fragments`; library cache refresh; full reading of `/etc/passwd`, `/etc/group`, `/etc/hosts`; IPv6 nameservers in `PRX_DNS`.

## License

prx-hybrid is licensed under the Apache License 2.0, see [LICENSE](LICENSE). [NOTICE](NOTICE) gives the upstream attribution to prx (HilmiCode, Apache-2.0) and lists the changes from upstream.

proot-prx is a separate program, not part of this project. It is licensed under GPL-2.0-or-later (a fork of termux/proot) and lives in its own repository, [hajunlee213/proot-prx](https://github.com/hajunlee213/proot-prx). `make install-proot-prx` fetches and builds it on your machine. prx runs it only as a separate process (via `execve`) and never includes its source. This repository contains no GPL code.
