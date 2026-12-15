# prx-open bridge (opt-in)

Lets a program in a prx guest open an http(s) URL on the Android host.
The guest client sends the URL over a Unix socket to a host daemon. The daemon opens it with a host opener.

Under proot-prx, `/usr/local/bin/xdg-open` (the wrapper) uses the bridge. This matters because
`/usr/bin/xdg-open` in the guest starts kde-open, which hangs under ptrace.

## Files

| File | Where it goes | Role |
|---|---|---|
| `prx-open-daemon` | host, `$PREFIX/bin/` or `~/.local/bin/` | Host daemon: `run`, `ensure`, `status`, `stop` |
| `prx-open-client.c` | guest, built to `/usr/local/bin/prx-open-client` | Sends one URL to the daemon |
| `xdg-open` | guest, `/usr/local/bin/xdg-open` | Wrapper: bridge under proot, real `xdg-open` otherwise |

## Security model

- The socket directory is `$PREFIX/tmp/prx-open`. The daemon creates it with mode 0700 and sets 0700 on each start.
- The socket is bound with umask 0177 and then set to mode 0600.
- Each connection is checked with SO_PEERCRED. The peer uid must equal the daemon's uid. Other peers get `ERR unauthorized`.
- At most 32 clients are served at once. Each connection has a 2 second deadline. A request line may be up to 16448 bytes.
- A URL must start with `http://` or `https://`. It must not contain control characters, spaces, DEL, or Unicode Cc, Cf, Zl or Zp characters. It must not start with `-`. It needs a host, and a port (if given) from 1 to 65535. The daemon accepts up to 16384 bytes.
- The log is `~/.cache/prx-open-daemon.log`, mode 0600. For http(s) URLs it records only scheme, host and port. Query, fragment and user info are dropped.
- This is not a security boundary. Any process with the same Android app uid can connect to the socket.

## How the URL is opened

The daemon starts an opener process for each URL. The opener is chosen in this order:

1. `PRX_OPEN_CMD`, if it is set and not empty. It is split with shell-style quoting (`shlex`). If a token contains `%s`, every `%s` is replaced by the URL. Otherwise the URL is appended as the last argument.
2. `termux-open-url URL` from Termux, if it is in `PATH`. It opens the Android default browser.
3. If neither exists, the daemon logs `ERROR spawn failed ... no opener: set PRX_OPEN_CMD or install termux-open-url` and replies `ERR spawn_failed`.

The opener runs in a new session with stdin, stdout and stderr set to /dev/null. Its environment is filtered:

- Dropped: `LD_PRELOAD`, `LD_LIBRARY_PATH`, `CHROME_DATA_DIR`, `CHROME_PROFILE`, `CHROME_WM_CLASS`, and every `PRX_*` variable except `PRX_NOGPU`.
- `DISPLAY` is set to `:0` if it is empty or unset. `~/.local/bin` is added to the front of `PATH` if it is missing.

To open URLs in a browser that runs inside prx instead, set for example `PRX_OPEN_CMD="chrome-prx --"`. The daemon then runs `chrome-prx -- URL`.

`am` is used in one case only. When `ensure` runs outside the Termux app cgroup, it asks Termux (RunCommandService, which needs `allow-external-apps`) to start the daemon. The daemon then stays in Termux's cgroup.

## Protocol

The client connects, sends `OPEN <url>\n`, and reads one reply line. The daemon closes the connection after the reply.

- `OK`: the opener process was started. It does not mean the page loaded.
- `ERR invalid_url`, `ERR bad_request`, `ERR spawn_failed`, `ERR busy`, `ERR unauthorized`.
- `PING` gets `PONG`. `ensure` and `status` use this.

Client exit codes:

- 0: `OK`.
- 2: invalid URL, or `ERR invalid_url`. Do not fall back.
- 3: socket missing, I/O error, or timeout (the client allows 3 seconds in total). May fall back.
- 4: any other `ERR` reply (`spawn_failed`, `busy`, `unauthorized`, `bad_request`). Do not fall back.

## Install

Host (Termux). The daemon has a Termux shebang. Other hosts need Python 3.10 or newer, and run it as `python3 prx-open-daemon ...`:

```sh
chmod +x contrib/prx-open/prx-open-daemon
cp contrib/prx-open/prx-open-daemon ~/.local/bin/
prx-open-daemon ensure          # start it; `status` and `stop` manage it
```

Guest. `$ROOT` is the guest rootfs path, for example `~/.local/share/prx/rootfs/<name>`:

```sh
install -m 0755 contrib/prx-open/xdg-open "$ROOT/usr/local/bin/xdg-open"
install -m 0644 contrib/prx-open/prx-open-client.c "$ROOT/tmp/prx-open-client.c"
# Build inside the guest:
prx login <name> -- cc -O2 -nostartfiles -o /usr/local/bin/prx-open-client /tmp/prx-open-client.c
```

`-nostartfiles` is needed because the source defines its own `_start`. The binary is still
dynamically linked against glibc (`libc.so.6`). The source has no libc headers. It declares
the few functions it uses.

prx binds `$PREFIX/tmp/prx-open` into the guest at `/tmp/prx-open` when the socket exists
(`PRX_OPEN_AUTO`, default 1). So start the daemon before `prx login`. Set `PRX_OPEN_AUTO=0` to turn the bind off.

## Commands

`prx-open-daemon` supports:

- `run`: serve in the foreground. If another daemon holds `daemon.lock`, it exits 0 at once.
- `ensure`: exit 0 if the daemon answers `PING`. Otherwise start it and wait up to 2 seconds. When the caller is outside the Termux app cgroup, it hands the start to a helper and exits 0 at once.
- `status`: print `running` (exit 0) or `stopped` (exit 1).
- `stop`: send SIGTERM to the PID in `daemon.lock`, but only if that process's command line names `prx-open-daemon`. Prints `stopped`.

`ensure-bg` is internal. `ensure` uses it. With no argument the daemon runs `run`. Any unknown argument prints usage and exits 2.

## Environment

Host (daemon):

- `PREFIX`: default `/data/data/com.termux/files/usr`.
- `PRX_OPEN_SOCK_DIR`: socket directory. Default `$PREFIX/tmp/prx-open`. `prx login` checks this directory first.
- `PRX_OPEN_LOG`: log file. Default `~/.cache/prx-open-daemon.log`. The log is truncated when it passes 1 MiB.
- `PRX_OPEN_CMD`: opener command (see above).

Guest (client):

- `PRX_OPEN_SOCKET`: socket path. When set, only this path is tried.
- Without it, the client tries `/tmp/prx-open/socket`, then `$XDG_RUNTIME_DIR/prx-open/socket`.

Wrapper: no variables. It needs `/tmp/prx-open/socket` and an executable `/usr/local/bin/prx-open-client`. It treats the session as proot when `PROOT_TMP_DIR` is set, or when the tracer's process name starts with `proot`. Under proot it passes only a single http(s) URL to the client. Any other call goes to `/usr/bin/xdg-open` unchanged.

## Limits

- The client checks more than the prefix: it rejects a backslash in the authority, a leading `-` in the host, C1 control characters (U+0080 to U+009F), and an empty host or port. It accepts `[IPv6]` hosts. It does not check that the host resolves.
- Under proot, a bridge failure makes the wrapper exit 1. It does not fall back to `/usr/bin/xdg-open`.
- Browser processes are not stopped when the daemon stops.
- The daemon is written for Termux. Its default paths assume `$PREFIX` is the Termux prefix.
