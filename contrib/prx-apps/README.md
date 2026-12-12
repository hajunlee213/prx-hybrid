# prx-apps (opt-in, contrib)

Run prx container GUI apps on the native Termux X11 / XFCE desktop, or on the native Wayland
compositor, with one shared session D-Bus per display mode and one unlocked keyring, and pin them
into the XFCE app drawer.

- **`prx-run`**: host runner. Starts a guest command through `prx login` with the same environment
  as `xfce-session-start`, and shares a persistent session D-Bus (with an unlocked `gnome-keyring`
  `Default_Keyring`) across the apps of each display mode.
- **`prx-apps`**: curses TUI and CLI. Browses the guest `.desktop` apps, launches them through
  `prx-run`, and pins or unpins them as XFCE app-drawer entries. Pure Python 3 stdlib.
- **`prx-apps-launch`** and **`prx-apps.svg`**: open the TUI in a light-background
  `xfce4-terminal` window. `install.sh` adds it as **PRX Apps** in the app drawer.

Nothing here is needed for prx itself. The scripts run on the host only and refuse to run inside a
container (`PRX_ROOTFS` or `PRX_SESSION` set).

## Defaults at a glance

| Setting | Default |
|---|---|
| Container (`--distro`, `PRX_APP_DISTRO`) | `ubuntu` |
| Display mode (`PRX_APP_DISPLAY`) | `auto`: Wayland when `$PREFIX/tmp/run/wayland-0` exists, otherwise X11 |
| GPU | on when `/dev/kgsl-3d0` exists; `--nogpu` or `PRX_NOGPU=1` for software rendering |
| Guest working directory (`--workdir`) | `/root` (or the entry's absolute `Path=`) |
| Guest `HOME` and XDG dirs | `/root`, `/root/.config`, `/root/.local/share`, `/root/.cache`, `/root/.local/state` |

## Install and uninstall

```sh
./contrib/prx-apps/install.sh                      # into ~/.local (bin/, share/), container ubuntu
./contrib/prx-apps/install.sh --prefix "$HOME/.local" --distro debian
./contrib/prx-apps/install.sh --no-desktop         # skip the app-drawer entry and icon
./contrib/prx-apps/install.sh --uninstall          # remove the installed files (keeps the config)
```

`install.sh` writes these files: `bin/prx-run`, `bin/prx-apps`, `bin/prx-apps-launch`,
`share/icons/prx-apps.svg`, and `share/applications/prx-apps.desktop`. It refreshes the desktop
database when `update-desktop-database` is present. On Termux (no `/usr/bin/env`) it patches the
shebangs of the installed copies to the real `bash` and `python3`. The repository sources are not
changed.

`--distro NAME` other than `ubuntu` appends `PRX_APP_DISTRO=NAME` to `~/.config/prx-apps.conf`, but
only if that file does not already set `PRX_APP_DISTRO`.

`--uninstall` removes only the five installed files and keeps the config. It does not create
anything. Pins and CLI shortcuts that prx-apps generated are not removed either: the script lists
the files that still carry `# Generated-By: prx-apps`, so you can run `prx-apps unpin` on them.

## prx-apps TUI

Run `prx-apps` in a terminal (or open **PRX Apps** from the drawer).

```
PRX Apps [ubuntu]  |  pinned: 2 / total: 41  |  apps (41 shown)
[PIN] Mousepad            (cli: mousepad-prx)
[   ] Claude              (cli: claude-prx)  [NoGPU]
...
ID: org.xfce.mousepad    Status: Pinned (GPU)
Exec: mousepad %U
CLI shortcut: mousepad-prx
Enter/o/r:Open  Space/p:Pin/Unpin  g:GPU  /:Search  a:All  f:Pinned  R:Reload  q:Quit
```

| Key | Action |
|---|---|
| `Enter` / `o` / `r` | Open the app (detached; it keeps running after the TUI closes). A launch that fails at once shows the reason in the status line |
| `Space` / `p` | Pin or unpin the app. `Terminal=true` apps cannot be pinned |
| `g` | Toggle GPU / NoGPU. On a pinned app this also regenerates its entry |
| `/` | Search by name, ID or slug (`Enter` applies, `Esc` cancels) |
| `a` | Show hidden and system entries |
| `f` | Show only pinned apps |
| `R` | Reload the guest app list |
| `j` / `k`, arrows, `PgUp` / `PgDn`, `Home` / `End` | Move |
| `q` | Quit |

The TUI needs a terminal. Without one it prints a hint and exits with status 2.

## CLI

```sh
prx-apps list [--all] [--pinned] [--distro NAME]
prx-apps pin <id-or-slug> [--nogpu] [--cli-name NAME] [--distro NAME]
prx-apps unpin <id-or-slug-or-cli> [--distro NAME]
prx-apps run <id-or-slug> [--nogpu] [--distro NAME] [-- ARGS...]
prx-apps sync [--distro NAME]
```

- `pin` creates a drawer entry `prx-app-<slug>.desktop` in `$XDG_DATA_HOME/applications` and copies
  the app icon to `$XDG_DATA_HOME/icons/prx-app-<slug>.<ext>`. It also creates a CLI shortcut
  `<slug>-prx` in `$PRX_APPS_BINDIR` (default `~/.local/bin`). Reverse-DNS IDs use their last
  component, so `com.anthropic.Claude` becomes `claude` and the shortcut `claude-prx`.
- `unpin` removes the generated drawer entry, the copied icon, and the CLI shortcut. It only looks at
  pins of the selected `--distro`.
- `sync` regenerates the entries of pinned apps from the current guest, keeping their GPU mode and
  CLI names. If an app's slug changed, the old entry and icon are removed.
- `run` starts an app through `prx-run`, detached. It waits briefly, and if the launch fails at once
  (for example `prx-run` is missing), it exits with status 1 and the reason.

### Multiple containers

A drawer entry is named after the app slug, so one app can be pinned from one container at a time.
Pinning the same app from a second container is refused with a message that names the distro that
owns the pin; run `prx-apps unpin <slug> --distro <owner>` first. The CLI shortcut follows the same
rule: an existing shortcut is reused only when it belongs to the same app and the same container.

### Launch details

- `Terminal=true` entries are not pinnable (`pin` and the TUI refuse them with a message).
- `TryExec=` is checked inside the guest rootfs (absolute paths through guest symlinks, relative
  names through the guest's PATH directories). An entry whose program is missing is not offered.
- `Path=` must be an absolute guest directory that exists. It is passed to `prx-run` as
  `--workdir`; otherwise the app starts in `/root`.
- Icons are looked up inside the guest rootfs only. Names with `..` are rejected, and a guest
  symlink that points to a host path is not followed.

Generated CLI shortcut (`~/.local/bin/mousepad-prx`):

```bash
#!/usr/bin/env bash
# Generated-By: prx-apps
# PRX-Source-Id: org.xfce.mousepad
# PRX-Distro: ubuntu
exec "<prefix>/bin/prx-run" --distro "ubuntu" -- mousepad "$@"
```

Manual files are never overwritten or deleted. Only files whose first lines carry
`# Generated-By: prx-apps` are touched. If `<slug>-prx` exists and was made by hand, `pin` uses
`<slug>-prx-app` instead. If that name is also taken, the CLI shortcut is skipped with a notice and
the drawer entry is still created. `--cli-name` with a taken name is an error. Writes replace
files through a temporary file, so a symlink at the target is replaced, never followed.

## Configuration

`prx-run` and `prx-apps` read `${PRX_APPS_CONF:-~/.config/prx-apps.conf}` when it exists. The file
holds plain `KEY=VALUE` lines. `prx-run` also sources it as shell, so keep it to assignments.
Environment variables override the file (this includes `PRX_NOGPU` and `PRX_KGSL_DEV`).

```sh
# ~/.config/prx-apps.conf
PRX_APP_DISTRO=ubuntu            # container (default: ubuntu)
PRX_APP_LANG=ko_KR.UTF-8         # guest LANG (default: ko_KR.UTF-8)
PRX_APP_LC_ALL=ko_KR.UTF-8       # guest LC_ALL (default: PRX_APP_LANG)
PRX_APP_DISPLAY=auto             # auto | x11 | wayland (default: auto)
PRX_HOME=$HOME/.local/share/prx  # prx data dir (default)
PRX_BIN=$HOME/.local/bin/prx     # prx binary (default: ~/.local/bin/prx, then PATH)
PRX_APP_EXTRA_BINDS=("/storage/emulated/0/Download:/root/Download")  # prx-run only
```

`prx-apps` expands `$VARS` and `~` in the path keys (`PRX_HOME`, `PRX_BIN`, `PRX_RUN_BIN`,
`PRX_APPS_BINDIR`), so `$HOME/...` works there too. The distro name must match `[A-Za-z0-9._-]+`.

`PRX_APP_EXTRA_BINDS` is a bash array (`prx-run` only). Each entry is `HOST:GUEST`, and it is bound
only when the host path exists. The config does not hard-code any device paths.

Other environment variables: `PRX_NOGPU=1` (same as `--nogpu`), `PRX_APP_DISPLAY`, `PRX_APPS_BINDIR`
(CLI shortcut directory), `PRX_RUN_BIN` (path of `prx-run` used by `prx-apps` and by generated
shortcuts), `PRX_VIRT_DRM` (set by `prx-run`, see below), and `XDG_DATA_HOME`.

## prx-run

```sh
prx-run [--distro NAME] [--nogpu] [--no-dbus] [--workdir DIR] [--x11 | --wayland] -- command [args...]
prx-run --dbus-ensure      # start the shared session D-Bus of the selected mode if needed
prx-run --dbus-status      # both modes; exit 0 if any is running, 1 if none is
prx-run --dbus-stop        # stop both modes' buses and remove their socket and pidfile
prx-run --help
```

- **Display mode**: `auto` (default) uses Wayland when the compositor socket
  `$PREFIX/tmp/run/wayland-0` exists (native Wayland, tnland/Anland KWin), otherwise X11 (Termux:X11
  or Xwayland). `--wayland` and `--x11` override it, and so does `PRX_APP_DISPLAY`. A `--wayland`
  without that socket falls back to X11 with a warning. An invalid `PRX_APP_DISPLAY` value is
  reported and treated as `auto`. The guest app wrappers read the mode from `CHROME_OZONE`,
  `CLAUDE_OZONE`, `ANTIGRAVITY_OZONE`, and `XDG_SESSION_TYPE`.
- **GPU mode** (default, when `/dev/kgsl-3d0` exists; `--nogpu`, `PRX_NOGPU=1`, or no kgsl device
  switches it off):
  - Wayland: Chromium-family apps use ANGLE GLES (`--use-angle=gles --ozone-platform=wayland`),
    with `PRX_VIRT_DRM=1` (a virtual DRM render node), linear dmabuf (`FD_MESA_DEBUG=noubwc,notile`),
    and Turnip on KGSL (`MESA_LOADER_DRIVER_OVERRIDE=kgsl`, `TURNIP_KMD=kgsl`, `FD_FORCE_KGSL=1`).
    Korean input goes through `zwp_text_input_v3` (`--enable-wayland-ime
    --wayland-text-input-version=3`).
  - X11: Vulkan through Freedreno (`GSK_RENDERER=vulkan`, `--use-angle=vulkan`), and the X11
    workarounds for Xwayland (software DRI3 transfer).
  - Software (`--nogpu`): `llvmpipe` and `GSK_RENDERER=cairo`.
- **Guest-only storage**: the guest environment is clean (`prx login` runs `env -i`). Neither host
  `HOME` nor host `~/.config` is bound. Each guest app uses `HOME=/root` and the XDG dirs under
  `/root`. The working directory is `/root` unless `--workdir DIR` is given.
- **Shared D-Bus per display mode**: each mode runs its own `dbus-daemon --nofork` inside a
  persistent `prx login`:
  - Wayland: `/tmp/xdg/prx-run-dbus-wayland.sock`, `.pid`, and `.lock` in the guest. The Wayland
    socket is bound at `/tmp/xdg/wayland-0`, with `WAYLAND_DISPLAY=wayland-0` and
    `XDG_SESSION_TYPE=wayland`.
  - X11: `/tmp/xdg/prx-run-dbus-x11.sock`, `.pid`, and `.lock`, with the X11 socket directory
    bound and `DISPLAY` and `XDG_SESSION_TYPE=x11`.

  Every app gets `DBUS_SESSION_BUS_ADDRESS` for its mode's bus, and `Secret.Service.Unlock` is called
  on `Default_Keyring` before the app starts. A failed unlock is ignored. A pidfile counts as a live
  bus only when `/proc/<pid>/comm` says `dbus-daemon`, so a reused pid is never trusted. A lock
  whose holder has died is reclaimed at once. If a bus cannot start (for example `dbus-daemon` is
  missing in the guest), `prx-run` prints a warning and launches the app without it.
- **Shared D-Bus lifecycle**: `prx-run --dbus-stop` ends the buses. `--dbus-status` and
  `--dbus-stop` cover both modes unless `--x11` or `--wayland` is given. The next app start brings
  up a new bus and unlocks the keyring again. A single bus left by an older prx-run is also stopped.
- **Helper daemons**: before each launch, `prx-open-daemon ensure` and `prx-sudo-daemon ensure` run
  best-effort, bounded by `timeout 2`. They are looked up next to `PRX_BIN`, then on `PATH`, then in
  `$HOME/.local/bin`. A failure never blocks the launch.

## Tests

```sh
bash tests/prx-apps-test.sh
```

The suite runs in a temporary `HOME`, a fake `PRX_HOME/rootfs/ubuntu` and a fake prefix. It never
touches your real home or a running prx. It checks syntax, the install and uninstall cycle
(including the leftover-pin warning), the `.desktop` scan rules (`[Desktop Entry]` only, locale names,
hidden and system entries, `/root/.local` precedence, `TryExec`), pin, unpin and sync, the generated
files and their sanitizing, manual-file protection, multi-container pin collisions, icon traversal,
`Path=`, the `prx-apps` container guard, `$HOME` expansion in the config, and the `prx-run` guard,
help, display modes, separate Wayland/X11 D-Bus buses, the PID-reuse check, lock reclaim, and the
guest environment.

## Known limits

- The `.desktop` scan follows the freedesktop precedence (`root/.local`, `usr/local`, `usr/share`).
  The heuristic that hides system entries is approximate. Use `a` or `list --all` to see what is hidden.
- Terminal-only entries (`Terminal=true`) are hidden by default and cannot be pinned, as are settings
  dialogs.
- `prx-run` is host-side only and is not a security boundary. See the main README "Known limits".
- `prx-apps` shows only the apps of the configured container. Pinned entries whose app disappears
  from the guest stay in place until you unpin them.
- A launch is only checked for failure during the first 0.2 seconds. Later errors of the app are
  not reported.
