# sudo bridge (opt-in, prototype)

`sudo` inside a guest process on the proot route fails with
`sudo: /etc/sudo.conf is owned by uid 10279, should be 0` when prx runs the session with `--no-root-id`.
Such a process (for example a dynamic Go program that prx runs under full-trace proot, and its children)
has no LD_PRELOAD shim, so it cannot fake uid 0, and the setuid check of `/usr/bin/sudo` fails.
Processes on the shim route are not affected.

This bridge is a workaround for that case. The guest `sudo` wrapper detects proot, and runs the command
on the Termux host through `prx-sudo-daemon`, as fake root in a fresh `prx login` session. The
cwd, the stdio file descriptors, a subset of the environment, the exit status and SIGINT/SIGTERM/SIGHUP/SIGQUIT
are passed through. Outside proot the wrapper runs the real `/usr/bin/sudo` unchanged.

## Trust

The socket is `$PREFIX/tmp/prx-open/sudo.sock` (directory mode 0700, socket 0600). The daemon also checks
SO_PEERCRED and accepts only its own uid. Only processes of the same Android app uid can reach it, and
that uid can already run `prx login`, so the bridge grants nothing new. prx is not a security boundary
(see README "Known limits"). Do not run the daemon where another uid should not be able to reach the host.

## Files

| File | Where it goes | Role |
|---|---|---|
| `prx-sudo-daemon` | host, `~/.local/bin/` | Host daemon: `run`, `ensure`, `status`, `stop` |
| `sudo` | guest, `/usr/local/bin/sudo` | Wrapper: real sudo outside proot, bridge under proot |
| `prx-sudo-client` | guest, `/usr/local/lib/prx-sudo/` | Sends one command to the daemon and forwards signals |

## Install

Guest rootfs path below: `$ROOT` = `~/.local/share/prx/rootfs/debian`. Needs `/usr/bin/python3` in the guest.

```sh
chmod +x contrib/sudo-bridge/prx-sudo-daemon
cp contrib/sudo-bridge/prx-sudo-daemon ~/.local/bin/
install -m 0755 contrib/sudo-bridge/sudo "$ROOT/usr/local/bin/sudo"
install -d "$ROOT/usr/local/lib/prx-sudo"
install -m 0755 contrib/sudo-bridge/prx-sudo-client "$ROOT/usr/local/lib/prx-sudo/prx-sudo-client"
prx-sudo-daemon ensure          # start the host daemon; `prx-sudo-daemon status` / `stop` manage it
```

Check from a `--no-root-id` session that takes the proot route (for example
`prx login debian --no-root-id -e PRX_PROOT_FORCE=/usr/bin/bash -- /usr/bin/bash -c 'sudo -n id -u'`): it prints `0`.

The socket directory is `$PREFIX/tmp/prx-open`, which prx binds into the guest at `/tmp/prx-open` only when the
prx-open socket exists (`PRX_OPEN_AUTO`). So the bridge needs `prx-open-daemon` running, or an explicit
`-b $PREFIX/tmp/prx-open:/tmp/prx-open` in the `prx login` command. Without the bind the client reports
"host daemon not running", which is the same message as a stopped daemon.

## Environment

Host (`prx-sudo-daemon`):

- `SUDO_BRIDGE_DIR`: socket directory (default `$PREFIX/tmp/prx-open`).
- `SUDO_BRIDGE_PRX`: prx binary to run (default `~/.local/bin/prx`).
- `SUDO_BRIDGE_LOG`: log file (default `~/.cache/prx-sudo-daemon.log`, capped at 1 MiB).

Guest (`sudo` and `prx-sudo-client`):

- `SUDO_BRIDGE_SOCK`: socket path (default `/tmp/prx-open/sudo.sock`).
- `SUDO_BRIDGE_CLIENT`: client path used by the wrapper (default `/usr/local/lib/prx-sudo/prx-sudo-client`).
- `SUDO_BRIDGE_CONTAINER`: prx login name (default: `ID=` from `/etc/os-release`, else `debian`).

## Protocol

One connection per command, between `prx-sudo-client` and `prx-sudo-daemon`:

- client to daemon: a 4-byte big-endian length and a JSON body (`v`, `argv`, `cwd`, `env`, `container`, `keep_env`),
  sent in one message with SCM_RIGHTS carrying fds 0, 1 and 2. The body may be at most 1 MiB.
- client to daemon, while the command runs: lines `{"signal": N}` for N in SIGINT, SIGTERM, SIGHUP, SIGQUIT.
- daemon to client: exactly one JSON line, then the daemon closes the connection. It is `{"exit": code}`, with
  `code` = 128+signal when the command was killed by a signal. A request the daemon refuses or cannot start gives
  `{"exit": 1, "error": "..."}` in the same line. The `error` key is present only on these failures (bad request,
  `daemon busy`, `cannot start prx`). If the client went away first, the daemon sends nothing.

The client prints `error` to stderr and exits with `exit`.

The request must arrive within 10 seconds in total (not per read), so a slow client cannot hold a worker slot.

## Supported sudo syntax under proot

`sudo [-n] [-E] [-u root|0] [--] command [args...]`, `sudo -i` or `sudo -s` without a command (runs `bash -l`).
`-n` and `-E` may be combined (`-nE`, `-En`). Anything else (for example `-g`, `-u <other user>`, `-i`/`-s` with a
command) prints an error and exits 1.
`-n` is accepted and ignored: the bridge never asks for a password.

`-E` forwards the environment except names starting with `PRX_`, `LD_` or `PROOT_`, and never PATH or HOME.
Without `-E` only `TERM`, `LANG`, `LC_*`, `DEBIAN_FRONTEND`, `COLUMNS` and `LINES` are forwarded.

## Limits

- No job control through the bridge. The command gets no controlling terminal, so Ctrl-Z and `fg`/`bg` do not work.
  Ctrl-C reaches the command through SIGINT forwarding.
- The command runs in a new fake-root `prx login` session. It does not share the caller's process tree,
  shell state, or background jobs. Its PATH and HOME are the fake-root session's own.
- Only the four signals above are forwarded. Other signals end the client without reaching the command.
- When the command exits, its leftover background processes in the same process group are not killed.
  The daemon kills the group only when the client disconnects or the daemon stops.
- Interactive programs get the passed stdin/stdout/stderr, so terminal prompts can work, but this is untested.
  Prefer `-y` or `DEBIAN_FRONTEND=noninteractive` for `apt`.
- The wrapper is used only under proot. Shim-route processes keep using `/usr/bin/sudo`.
