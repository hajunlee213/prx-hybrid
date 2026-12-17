# System D-Bus, polkit and PackageKit in a prx guest (opt-in)

A prx guest has no systemd and no logind, so nothing starts the System D-Bus, and services such as
polkit and PackageKit (used by gnome-software and `pkcon`) cannot be reached. These files let a desktop
session in the guest start the bus itself and activate those services. Tested on Debian 13 (dbus 1.16.2,
polkit 126, PackageKit 1.3.1, gnome-software 48.3) with the prx11 XFCE stack, and on Ubuntu 26.04
(`ubuntu` rootfs, dbus 1.16.2, polkit 126, KF6 KCM/PowerDevil helpers) with the `puland` Plasma stack
(issue #6).

It needs a prx whose shim has these fixes: the capget version probe (`008dece`), SO_PEERCRED mapped to the
peer's prx identity (`c14444e`), and SCM_CREDENTIALS resent without forged ids under `--no-root-id`
(`e02eeba`).

## How it works

- The bus runs in the desktop session (`prx login --no-root-id`), as the host uid. The shim maps
  SO_PEERCRED to the peer's prx identity, read from its exec-time environment (`PRX_FAKEROOT`,
  `PRX_CRED`). So fake-root clients, `--no-root-id` clients and commands run with `sudo` can all use the
  one bus, and the bus sees uid 0 for root clients.
- The stock activation helper (`dbus-daemon-launch-helper`) must be a root-owned setuid binary. In the
  guest it is owned by the host uid and the bus refuses it (`org.freedesktop.DBus.Error.Spawn.PermissionsInvalid`,
  "The permission of the setuid helper is not correct"). `prx-dbus-helper` replaces it: it reads
  `Exec=` and `User=` from the `.service` file and execs the service as that user through the shim's
  emulated `sudo`. polkitd changes its own uid after start, which the bus would not see, so the helper
  starts it as `polkitd` (`/usr/lib/polkit-1/polkitd` and `/usr/libexec/polkitd` are both recognised).
  `/etc/sudoers` has `env_reset`, which drops the `DBUS_STARTER_*` variables the bus sets for the helper,
  so the helper passes them on through `env`. It also sets `DBUS_SYSTEM_BUS_ADDRESS` to the bus that
  started the service, so libdbus/Qt clients in the service stay on that bus.
- `prx-timedate1` is a small `org.freedesktop.timedate1` in Python 3 standard library (no `python3-dbus`
  needed). It speaks the D-Bus wire protocol itself. It is read-only: `Timezone` comes from `/etc/timezone`
  (or the `/etc/localtime` link), `TimeUSec` is the guest clock, and `SetTime`, `SetTimezone`,
  `SetLocalRTC`, `SetNTP` and `Properties.Set` return `AccessDenied` ("Managed by host Android / puland").
  Without systemd there is no timedate1 to start, so the stub's `.service` file is in
  `/usr/local/share/dbus-1/system-services`, which is searched before `/usr/share` (the stock file there
  has `Exec=/bin/false`). It exits after 60 s without method calls, and the bus starts it again on demand.
  Its policy is `org.freedesktop.timedate1.conf` in `/etc/dbus-1/system.d`: without systemd nothing else
  allows the name or method calls.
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
| `prx-timedate1` | `/usr/local/libexec/prx-timedate1` (mode 755) | Read-only `org.freedesktop.timedate1` stub (Python 3, stdlib) |
| `org.freedesktop.timedate1.service` | `/usr/local/share/dbus-1/system-services/` (mode 644) | Activation file for the stub (`User=root`, `Exec=` the stub) |
| `org.freedesktop.timedate1.conf` | `/etc/dbus-1/system.d/org.freedesktop.timedate1.conf` | Bus policy that lets clients call the stub |
| `test-isolated-bus.sh` | not installed; run it in the guest | Isolated check (private bus under `mktemp -d`) |
| `session-start-snippet.sh` | `/usr/local/libexec/prx-system-bus-start` (mode 755), run before the desktop starts; or paste it into the session script | Starts the System D-Bus if it does not answer |

## Install

Copy the files into the guest rootfs (host path `~/.local/share/prx/rootfs/<name>/...`), set `USER` in
`49-prx.rules`, and add the snippet to the session start script before the desktop starts. Then start
the desktop and check:

```
prx login debian --no-root-id -- pkcon backend-details
tests/runtime-limits-e2e.sh        # R3 and R4 pass while the desktop runs
```

For the Ubuntu rootfs (`ubuntu`, desktop from `puland`), the user name is the Termux user, such as `u0_a123` (`id -un` in
`prx login ubuntu --no-root-id`). Install the six guest files (`system-local.conf`, `prx-dbus-helper`,
`49-prx.rules`, `prx-timedate1`, `org.freedesktop.timedate1.service`, `org.freedesktop.timedate1.conf`) to
the paths above. Back up any file that already exists first. A running system bus keeps the config it
loaded at start, so the new `system-local.conf` applies when the bus next starts (the next `puland` start
after `puland --stop`). A changed helper or stub file applies at the next activation.

Check the stub and the activation without touching the running bus, in a private bus under `mktemp -d`:

```
prx login ubuntu --no-root-id -- sh -c "$(cat contrib/system-bus/test-isolated-bus.sh)"
```

The script starts a private `dbus-daemon` with the stock helper as a control, and checks timedate1 (introspect,
properties, `SetNTP` → AccessDenied, `ListTimezones`), `org.freedesktop.PolicyKit1`,
`org.kde.kcontrol.kcmkwallet5` and `org.kde.powerdevil.chargethresholdhelper` (`StartServiceByName`
and no `PermissionsInvalid`). It stops only its own processes and removes its directory.

To undo, delete the six guest files and the snippet.

## Limits

- Not a security boundary. Any process of the same Android uid can set `PRX_FAKEROOT=1` in its
  environment and look like root to the bus.
- A process that changes its uid without exec keeps its exec-time identity on the bus.
- gnome-software downloads updates in the background by default. Applying many guest package updates at
  once can break guest apps (for example a new `libpci3` broke Chrome GPU once). Turn the download off with
  `gsettings set org.gnome.software download-updates false` and update on purpose.
- Features that need systemd, such as offline updates applied at reboot, are not expected to work
  (not tested).
- timedate1 cannot set the clock or the timezone, and reports no NTP. KDE's clock settings show the
  values but cannot apply changes. Time and timezone come from the host Android side.
