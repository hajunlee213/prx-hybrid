# kill_guard: what it blocks, and where it stops

Scope: `src/shim/kill_guard.h`, `src/shim/syscall.h`, `src/shim/svcpatch.h`, `src/shim/sysnum.h`, and the
login path in `prx`. Tests: `tests/smoke.sh` (section "kill_guard").

## What is blocked

A guest process may signal only processes and groups it owns. The rules use `pid` as the first argument of
`kill()`; `killpg(g, s)` is `kill(-g, s)`.

| call | rule | result |
|---|---|---|
| `kill(-1, sig)` | always blocked, signal 0 included | EPERM |
| `kill(0, sig)` | allowed (the caller's own group) | |
| `kill(pid, 0)` | allowed (liveness probe) | |
| `kill(pid, sig)`, `pid > 0` | allowed for the caller itself, for a process in the caller's process group (static and Go children of the guest job), and for a process whose `/proc/<pid>/environ` has `PRX_ROOTFS=` or `PRX_SESSION=`. A pid that does not exist passes, so the kernel answers ESRCH. Anything else is blocked. | EPERM |
| `kill(pid, sig)`, `pid < -1`; `killpg(g, sig)` | group `-pid` is allowed when it is the caller's group, or when its leader has `PRX_ROOTFS`/`PRX_SESSION`. An unreadable leader is blocked. | EPERM |
| `tgkill(tgid, tid, sig)`, `tkill(tid, sig)` | judged as `kill(tgid, sig)` / `kill(tid, sig)`; an id `<= 0` is passed to the kernel (EINVAL) | EPERM |
| `sigqueue(pid, sig, v)` | judged as `kill(pid, sig)` | EPERM |
| raw `svc #0` kill, tgkill, tkill (aarch64, see below) | routed through `syscall()`, so the same rules apply | EPERM |

`PRX_ALLOW_KILL_ALL=1` turns all of this off. Every block writes one line to stderr and appends it to
`/data/data/com.termux/files/usr/tmp/prx-kill-guard.log` (a fixed Termux path, written with raw syscalls).

Known limit of the `pid > 0` rule: a host process in the caller's process group is allowed. This is why the login
path below gives non-interactive guests their own group.

## prx login: process group isolation

`prx login` decides whether the guest gets its own session:

- Isolated when stdin, stdout and stderr are all not terminals, the `prx` shell is not a process group leader, and
  `setsid` is installed. The launch is then `setsid env -i ... ld.so ...`. `setsid` execs in place (same pid, so the
  exit status and the stdin pipe are unchanged), and the guest leads its own session and process group.
- Interactive (a terminal on any of stdin/stdout/stderr) or group-leader launches are unchanged: the guest keeps the
  controlling terminal, so SIGINT, SIGTSTP, SIGWINCH and `/dev/tty` work as before.

Checking stdout and stderr as well as stdin is stricter than `-t 0` alone: `prx login x -- cmd < file` run from a terminal
keeps its terminal. Checked by hand (probe guest, temp PRX_HOME): a piped login gets `pgid = sid = its own pid`
where the old launch shared the caller's group; `echo hi | prx login ... -- probe` delivers stdin and returns the
guest's exit status; with a pty on stdin or stdout the guest shares the login's session.

## Coverage boundary

- libc hooks (`kill`, `killpg`, `tgkill`, `sigqueue`, `syscall`) apply to dynamically linked guest programs that
  call libc through the preloaded shim. `pthread_kill` and `raise` reach `tgkill` inside libc, so they are not hooked;
  both only ever signal the caller's own threads in practice.
- Static binaries and Go programs issue raw `svc` (or `syscall` package calls) that `LD_PRELOAD` cannot see. They are
  not covered unless `svcpatch.h` patches them (below).
- `svcpatch.h` (aarch64 only, native guests only) replaces `svc #0` sites of a dynamic program with `brk #0x5052`
  and emulates the call. Sites in `svc_in_set` are kill, tgkill, tkill, the path calls, and sigaction/sigprocmask.
  Kill-family calls are routed through `syscall()` and so through `kill_guard`. Coverage:
  - `PRX_RAWSYS=<name>` (listed programs, and the built-in preset): all their patched sites, kill included.
  - Automatic mode (default): a dynamic, non-Go program is patched only when its text has a raw **path** syscall.
    A program whose raw svc calls are only kill/tgkill/tkill is not patched, so its raw kill bypasses the guard.
    Tested: a freestanding program with one raw `svc` kill reaches the victim in auto mode, and is blocked when listed.
- Under QEMU or `pemu` (emulated guests) raw syscalls are executed by the emulator and are not svc-patched.
- A seccomp-bpf filter could block `kill(-1)` (a 32-bit compare of the pid argument) and needs
  `PR_SET_NO_NEW_PRIVS`. It cannot do the `pid > 0` rules: BPF cannot read `/proc/<pid>/environ` or call `getpgid`,
  so those rules need the user-space hooks above.

## sysnum.h cross-check

`N_*` numbers in `src/shim/sysnum.h` were compared with the Linux kernel tables (torvalds/linux master:
`arch/x86/entry/syscalls/syscall_64.tbl` for x86_64 (`common` and `64` entries), `syscall_32.tbl` for i386, and
`include/uapi/asm-generic/unistd.h` for aarch64, including `__NR3264_*` aliases). Name aliases: i386
`newfstatat`→`fstatat64`, `fstat`→`fstat64`, `getuid/getgid/geteuid/getegid`→`*32`.

| arch | N_ numbers (incl. 3 common) | checked | mismatches |
|---|---|---|---|
| aarch64 | 70 | 70 | 0 |
| x86_64 | 79 | 79 | 0 |
| i386 | 83 | 83 | 0 |

Before this change the counts were 69, 77 and 81 (also 0 mismatches). The added numbers are `N_tkill` and `N_tgkill` for
each arch (aarch64 130/131, x86_64 200/234, i386 238/270); the aarch64 `N_tgkill` moved up next to `N_kill`.
The Termux (bionic) headers have no x86 tables, so the check was run against the kernel tree, not the device headers.

## Tests

`tests/smoke.sh` runs the host-side rules (glibc hosts only, the same gate as `shim_unit`): `kill(-1)`, `kill(0)`, `kill(self)`,
signal 0, another session's process (refused for signal, allowed for signal 0), a dead pid, `killpg` of another
session, the `tgkill`/`sigqueue`/raw `kill`/`tgkill`/`tkill` hooks, and `PRX_ALLOW_KILL_ALL`. With
`PRX_TEST_GLIBC_ROOTFS` (aarch64 guest) it runs the same checks as bash builtins in a glibc guest, plus a
non-interactive login: the guest leads its own session and process group, stdin reaches it, and exit status 7 is kept.
