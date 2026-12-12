# kill_guard: what it blocks, and where it stops

Scope: `src/shim/kill_guard.h`, `src/shim/syscall.h`, `src/shim/svcpatch.h`, `src/shim/sysnum.h`, `src/shim/init.h` (the
resolution of the libc entry points), and the login path in `prx`. Tests: `tests/smoke.sh` (section "kill_guard").

## What is blocked

A guest process may signal only processes and groups it owns. The rules use `pid` as the first argument of
`kill()`; `killpg(g, s)` is `kill(-g, s)`.

| call | rule | result |
|---|---|---|
| `kill(-1, sig)` | always blocked, signal 0 included | EPERM |
| `kill(0, sig)` | allowed (the caller's own group) | |
| `kill(pid, 0)` | allowed (liveness probe) | |
| `kill(pid, sig)`, `pid > 0` | allowed for the caller itself, for a process in the caller's process group (static and Go children of the guest job), for a process whose `/proc/<pid>/environ` has `PRX_ROOTFS=` or `PRX_SESSION=`, and for a zombie (see below). A pid that does not exist passes, so the kernel answers ESRCH. Anything else is blocked. | EPERM |
| `kill(pid, sig)`, `pid < -1`; `killpg(g, sig)` | group `-pid` is allowed when it is the caller's group, or when its leader has `PRX_ROOTFS`/`PRX_SESSION`. An unreadable leader is blocked. | EPERM |
| `tgkill(tgid, tid, sig)`, `tkill(tid, sig)` | judged as `kill(tgid, sig)` / `kill(tid, sig)`; an id `<= 0` is passed to the kernel (EINVAL) | EPERM |
| `sigqueue(pid, sig, v)` | judged as `kill(pid, sig)` | EPERM |
| `rt_sigqueueinfo(pid, sig, info)` (syscall / svc) | judged as `kill(pid, sig)` | EPERM |
| `rt_tgsigqueueinfo(tgid, tid, sig, info)` (syscall / svc) | judged as `tgkill(tgid, tid, sig)` | EPERM |
| `pidfd_send_signal(fd, sig, info, flags)` | judged as `kill(pid, sig)`, where `pid` is the process `fd` refers to (see below). An `fd` whose pid cannot be read is blocked, signal 0 included. | EPERM |
| raw `svc #0` kill, tgkill, tkill, rt_sigqueueinfo, rt_tgsigqueueinfo, pidfd_send_signal (aarch64, see below) | routed through `syscall()`, so the same rules apply | EPERM |

`PRX_ALLOW_KILL_ALL=1` turns all of this off. A block writes one line to stderr and appends it to
`/data/data/com.termux/files/usr/tmp/prx-kill-guard.log` (a fixed Termux path, written with raw syscalls).

Log limits: a process writes at most 32 block lines (`KG_LOG_MAX`); the 32nd is followed by one note that further blocks
are not logged. Blocks are still refused, only the log is capped. A line names the caller's `comm` and the basename of
`argv[0]`, and nothing else: the other arguments can carry tokens.

### pidfd_send_signal

The pid is read from `/proc/self/fdinfo/<fd>` (the `Pid:` line, in the caller's pid namespace). The fd is judged by
that process, so the rules above apply to it. Two notes:

- An `fd` whose `Pid:` line is missing, unreadable, or 0 (a process that is gone) is blocked with EPERM, signal 0
  included. The kernel would answer ESRCH for a gone process, so a signal-0 probe of a gone pidfd reports EPERM here.
- The pid is read, then checked, then signalled; a pid reused in between is not re-checked. A pidfd names one process
  for its life, so this is the same window as `kill()` on a pid.

### Zombies

A zombie (exited, not yet reaped) has no memory map: `/proc/<pid>/environ` opens and reads 0 bytes, and
`/proc/<pid>/stat` has state `Z`. The kernel answers `kill()` on a zombie with 0, not EPERM, so a `pid > 0` zombie is
allowed. A live process with an empty environment is not a zombie (its state is not `Z`) and is judged as before. A
zombie group leader is still blocked (the group rule does not use this exception).

## Libc entry points resolved at init

`kg_init()` runs from `prx_do_init`, so `kill`, `killpg`, `tgkill`, `tkill` and `sigqueue` take their next-libc pointers
from a file-scope cache and never call `dlsym` from a signal handler (`dlsym` is not async-signal-safe). A symbol the libc
does not have stays NULL: `tgkill` and `tkill` then use the raw syscall, and `sigqueue` fails with ENOSYS.

## prx login: process group isolation

`prx login` gives the guest its own session (`setsid`) only for a headless launch. All of these must hold:

- stdin, stdout and stderr are all not terminals;
- the `prx` shell is not a process group leader (`pglead = 0`: field 5 of `/proc/$$/stat` is not `$$`);
- the caller has no controlling terminal: field 7 of `/proc/$$/stat`, `tty_nr`, is `0`;
- `setsid` is installed.

The launch is then `setsid env -i ... ld.so ...`. `setsid` execs in place (same pid, so the exit status and the stdin
pipe are unchanged), and the guest leads its own session and process group.

Any other launch keeps the caller's session and group: a terminal on stdin, stdout or stderr, a group leader, or a caller
with a controlling terminal even when its stdio is redirected. That last case is the `tty_nr` rule: a foreground
terminal script that runs `prx login ... < file > out` still gets Ctrl-C (SIGINT) and the other terminal signals, which
a new session would drop. The `pgid = sid = its own pid` result for a piped login, and stdin and exit status through `echo hi | prx login ... --
probe`, were checked by hand on the earlier rule (before `tty_nr`). The `tty_nr` branch itself has not been run yet.

### Known limit: pglead=1 pipelines

When `prx` is a process group leader (`pglead=1`), it does not wrap the launch in `setsid`, even when its stdio is
redirected. Typical case: `prx login x -- cmd | tee log` in an interactive shell with job control, where the first
element of the pipeline leads the group. The guest then shares that group with the pipeline's other stages, and the
`pid > 0` same-group rule lets it signal them. This is a known limit, not a fix: the rule that keeps Ctrl-C for
terminal scripts takes precedence over isolating a pipeline's own members. A pipeline started without job control
(a script) does not lead its group, so it is isolated.

## Coverage boundary

- libc hooks (`kill`, `killpg`, `tgkill`, `tkill`, `sigqueue`, `pidfd_send_signal`, `syscall`) apply to dynamically
  linked guest programs that call libc through the preloaded shim. `pthread_kill` and `raise` reach `tgkill` inside libc,
  so they are not hooked; both only ever signal the caller's own threads in practice.
- Static binaries and Go programs issue raw `svc` (or `syscall` package calls) that `LD_PRELOAD` cannot see. They are
  not covered unless `svcpatch.h` patches them (below).
- `svcpatch.h` (aarch64 only, native guests only) replaces `svc #0` sites of a dynamic program with `brk #0x5052`
  and emulates the call. Sites in `svc_in_set` are the path calls, the signal calls (kill, tgkill, tkill,
  rt_sigqueueinfo, rt_tgsigqueueinfo, pidfd_send_signal), and sigaction/sigprocmask. Signal calls are routed through
  `syscall()` and so through `kill_guard`. Coverage:
  - `PRX_RAWSYS=<name>` (listed programs, and the built-in preset): all their patched sites, signal calls included.
  - Automatic mode (default): a dynamic, non-Go program is patched only when its text has a raw **path** syscall.
    A program whose raw svc calls are only signal calls (kill, tgkill, tkill, rt_sigqueueinfo, rt_tgsigqueueinfo,
    pidfd_send_signal) is not patched, so its raw call bypasses the guard. Tested: a freestanding program with one raw
    `svc` kill reaches the victim in auto mode, and is blocked when listed.
- Under QEMU or `pemu` (emulated guests) raw syscalls are executed by the emulator and are not svc-patched.
- A seccomp-bpf filter could block `kill(-1)` (a 32-bit compare of the pid argument) and needs
  `PR_SET_NO_NEW_PRIVS`. It cannot do the `pid > 0` rules: BPF cannot read `/proc/<pid>/environ` or call `getpgid`,
  so those rules need the user-space hooks above.

## Propagation of the related PRX_* switches

`PRX_ALLOW_KILL_ALL`, `PRX_VIRT_DRM` and `PRX_VIRT_DRM_DRIVER` cross an `env -i` exec and the proot escape. `is_ours()`
(`exec_util.h`) strips them from the copied environment, and `mkenv()` (`exec.h`) emits their effective values for a
shimmed exec: the caller's value if it is set, else the shim's own. `PRX_ALLOW_KILL_ALL=1` and, when the virtual DRM flag
is active, `PRX_VIRT_DRM=1` and `PRX_VIRT_DRM_DRIVER=<name>` are written. `prx login` forwards all three from the caller
(`-e VAR=...` still wins). A native exec gets none of them. With a proot escape, `mkenv()` output is carried as
`PRX_ESC__NAME` (`proot.h`).

## sysnum.h cross-check

`N_*` numbers in `src/shim/sysnum.h` were compared with the Linux kernel tables (torvalds/linux master:
`arch/x86/entry/syscalls/syscall_64.tbl` for x86_64 (`common` and `64` entries), `syscall_32.tbl` for i386, and
`include/uapi/asm-generic/unistd.h` for aarch64, including `__NR3264_*` aliases). Name aliases: i386
`newfstatat`→`fstatat64`, `fstat`→`fstat64`, `getuid/getgid/geteuid/getegid`→`*32`.

| arch | N_ numbers (incl. 3 common) | checked | mismatches |
|---|---|---|---|
| aarch64 | 73 | 73 | 0 |
| x86_64 | 82 | 82 | 0 |
| i386 | 86 | 86 | 0 |

Before the pidfd/rt_sigqueueinfo change the counts were 70, 79 and 83 (also 0 mismatches). The added numbers are
`N_rt_sigqueueinfo`, `N_rt_tgsigqueueinfo` and `N_pidfd_send_signal` (aarch64 138/240/424, x86_64 129/297/424, i386
178/335/424). The new numbers were checked against the kernel UAPI headers that ship in `$PREFIX/include` (aarch64:
`asm-generic/unistd.h`; x86_64 and i386: `x86_64-linux-android/asm/unistd_64.h` and `unistd_32.h`), not against the
kernel tree. The earlier rows (`N_tkill` and `N_tgkill`, aarch64 130/131, x86_64 200/234, i386 238/270) are from the
kernel tree, as before.

## Tests

`tests/smoke.sh` runs the host-side rules (glibc hosts only, the same gate as `shim_unit`): `kill(-1)`, `kill(0)`, `kill(self)`,
signal 0, another session's process (refused for signal, allowed for signal 0), a dead pid, `killpg` of another
session, the `tgkill`/`sigqueue`/raw `kill`/`tgkill`/`tkill` hooks, and `PRX_ALLOW_KILL_ALL`. With
`PRX_TEST_GLIBC_ROOTFS` (aarch64 guest) it runs the same checks as bash builtins in a glibc guest, plus a
non-interactive login: the guest leads its own session and process group, stdin reaches it, and exit status 7 is kept.

Not yet covered by `smoke.sh`: `pidfd_send_signal`, `rt_sigqueueinfo`, `rt_tgsigqueueinfo`, the zombie allowance, the log
cap, and the `tty_nr` login rule. `tests/shim_unit.c` covers the env propagation (`is_ours`, `mkenv`), the exact
`PRX_FAKEROOT=1` match of the peer scan, and the `..` refusal of `vdrm_map`.
