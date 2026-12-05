# System D-Bus, polkit and PackageKit in a prx guest (opt-in)

A prx guest has no systemd and no logind, so nothing starts the System D-Bus, and services such as
polkit and PackageKit (used by gnome-software and `pkcon`) cannot be reached. These files let a desktop
session in the guest start the bus itself and activate those services. Tested on Debian 13 (dbus 1.16.2,
polkit 126, PackageKit 1.3.1, gnome-software 48.3) with the prx11 XFCE stack.

It needs a prx whose shim has these fixes: the capget version probe (`0bcd17f`), SO_PEERCRED mapped to the
peer's prx identity (`0ca7607`), and SCM_CREDENTIALS resent without forged ids under `--no-root-id`
(`7a09f23`).

## How it works

- The bus runs in the desktop session (`prx login --no-root-id`), as the host uid. The shim maps
  SO_PEERCRED to the peer's prx identity, read from its exec-time environment (`PRX_FAKEROOT`,
  `PRX_CRED`). So fake-root clients, `--no-root-id` clients and commands run with `sudo` can all use the
  one bus, and the bus sees uid 0 for root clients.
- The stock activation helper (`dbus-daemon-launch-helper`) must be a root-owned setuid binary. In the
  guest it is owned by the host uid and the bus refuses it. `prx-dbus-helper` replaces it: it reads
  `Exec=` and `User=` from the `.service` file and execs the service as that user through the shim's
  emulated `sudo`. polkitd changes its own uid after start, which the bus would not see, so the helper
  starts it as `polkitd`.
- polkit cannot tell that the user is in an active local session without logind. `49-prx.rules` allows
  every action for the desktop user and root.
- Processes started by the bus keep `PRX_SESSION`, so `prx` reaps them when the desktop login ends, and
  `prx11stop` finds them.

## Files

| File | Where it goes (guest) | Role |
|---|---|---|
| `system-local.conf` | `/etc/dbus-1/system-local.conf` | Sets `<servicehelper>` to `prx-dbus-helper` |
| `prx-dbus-helper` | `/usr/local/libexec/prx-dbus-helper` (mode 755) | Activation helper |
| `49-prx.rules` | `/etc/polkit-1/rules.d/49-prx.rules` | polkit rule; replace `USER` first |
| `session-start-snippet.sh` | into the guest script that starts the desktop | Starts the bus, sets `GSK_RENDERER=cairo` |

## Install

Copy the files into the guest rootfs (host path `~/.local/share/prx/rootfs/<name>/...`), set `USER` in
`49-prx.rules`, and add the snippet to the session start script before the desktop starts. Then start
the desktop and check:

```
prx login debian --no-root-id -- pkcon backend-details
tests/runtime-limits-e2e.sh        # R3 and R4 pass while the desktop runs
```

To undo, delete the three files and the snippet.

## Limits

- Not a security boundary. Any process of the same Android uid can set `PRX_FAKEROOT=1` in its
  environment and look like root to the bus.
- A process that changes its uid without exec keeps its exec-time identity on the bus.
- gnome-software downloads updates in the background by default. Applying many guest package updates at
  once can break guest apps (for example a new `libpci3` broke Chrome GPU once). Turn the download off with
  `gsettings set org.gnome.software download-updates false` and update on purpose.
- Features that need systemd, such as offline updates applied at reboot, are not expected to work
  (not tested).
