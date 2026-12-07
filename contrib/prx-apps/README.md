# prx-apps (opt-in, contrib)

Run prx container GUI apps on the native Termux X11 / XFCE desktop, with one shared session
D-Bus and one unlocked keyring, and pin them into the XFCE app drawer.

- **`prx-run`**: host runner. Starts a guest command through `prx login` with the same environment
  as `xfce-session-start`, and shares a persistent session D-Bus (with an unlocked `gnome-keyring`
  `Default_Keyring`) across all apps.
- **`prx-apps`**: curses TUI and CLI. Browses the guest `.desktop` apps, launches them through
  `prx-run`, and pins or unpins them as XFCE app-drawer entries. Pure Python 3 stdlib.
- **`prx-apps-launch`** and **`prx-apps.svg`**: open the TUI in a light-background
  `xfce4-terminal` window. `install.sh` adds it as **PRX Apps** in the app drawer.

Nothing here is needed for prx itself. The scripts run on the host only and refuse to run inside a
container (`PRX_ROOTFS` or `PRX_SESSION` set).

## Install and uninstall

```sh
./contrib/prx-apps/install.sh                      # into ~/.local (bin/, share/)
./contrib/prx-apps/install.sh --prefix "$HOME/.local" --distro debian
./contrib/prx-apps/install.sh --no-desktop         # skip the app-drawer entry and icon
./contrib/prx-apps/install.sh --uninstall          # remove the installed files (keeps the config)
```

`install.sh` writes these files: `bin/prx-run`, `bin/prx-apps`, `bin/prx-apps-launch`,
`share/icons/prx-apps.svg`, and `share/applications/prx-apps.desktop`. It refreshes the desktop
database when `update-desktop-database` is present. On Termux (no `/usr/bin/env`) it patches the
shebangs of the installed copies to the real `bash` and `python3`. The repository sources are not
changed.

`--distro NAME` other than `debian` appends `PRX_APP_DISTRO=NAME` to `~/.config/prx-apps.conf`, but
only if that file does not already set `PRX_APP_DISTRO`.

## prx-apps TUI

Run `prx-apps` in a terminal (or open **PRX Apps** from the drawer).

```
PRX Apps [debian]  |  pinned: 2 / total: 41  |  apps (41 shown)
[PIN] Mousepad            (cli: mousepad-prx)
[   ] Claude              (cli: claude-prx)  [NoGPU]
...
ID: org.xfce.mousepad    Status: Pinned (GPU)
Exec: mousepad %U
CLI shortcut: mousepad-prx
Enter/o:Open  Space/p:Pin/Unpin  g:GPU  /:Search  a:All  f:Pinned  R:Reload  q:Quit
```

| Key | Action |
|---|---|
| `Enter` / `o` | Open the app (detached; it keeps running after the TUI closes) |
| `Space` / `p` | Pin or unpin the app |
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
- `unpin` removes the generated drawer entry, the copied icon, and the CLI shortcut.
- `sync` regenerates the entries of pinned apps from the current guest, keeping their GPU mode and
  CLI names.
- `run` starts an app through `prx-run`, detached.

Manual files are never overwritten or deleted. Only files whose first lines carry
`# Generated-By: prx-apps` are touched. If `<slug>-prx` exists and was made by hand, `pin` uses
`<slug>-prx-app` instead. If that name is also taken, the CLI shortcut is skipped with a notice and
the drawer entry is still created. `--cli-name` with a taken name is an error.

Generated CLI shortcut (`~/.local/bin/mousepad-prx`):

```bash
#!/usr/bin/env bash
# Generated-By: prx-apps
# PRX-Source-Id: org.xfce.mousepad
exec "<prefix>/bin/prx-run" --distro "debian" -- mousepad "$@"
```

## Configuration

`prx-run` and `prx-apps` read `${PRX_APPS_CONF:-~/.config/prx-apps.conf}` when it exists. The file
holds plain `KEY=VALUE` lines. `prx-run` also sources it as shell, so keep it to assignments.
Environment variables override the file.

```sh
# ~/.config/prx-apps.conf
PRX_APP_DISTRO=debian            # container (default: debian)
PRX_APP_LANG=ko_KR.UTF-8         # guest LANG (default: ko_KR.UTF-8)
PRX_APP_LC_ALL=ko_KR.UTF-8       # guest LC_ALL (default: PRX_APP_LANG)
PRX_HOME=$HOME/.local/share/prx  # prx data dir (default)
PRX_BIN=$HOME/.local/bin/prx     # prx binary (default: ~/.local/bin/prx, then PATH)
PRX_APP_EXTRA_BINDS=("/storage/emulated/0/Download:/root/Download")  # prx-run only
```

`PRX_APP_EXTRA_BINDS` is a bash array (`prx-run` only). Each entry is `HOST:GUEST`, and it is bound
only when the host path exists. The config does not hard-code any device paths.

Other environment variables: `PRX_NOGPU=1` (same as `--nogpu`), `PRX_APPS_BINDIR` (CLI shortcut
directory), `PRX_RUN_BIN` (path of `prx-run` used by `prx-apps` and by generated shortcuts), and
`XDG_DATA_HOME`.

## prx-run

```sh
prx-run [--distro NAME] [--nogpu] [--no-dbus] -- command [args...]
prx-run --dbus-ensure      # start the shared session D-Bus if needed
prx-run --dbus-status      # exit 0 if running, 1 if stopped
prx-run --dbus-stop        # stop it and remove its socket and pidfile
prx-run --help
```

- **GPU mode** (default, when `/dev/kgsl-3d0` exists): Vulkan through Freedreno, with GTK
  `GSK_RENDERER=vulkan` and the Chromium ANGLE/Vulkan flags. `--nogpu` (or `PRX_NOGPU=1`, or no
  kgsl device) switches to software rendering (`llvmpipe`, `GSK_RENDERER=cairo`).
- **Shared D-Bus**: one `dbus-daemon --nofork` runs inside a persistent `prx login` at
  `/tmp/xdg/prx-run-dbus.sock` in the guest. Every app gets `DBUS_SESSION_BUS_ADDRESS` for it, and
  `Secret.Service.Unlock` is called on `Default_Keyring` before the app starts. The failure of
  the unlock is ignored. If the bus cannot start (for example, `dbus-daemon` is missing in the
  guest), `prx-run` launches the app without it.
- **Shared D-Bus lifecycle**: `prx-run --dbus-stop` ends the bus. The next app start brings up a
  new one and unlocks the keyring again.

## Tests

```sh
bash tests/prx-apps-test.sh
```

The suite runs in a temporary `HOME`, a fake `PRX_HOME/rootfs/debian` and a fake prefix. It never
touches your real home or a running prx. It checks syntax, the install and uninstall cycle, the
`.desktop` scan rules (`[Desktop Entry]` only, locale names, hidden and system entries, `/root/.local`
precedence), pin, unpin and sync, the generated files, manual-file protection, and the `prx-run`
guard and help.

## Known limits

- The `.desktop` scan follows the freedesktop precedence (`root/.local`, `usr/local`, `usr/share`).
  The heuristic that hides system entries is approximate. Use `a` or `list --all` to see what is hidden.
- Terminal-only entries (`Terminal=true`) are hidden by default, as are settings dialogs.
- `prx-run` is host-side only and is not a security boundary. See the main README "Known limits".
- `prx-apps` shows only the apps of the configured container. Pinned entries whose app disappears
  from the guest stay in place until you unpin them.
