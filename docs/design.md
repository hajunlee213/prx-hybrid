# prx design decisions

This page records how prx's fallback design came about: the problem, the options that were considered, what was built, and what was measured. It is a decision record for developers working on this repository. For the user-facing routing summary, see the README and `man prx.1`.

Commit hashes refer to this repository. The history sections describe the code at `b7e42eb` (svcpatch) on top of `f6c7ee0` (proot escape). Section 7 describes the current routing, after the identity cleanup (W2).

## 1. Identity

prx runs glibc-based Linux rootfs trees on Termux (aarch64 Android). The default path does not use root, namespaces, or ptrace. It is an `LD_PRELOAD` shim plus a patched dynamic loader, which keeps ordinary dynamic programs fast.

Fallbacks exist only for code the shim cannot see: static ELF binaries, Go programs, and programs that issue raw system calls from their own code. A dynamic program started inside a fallback is returned to the shim whenever that is possible.

## 2. The problem

The shim (`src/shim/*.h`, built as a unity build from `src/prx.c`) wraps glibc functions. A system call that reaches the kernel without going through a glibc wrapper is invisible to the shim. Such a call sees the Android host filesystem instead of the rootfs. Three cases were found.

- **Static ELF binaries** (no `PT_INTERP`). The loader never runs, so the shim is never loaded. A static glibc `ldconfig.REAL -p` was killed by SIGSYS (exit status 159) under prx, because Android's seccomp policy blocks a call it makes. A static test program that issued raw `svc` calls to open `/etc/os-release` failed, because the path resolved on the host.
- **Go programs**, including dynamically linked ones. The Go runtime makes system calls itself. Only cgo paths, such as the name resolver, go through libc. No runtime switch makes Go use libc for file I/O on Linux. Examples from the notes: `gh`, `hugo`, `rclone`, `lazygit`, `fzf`. A dynamically linked (cgo) Go language server from a desktop app also saw host paths. It failed on `mkdir /root` with a read-only error.
- **Raw syscalls in dynamic programs.** Some Rust code (the `rustix` linux_raw backend) and Zig code issue `svc #0` inline. These binaries have an interpreter, so the shim is loaded, but the inline calls never reach it. bun, uv, uvx, ruff and mise do this for path operations (see `b7e42eb`).

The constraint that shaped the rest of the design: at `execve` time, prx can tell static from dynamic (`PT_INTERP`) and can recognise Go binaries. It cannot tell whether a dynamic binary contains inline `svc` calls. That is why a name list exists for those tools.

## 3. Options considered

**A. Own seccomp filter with SIGSYS translation (in-process).** Install a `SECCOMP_RET_TRAP` filter for path syscalls. The signal handler would rewrite the path arguments, reissue the call, and set the return value in the `ucontext`. The repo already has a SIGSYS handler for Android-blocked calls (`src/shim/seccomp.h`), so this looked cheap. It was rejected. The filter survives `execve` but the handler does not, so a static binary dies of SIGSYS. The handler also conflicts with Go's own signal use, and it costs one signal per trapped call. A variant with a seccomp user-notification supervisor worked on the target kernel. However, the supervisor cannot change the `execve` path, and if it dies the whole tree gets `ENOSYS`. Alone it could not replace proot.

**B. Loader stub.** prx would exec a small static stub. The stub maps the target ELF, sets up auxv and the stack, installs the seccomp filter, and jumps to the entry point. This would cover static and Go binaries. It was not built. A seccomp filter cannot be removed once installed, so every child would stay slow. The design also needs `execve` emulation and a translation core separated from libc. The shim's libc dependence was never checked. JIT-generated code would still be missed.

**C. chroot-ng (fake-chroot-ng, v1.6.0).** An AArch64-only, early-stage tool. It uses an in-process SIGSYS handler, and it has an optional ahead-of-time `svc` rewrite (`-R`). The probe reported "likely viable", and the Debian rootfs's `sh` and Python ran. Measured against prx on the same rootfs (`-u` mode):

| Measure | prx | chroot-ng `-u` |
|---|---|---|
| stat, existing file | 9.3-9.6 µs | 19.7-20.0 µs |
| open, read, close | 16.6-16.7 µs | 28.8-28.9 µs |
| fork+exec `/bin/true` | 1.46-1.50 ms | 2.76-3.12 ms |
| `python3 -c pass` | 23.4-23.6 ms | 39.0 ms |

It was rejected. Go's `SIGURG` use, its `sigaltstack` use and its threads conflict with an in-process SIGSYS handler and with code rewriting. The `-R` rewrite cut stat and open times by only about 10% and made fork+exec slower, so the cost was in translation logic rather than in the trap method.

**proot (chosen).** Run the program under Termux's `proot`, which traces it with ptrace from outside the process. The fallback plan (`d27099e`) gives four reasons:

1. Footprint. The `proot` package is small (the plan estimates a few hundred KB to about 1 MB). It points at the existing prx rootfs with `-r`, so no second copy of the rootfs is needed.
2. Go runtime. proot does not run inside the process, so it leaves Go's signal handling, `sigaltstack` and threads alone.
3. Android seccomp and bind mapping. proot can answer calls that Android blocks. Its `-b`, `-0` and `-w` options map almost one-to-one onto prx's options.
4. Accepted cost. Children inherit the ptrace. The plan marked this as unverified, and Phase 4 later confirmed it. `chrome-session --version` took 1.4-1.7 s under prx but hit a 20 s timeout when started from inside proot.

The static-binary notes add the deciding argument: static paths are rare, so compatibility matters more than speed. The same notes listed running such tools on the Termux host, and bind-mount tricks, as workarounds. Those stayed manual options.

## 4. Step 1: proot fallback (`d27099e`, hardening `21927b4` and `6379653`)

**What it routes.** In `prep_exec()` (`src/shim/exec.h`):

- static ELF binaries (no `PT_INTERP`);
- dynamic Go ELF binaries, found by `is_go_elf()`. It checks the Go build-ID note, the `.go.buildinfo` section, and the Go magic in a `PT_LOAD` segment. One tested cgo binary had no Go note, so all three checks are needed;
- names in `PRX_PROOT_FORCE`. This is the name-list mechanism described in section 7.

The proot environment drops `LD_PRELOAD`, `LD_LIBRARY_PATH` and prx's own variables. It also sets a host-writable `PROOT_TMP_DIR`. proot is a Termux (bionic) binary and cannot load the Debian glibc libraries, so inheriting them crashes it.

**What it costs.** Everything under proot is traced. Measured in the escape research, with bash forced into proot:

- 300 dynamic child execs ran about 2.5-2.7 times slower than native (a `true` loop went from 0.5 s to 1.2-1.9 s).
- File work ran about 8-14 times slower (`find` over 5,729 files went from 0.07-0.18 s to 0.9-1.1 s; `tar` about 8 times).
- Static `open` plus `close` ran about 27 times slower.

**Hardening.** The changes in `21927b4` and `6379653` made the fallback usable for real tools. The main items:

- binaries under a user identity bind (`-b`) also go through the ELF checks;
- `prx_reap` kills tracees before their proot. proot ignores SIGTERM, and a SIGKILLed proot leaves its tracees detached;
- proot's optional flags (`--link2symlink`, `--kill-on-exit`, the `!` no-dereference suffix) are probed from `proot --help` rather than hard-coded;
- `argv[0]` is preserved for login shells such as `-sh`;
- more path-taking syscalls are translated (`openat2`, `unlinkat`, `renameat2`, and others), and `syscall(2)` coverage was extended;
- `sem_open` publishes with `renameat2(RENAME_NOREPLACE)` when `linkat` is denied, and its fixed 256-slot table became a list.

Smoke tests: 57/57 after `21927b4`, 73/73 after `6379653`.

## 5. Step 2: proot escape (`f6c7ee0`, proot-prx fork)

**Why.** Under step 1, a static program's children stay under ptrace. So do the children of forced-list tools. proot's ptrace is inherited, and prx's variables are stripped from the proot environment, so the shim cannot take over those children. The goal is to keep only the binary that needs proot under proot, and to return its dynamic children to the shim.

**Why not simply detach.** Termux proot installs a `SECCOMP_RET_TRACE` filter before the first tracee runs. The filter is inherited by all descendants and cannot be removed. If a process is detached while the filter is still installed, its traced calls return `ENOSYS`, so detaching alone breaks the tree. The other option, turning off proot's seccomp and detaching on dynamic exec, works but is slow:

- 300 `true` execs: 2.4 s native, 11.1-14.1 s under default proot, 33.3-36.9 s without seccomp.
- `dd bs=1` with 100,000 reads: 182 ms native, 243 ms under default proot, 16,131 ms without seccomp.

**How it works.** The fork is `proot-prx` (https://github.com/hajunlee213/proot-prx, branch `prx-escape`), based on termux/proot at commit `c0b2d09`.

1. The shim passes `--prx-escape` only for static targets. The fork advertises the flag in `--help`.
2. The filter traps a syscall only when the address of its `svc` instruction lies in a reserved low range (`[0x10000, 4 GiB)`) or in the loader's range. The condition uses the instruction address, not the image. A detached dynamic child maps its code high, so its calls are never trapped, even though the inherited filter is still installed. In a measured shim child, no mapping lay below 4 GiB.
3. When a traced process calls `execve` on a target that exists, is executable, and is not static (an ELF with `PT_INTERP`, or a `#!` script), and the environment carries the loader and trampoline paths, proot rewrites the call. It runs the prx loader directly by kernel exec, with the trampoline as an argument.
4. After `PTRACE_EVENT_EXEC`, proot detaches that process.
5. The trampoline is code in the shim's constructor. It sees `PRX_ESC_EXEC=1` and `--prx-esc`, clears the flag, and runs the normal `execve` path on the real target. The normal classification then applies. A static child goes to proot again (with a new tracer). A forced-list child goes to proot. A dynamic child runs natively.

Environment contract (set in `f6c7ee0`):

| Variable | Set by | Meaning |
|---|---|---|
| `PRX_ESC__<NAME>` | shim | Copies of variables that proot would strip (`LD_PRELOAD`, `PRX_*` except `PRX_SESSION`). Restored on escape. |
| `PRX_ESC_LOADER` | shim | Loader that runs the escaped program (the patched `ld.so`). |
| `PRX_ESC_LIBPATH` | shim | Value for the loader's `--library-path`. |
| `PRX_ESC_TRAMP` | shim | Host path of the trampoline, the rootfs `/usr/bin/true`. |
| `PRX_ESC_EXEC=1` | proot | Tells the trampoline constructor to act. |

Differences from the first design:

- proot's own first `execve` runs from a high address, so a three-instruction launch stub sits at `0x10000`.
- The loader range is 64 KiB.
- The IP condition applies to 64-bit sections only. 32-bit targets are not escaped.
- Static-PIE binaries load at `0x20000000`.
- If `PRX_ESC_LOADER` or `PRX_ESC_TRAMP` is missing from proot's start environment, proot warns and runs with the stock filter.

**Measurements.** Prototype results, using a detach-on-exec filter. Times are medians of three runs, in milliseconds, with background load present.

| Workload | native | escape (detached) | proot | escape / native | proot / native |
|---|---|---|---|---|---|
| 300 x `true` | 2744 | 2931 | 16063 | 1.07 | 5.9 |
| 300 x `cat` | 3216 | 3239 | 16371 | 1.01 | 5.1 |
| `find /usr/lib` | 167 | 172 | 2956 | 1.03 | 17.7 |
| `tar` | 117 | 135 | 1352 | 1.15 | 11.6 |
| `dd bs=1` | 195 | 198 | 272 | 1.02 | 1.4 |

With the built prx, `find /usr/lib` took about 196 ms with escape on, against 195 ms native. With `PRX_PROOT_ESCAPE=0` it took 1.3 to 48 s. Those figures varied with device load and are not stable. In the prototype, the Debian path added roughly 170-180 ms to the `true` and `find` runs (1672 to 1846 ms, and 1139 to 1329 ms). The cause was not identified.

**Limits.**

- A detached process that calls `execve` on a static binary with raw syscalls, without going through libc, cannot be routed by the shim. It gets `ENOSYS`. This is rare.
- If proot receives SIGKILL, its detached descendants are left running. `prx_reap` finds them through `PRX_SESSION`.
- 32-bit targets are not escaped.
- The fork has to be rebased when termux/proot changes, and upstream is in maintenance mode.
- Auto-detection order: `proot-prx` in `PATH`, then `proot-prx` next to the prx script, then `proot`. Without `proot-prx`, prx uses Termux proot and escape is off.
- Escape can be turned off per session with `PRX_PROOT_ESCAPE=0`.

## 6. Step 3: svcpatch (`b7e42eb`)

**Why.** The forced list (bun, uv, uvx, ruff, mise) consists of dynamic programs whose path calls come from inline `svc #0` (rustix linux_raw, Zig). The shim never sees those calls. Under proot, the whole tree stayed traced.

Only a few calls matter. In a traced forced-list run, the program bodies made 0.01-0.7% of all calls. The failing ones were path calls: bun had 43 raw body calls (27 of them `openat`), ruff had one `renameat`, uv had four `renameat2`, and mise had one `renameat`.

Under the shim alone, these tools failed. bun could not open absolute guest paths. mise could not write its download state file. uv and ruff could not persist temporary files. All of them worked under proot.

Two ways to fix this were considered:

- mixed tracing, where proot traces only the program body. This needed a loader change, fixed placement for PIE bodies, a cwd sync, and filter management after detach;
- patching the body's `svc` sites inside the process, reusing the shim's translation.

The second was chosen.

**How.** It runs only on aarch64, and only for programs whose name is in the tool list. At `b7e42eb` the list was `PRX_SVCPATCH`, extended with `svcpatch.conf` or `-e`.

After the identity cleanup (W2), the tool list is `PRX_RAWSYS`: one list for svcpatch with proot as the fallback; `PRX_SVCPATCH` is an on/off switch. The preset is `bun:uv:uvx:ruff:mise`, and the list can be extended with `rawsys.conf` or `-e`.

1. At startup, the constructor scans executable sections (or executable `PT_LOAD` segments if there are no section headers) for `svc #0`, encoded as `0xd4000001`.
2. A site is left alone if its syscall number is known statically (a `mov x8` or `w8` with an immediate shortly before it) and is not a path call. This keeps the cost near zero for non-path code. Path calls, and sites whose number is unknown, are patched to `brk #0x5052`.
3. The site list is cached per binary under `$PRX_HOME/cache/svcpatch/`. The cache key is device, inode, size, mtime and program path. The cache is written atomically. A cache hit skips the scan.
4. The SIGTRAP handler sends path calls to the shim's own translation code, runs other calls raw, and advances the program counter by 4. `clone`, `clone3`, `vfork` and `rt_sigreturn` restore the original instruction and re-execute it. Application SIGTRAP handlers are chained, and `sigaction`, `signal` and `sigprocmask` on SIGTRAP are virtualized.
5. If patching fails, for example because `mprotect` is refused, the program runs as under the plain shim. `PRX_SVCPATCH_DEBUG` reports the reason.

In the prototype, one trapped path call cost about 5.5 µs. That is far less than full ptrace tracing.

**Measurements.** Wall-clock times from the commit message and the test runs, in milliseconds:

| Command | svcpatch | proot |
|---|---|---|
| `ruff --version` | 10 | 25-29 |
| `mise --version` | 20-22 | 50-63 (140 on a cold cache) |
| bun file walk | 100 | 261-285 |
| `ruff check` on the stdlib | 337-364 | 516-521 |

The commit message puts svcpatch at 1.5-2.8 times faster than proot. In the prototype, the first (cold) scan cost 185 ms for bun and 305 ms for mise. The site cache avoids repeated scans.

**Limits.**

- Raw `svc` calls outside the main program (linked shared libraries, and code loaded later with `dlopen`) are not patched. In the rootfs (W4 4.2) only the sanitizer runtimes (13 path sites each; ASan does not run on this device anyway), `libwidevinecdm.so` (1) and the loader have such sites.
- `fexecve`/`execveat` on an fd of an existing file is routed by its path (`readlink`). Only a memfd or a deleted file goes to `exec_fd()`, which has no routing and passes no `PRX_SELF_EXE`, so svcpatch does not apply (W4 4.2 reproduced it with ruff). Android refuses to execute a memfd (EACCES), so in practice only deleted files are affected.
- A debugger sees the `brk` trap (SIGTRAP at each patched site that runs). Coexistence was not designed and was not tested (no gdb or strace on the device). With automatic detection this applies to every detected program; `PRX_SVCPATCH=0` is the way out, at the cost of untranslated raw path calls. The proot fallback cannot replace it, because proot holds the ptrace slot.
- Signal stack handling for the trap handler (`sigaltstack`) is not settled.
- Data words that look like `svc` inside an executable section would be patched. A survey of the 799 dynamic executables in the rootfs (W4 3.1) found none among 1998 candidates. Instead of a disassembly check, a site is skipped when the word before it does not fall through to it (branch, return, `brk`, or reserved A64 space); that filters the start of a literal pool, not data in the middle of one.
- If restoring the original instruction fails, the process exits with status 134.
- aarch64 only. x86_64 is not planned.
- Go programs crash under svcpatch (W4 experiment 1: the handler runs on goroutine stacks and is masked inside Go's signal handlers). Dynamic Go stays under proot, and automatic detection skips Go.

## 7. Current routing and principles

**Automatic svcpatch (W4 experiment 2).** The parent still routes an unlisted dynamic program to the shim. The child's constructor decides. It scans the main program once (the result is cached per binary in cache format v2, which also records the count of path-syscall sites and a Go flag), and patches when there is at least one site whose number is statically known to be a path syscall and the program is not Go. Programs whose only sites are `rt_sigaction`/`rt_sigprocmask` or have unknown numbers (Chrome, Electron, crashpad) are left alone. On a cache hit, a plain program pays about 0.25 ms per exec (path translation and `stat` about 115 µs, cache read about 140 µs), which is within the noise of a 7.5 ms exec end to end. The first scan of a large binary costs about 1.2 s (Chrome). `PRX_SVCPATCH=list` restores list-only behaviour.

Routing after the identity cleanup (W2). Priority: `PRX_PROOT_SKIP` > `PRX_PROOT_FORCE` > `PRX_RAWSYS`. Before W2 the order was `PRX_PROOT_SKIP` > `PRX_SVCPATCH` > `PRX_PROOT_FORCE`, with `PRX_SVCPATCH` as a list.

| Binary | Detected by | Route | Children |
|---|---|---|---|
| Dynamic glibc ELF | `PT_INTERP` present | Patched loader + shim (default) | Stay in the shim |
| Dynamic ELF named in `PRX_RAWSYS`, aarch64 | Name match | Shim + svcpatch | Stay in the shim |
| Dynamic non-Go ELF with a raw path syscall in its own code, aarch64 | Site scan in the child (`svc_setup`), cached; not with `PRX_SVCPATCH=list` | Shim + svcpatch | Stay in the shim |
| Dynamic ELF named in `PRX_RAWSYS`, svcpatch unavailable (`PRX_SVCPATCH=0` or not aarch64) | Name match | proot, full trace, if proot is available | Stay traced |
| Dynamic Go ELF | `is_go_elf()` | proot, full trace (no escape) | Stay traced |
| Dynamic ELF named in `PRX_PROOT_FORCE` | Name match | proot, full trace | Stay traced |
| Static ELF (including static Go) | No `PT_INTERP` | `proot-prx --prx-escape` if present, otherwise Termux proot | Dynamic children return to the shim (with proot-prx) |
| Interpreter is the Android linker | `PT_INTERP` | Run on the host, without proot | Host |
| Static ELF, no proot available | No `PT_INTERP` | Run on the host, without path translation | Host |
| Name in `PRX_PROOT_SKIP` | Name match | Default path, rules above ignored | Per the default path |
| QEMU/pemu session | `g_qemu` | proot and svcpatch both off | n/a |

Notes on the list:

- Each tool of the former forced-list preset was tested under both the shim and proot. The list keeps tools that the shim handled wrongly. zig and zls were dropped because they are static and are detected anyway. zellij was dropped because proot broke its background sessions while the shim worked. helix and yazi were dropped because they behaved the same under both, and proot is the costlier path.
- proot-prx is a formal dependency of this project. The version handshake is implemented: prx runs `proot-prx --prx-escape-version` and turns the escape on only when it prints contract `1`. A mismatch or a missing answer turns the escape off with a warning. `PRX_PROOT_ESCAPE=0` skips the query and the warnings.
- The knob names were reorganized in W2 (see section 6). The routing code is planned for reorganization. This section describes the current code.

Principles that guide the design:

1. The default is the shim. A fallback is an exception, and its scope should stay as narrow as possible.
2. Choose the route from binary properties: ELF type, Go build information, and path calls in the code. Name lists are a stopgap. After W2 this applies to one list, `PRX_RAWSYS`; `PRX_PROOT_FORCE` is a user escape hatch for a program that svcpatch handles badly.
3. Prefer in-process over out-of-process. svcpatch comes before proot, because proot slows down everything below it.
4. Desktop integration, such as the `prx-open` bridge for `xdg-open`, is optional and is not part of the routing.

## 8. Runtime limits (issue #2)

prx runs inside an Android app, so the guest has no systemd, no logind and no real setuid. Two parts of issue #2 were fixed outside the routing:

- **sudo on the proot route.** A process traced by proot has no shim, so it cannot fake uid 0, and `/usr/bin/sudo` fails its setuid check under `--no-root-id`. The adopted fix is the opt-in sudo bridge (`contrib/sudo-bridge/`): a guest `sudo` wrapper detects proot and hands the command to a host daemon, which runs it as fake root in a fresh `prx login`. Escaping dynamic Go to the shim (which would also fix this) was not attempted: the escape filter of section 5 catches only low or loader addresses, so the libc that cgo calls would run without path translation.
- **System D-Bus.** D-Bus authenticates a client by comparing the uid it claims (its euid as the shim reports it) with SO_PEERCRED. The kernel reports the host uid for every prx process, so before the fix a bus accepted only clients in its own mode. The shim now maps SO_PEERCRED to the peer's prx identity, read from `/proc/PID/environ` (`PRX_FAKEROOT`, `PRX_CRED`, written on every shimmed exec). This trusts the environment, which matches the rest of the shim (prx is not a security boundary), and it sees the identity at exec time only. Service activation and polkit use guest files in `contrib/system-bus/`.
- **Desktop app launch compatibility (issue #3).** Three structural fixes remove the need for per-app wrapper scripts and `.desktop` edits inside a guest desktop session:
  1. `/proc/self/exe` (`PRX_SELF_EXE`) now carries the canonical symlink-resolved guest path computed by `tr_canon()` (while `--argv0` preserves the caller's `argv[0]`), matching the Linux kernel so symlink-invoked apps (e.g. `/usr/bin/claude-desktop` → `../lib/claude-desktop/claude-desktop`) find sibling resources such as `icudtl.dat`.
  2. The `libpath-<name>` cache (format `# prx-libpath-v2`) skips non-ELF `.so` stubs (such as Electron `resources/hidden-gpu-drivers`) and app-private Chromium/Electron bundle directories (`resources.pak`/`icudtl.dat`), while `build_libpath()` expands `$ORIGIN`/`${ORIGIN}` in `DT_RUNPATH`/`DT_RPATH`.
  3. On `EXEC_SHIM`/`EXEC_SVCPATCH`, `maybe_inject_chromium_flags()` detects Chromium/Electron/CEF main binaries (ELF ≥ 16 MiB next to `resources.pak` and `icudtl.dat`, excluding helpers, `--type=*` children, and `--version`/`--help`) and injects `--no-sandbox` plus optional `PRX_CHROMIUM_FLAGS` (respecting user GPU overrides and `PRX_CHROMIUM_COMPAT=0`). Non-Chromium engines (`ELECTRON_DISABLE_SANDBOX=1`, `QTWEBENGINE_DISABLE_SANDBOX=1`, `WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1`, `GSK_RENDERER`) are configured once in the desktop session entry point.

## 9. Open directions

Two directions are open. The first is to replace name lists with detection. A dynamic binary whose executable sections contain path-call `svc` sites would get svcpatch automatically. Two conditions apply. The sites must be checked against disassembly to rule out data words. And the scan cost for ordinary glibc programs must stay near zero, which depends on the static-number filter and the site cache.

The second is dynamic Go under svcpatch, as a time-limited experiment. Go's raw calls sit in a few runtime and `syscall` wrappers. Before anything else, the SIGTRAP handler must be tested against Go's own signal use. Static Go binaries, which most release builds are, stay on proot with escape. Routing for `execveat` and `fexecve` is also not handled yet.

Detailed measurements and test logs were kept in the maintainer's working notes (in Korean) and are not part of this repository.
