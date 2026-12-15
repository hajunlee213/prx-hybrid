# Desktop Linux Verification Guide

This checks three fixes from hardening v2 (`6379653`) that could not be verified on an Android (Termux) device, on a desktop Linux machine.
The document is meant to be usable on its own. Detailed notes from the Android side (for example `~/docs/prx-hardening-v2-plan.md`) are kept outside the repository and are not available on the desktop.

**Status: done.** All three items passed. Upstream proot 5.4.0 also supports the `!` bind syntax, so `PRX_PROOT_NODEREF=1` is correct.
The proot seccomp acceleration failure (`rc=255`) on a kernel 7.0 host is outside prx, so it is not fixed here; only the `-e PROOT_NO_SECCOMP=1` workaround is recorded. See the "Results" section below.

## 0. Working Method

- The lead session only plans, reviews, and commits. Work with large output, such as builds and tests, goes to `Agent` workers (`model: "haiku"`, `effort: "xhigh"`). The lead checks 1–2 key claims from each worker report directly.
- Tell workers: "No commit, no push, no `sudo make install`. Keep the report brief."
- The Android-only safety rules (do not modify `tx11*`, do not use `pkill -f` because of the `ld-debian.so` comm, etc.) do not apply to the desktop.
  Broad patterns such as `pkill -f ld-` are still not used here.

## 1. Preparation

```sh
git clone https://github.com/hajunlee213/prx-hybrid.git && cd prx-hybrid
sudo apt install -y build-essential proot xz-utils   # adjust for your distro. proot is for item 2-3 (upstream proot)
uname -r; ldd --version | head -1; proot --version 2>&1 | head -2   # record the results
prx build && bash tests/smoke.sh                      # Termux (Android): 73 pass; Ubuntu desktop: 79 pass (plain `make` only prints usage)
make install PREFIX="$HOME/.local"                    # install to a user path only
export PATH="$HOME/.local/bin:$PATH"
prx build
```

rootfs: If glibc is much older than the host, test binaries built on the host may not run, so Debian trixie (glibc 2.41) is recommended.
From the LXC image list (`https://images.linuxcontainers.org/images/debian/trixie/amd64/default/`), download `rootfs.tar.xz` and `SHA256SUMS` from the newest date directory.

```sh
prx install debian rootfs.tar.xz --sha256 <HEX>
prx login debian -- cat /etc/os-release | head -2    # check that it works
```

Before running any test, check the real option names with `prx help` / `man ./man/prx.1` (the commands below are based on the design doc).

## 2. Verification Items

### 2-1. `openat2` `RESOLVE_BENEATH` / `RESOLVE_IN_ROOT` (`src/shim/fs_open.h:97-115`)

Background: the old shim rewrote the relative path in `openat2(dfd, "rel", RESOLVE_BENEATH)` to a host absolute path, so the kernel returned `EXDEV`.
After the fix, the path is not rewritten when `dfd != AT_FDCWD`, the path is relative, and `RESOLVE_BENEATH` (0x08) or `RESOLVE_IN_ROOT` (0x10) is set.
On the Android device, seccomp blocks `openat2` (ENOSYS; a raw call gives SIGSYS), so it could not be checked there.

Test program (`/tmp/oa2.c`; build on the host with dynamic linking, then copy it into the rootfs `/tmp`):

```c
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/openat2.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/syscall.h>
#include <unistd.h>
static void t(int d, const char *p, unsigned long long r, const char *want) {
    struct open_how h = { .flags = O_RDONLY, .resolve = r };
    long fd = syscall(SYS_openat2, d, p, &h, sizeof h);
    printf("%-14s resolve=%#llx -> %s (want %s)\n", p, r, fd >= 0 ? "OK" : strerror(errno), want);
    if (fd >= 0) close(fd);
}
int main(void) {
    int d = open("/etc", O_RDONLY | O_DIRECTORY);
    if (d < 0) { perror("open /etc"); return 1; }
    t(d, "hostname", 0x08, "OK");            /* BENEATH, inside */
    t(d, "../etc/hostname", 0x08, "EXDEV");  /* BENEATH, escapes outward */
    t(d, "hostname", 0x10, "OK");            /* IN_ROOT */
    t(d, "/hostname", 0x10, "ENOENT");       /* IN_ROOT: / is relative to dfd, so this is not /etc/hostname */
    t(AT_FDCWD, "/etc/hostname", 0, "OK");   /* regression check for normal path translation */
    return 0;
}
```

```sh
gcc -O2 -o /tmp/oa2 /tmp/oa2.c && cp /tmp/oa2 ~/.local/share/prx/rootfs/debian/tmp/   # rootfs path depends on where prx is installed
prx login debian -- /tmp/oa2
```

Pass criteria: all five lines must match `want` to pass. If the first line is `EXDEV`, the fix is not working.
If the last line fails, that is a general path translation regression. If `/etc/hostname` is not in the rootfs, replace it with another file.

### 2-2. `sem_open` `renameat2(RENAME_NOREPLACE)` Fallback (`src/shim/glob_tmp.h:270-290`)

Background: the shim's `sem_open` publishes a 32-byte temp file with `linkat`. Android SELinux blocks `linkat` with `EACCES`/`EPERM`,
so in that case it first tries `renameat2(..., RENAME_NOREPLACE)`. On `ENOSYS`/`EINVAL` it falls back to the old `O_CREAT|O_EXCL` path.
On the Android device `linkat` succeeded, so this branch was never taken; the desktop also succeeds by default.
So a seccomp filter is used to make only `linkat`/`link` return `EPERM`, which forces the branch (no root needed).

Wrapper (`/tmp/nolink.c`, x86_64. On aarch64 there is no `__NR_link`, so delete that line):

```c
#define _GNU_SOURCE
#include <errno.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#define DENY(nr) BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K, nr, 0, 1), \
                 BPF_STMT(BPF_RET|BPF_K, SECCOMP_RET_ERRNO | EPERM)
int main(int argc, char **argv) {
    struct sock_filter f[] = {
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS, offsetof(struct seccomp_data, nr)),
        DENY(__NR_linkat),
        DENY(__NR_link),
        BPF_STMT(BPF_RET|BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog p = { sizeof f / sizeof f[0], f };
    if (argc < 2 || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) || prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &p)) {
        perror("nolink"); return 1;
    }
    execvp(argv[1], argv + 1);
    perror("execvp"); return 127;
}
```

Test program (`/tmp/sem.c`; copy into the rootfs `/tmp`, build with `-pthread`):

```c
#include <fcntl.h>
#include <semaphore.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
int main(void) {
    char n[64]; int bad = 0;
    for (int i = 0; i < 300; i++) {                 /* also checks that the 256-slot limit is removed */
        snprintf(n, sizeof n, "/prxsem%d", i);
        sem_t *s = sem_open(n, O_CREAT | O_EXCL, 0600, 1);
        if (s == SEM_FAILED) { perror(n); bad++; continue; }
        sem_t *s2 = sem_open(n, O_CREAT | O_EXCL, 0600, 1);   /* duplicates must fail with EEXIST */
        if (s2 != SEM_FAILED) { fprintf(stderr, "%s: no EEXIST\n", n); bad++; }
        if (fork() == 0) { sem_t *c = sem_open(n, 0); _exit(c == SEM_FAILED || sem_wait(c)); }
        int st; wait(&st); if (!WIFEXITED(st) || WEXITSTATUS(st)) { fprintf(stderr, "%s: child %d\n", n, st); bad++; }
        sem_close(s); sem_unlink(n);
    }
    printf("bad=%d\n", bad); return bad != 0;
}
```

```sh
gcc -O2 -o /tmp/nolink /tmp/nolink.c
gcc -O2 -pthread -o /tmp/sem /tmp/sem.c && cp /tmp/sem <rootfs>/tmp/
prx login debian -- /tmp/sem                 # baseline: normal linkat path
/tmp/nolink prx login debian -- /tmp/sem     # fallback: linkat EPERM -> renameat2 path
```

Pass criteria: both runs must show `bad=0`, and the child processes must exit without `SIGBUS`.
To confirm the fallback path was really taken, check with `strace -f -e trace=linkat,renameat2 /tmp/nolink prx login debian -- /tmp/sem 2>&1 | grep -m3 -E 'linkat|renameat2'`
that `renameat2(..., RENAME_NOREPLACE) = 0` appears after `linkat ... = -1 EPERM` (strace also runs under the seccomp filter).
If `prx login` itself fails because it uses `link`, record the error, move the wrapper inside the container (`prx login debian -- /tmp/nolink /tmp/sem`), and try again.

### 2-3. Unset `PRX_PROOT_NODEREF` Path with Upstream proot (`prx:969`, `prx:1161`, `src/shim/exec.h`)

Background: only Termux's proot supports the `-b host:guest!` bind syntax (a bind that does not follow symbolic links). Before v2, `!` was always added,
which broke all user binds on upstream proot. Now `prx` passes `PRX_PROOT_NODEREF=1` only when `proot --help` shows `guest_location!` or `! character`,
and the shim adds `!` only in that case. The Android device has only Termux proot, so the unset path could not be checked there.

```sh
proot --help 2>&1 | grep -nE 'guest_location!|! character'   # upstream should print nothing
mkdir -p /tmp/prxb && echo hello > /tmp/prxb/f
# target to force the proot fallback: a static binary, or a name in PRX_PROOT_FORCE (see the PRX_PROOT_FORCE entry in the man page)
prx login debian -b /tmp/prxb:/mnt/prxb -e PRX_PROOT_FORCE=cat -- cat /mnt/prxb/f
# check the proot args: read argv from /proc while sleep runs under proot
prx login debian -b /tmp/prxb:/mnt/prxb -e PRX_PROOT_FORCE=sleep -- sleep 5 &
sleep 2; for p in $(pgrep -x proot); do tr '\0' ' ' < /proc/$p/cmdline; echo; done
```

Pass criteria: `hello` is printed, and the proot argv must contain `-b /tmp/prxb:/mnt/prxb` without `!`
(if there is no proot process, the fallback did not run; record that).
`prx login debian -- env | grep PRX_PROOT_NODEREF` must also print nothing.

## 3. When Finished

- Record the results (kernel, glibc, and proot versions; pass/fail per item with a few lines of output) in the "Results" section at the end of this document, then commit and push.
- For a failed item, investigate the cause and make a separate fix commit. After the fix, `bash tests/smoke.sh` must show no `not ok`.

## Results

Environment: Ubuntu, kernel `7.0.0-44-generic`, host glibc 2.43, proot `5.4.0-3` (Ubuntu package, upstream).
rootfs: Debian trixie LXC `20261118_05:24`, sha256 `93f62a2e324d1a7e8514a12738f48d1461fdf6bf07ff244846648ada5b1a783a`, guest glibc 2.41.

Differences from the document:
- Plain `make` only prints usage. The shim is built by `prx build`.
- `bash tests/smoke.sh` gives 79 `ok` and 0 `not ok`. Termux (Android) gives 73, so the test count differs by environment. Pass is judged by 0 `not ok`.
- The rootfs path is `~/.local/share/prx/rootfs/debian`.
- Ubuntu coreutils is a Rust multicall binary (`/usr/lib/cargo/bin/coreutils/cat`), so running `cat` through proot on the host gives
  `Security violation: Requested utility 'cat' does not match executable name`. Inside the rootfs (GNU coreutils) this does not apply.

### 2-1 openat2: pass

```
hostname       resolve=0x8 -> OK (want OK)
../etc/hostname resolve=0x8 -> Invalid cross-device link (want EXDEV)
hostname       resolve=0x10 -> OK (want OK)
/hostname      resolve=0x10 -> No such file or directory (want ENOENT)
/etc/hostname  resolve=0 -> OK (want OK)
```

### 2-2 sem_open fallback: pass

- Normal run and `nolink` wrapper run both give `bad=0`, exit code 0, no SIGBUS. The wrapper did not break `prx login` itself.
- strace: `linkat(...) = -1 EPERM` followed by `renameat2(..., RENAME_NOREPLACE) = 0`. Totals:
  linkat EPERM 600 times, renameat2 success 300 times, renameat2 `EEXIST` 300 times (duplicate creation confirmed), `link(2)` 0 times.

### 2-3 Upstream proot / `PRX_PROOT_NODEREF`: pass (conditional), 1 separate issue

- Contrary to the document's assumption, upstream proot 5.4.0 `--help` also has `! character: -b *host_path*:*guest_location!*.`
  So with the real proot, `PRX_PROOT_NODEREF=1` is set and argv contains `-b /tmp/prxb:/mnt/prxb!` (correct behavior).
- The unset path was checked with a wrapper set as `PRX_PROOT` that removes only that line from `--help`:
  `hello` printed, argv `-b /tmp/prxb:/mnt/prxb` (no `!`), and no `PRX_PROOT_NODEREF` in the guest env.
- Separate issue: on this host, when proot's seccomp acceleration is on, every proot fallback silently ends with `rc=255`
  (`PRX_PROOT_FORCE=true -- true` also fails). Even `proot -r <rootfs> /usr/bin/cat /etc/hostname` without prx gives `rc=255`,
  and binding without `-r` loses path translation. With `PROOT_NO_SECCOMP=1` everything works.
  This looks like a combination issue of proot 5.4.0 with kernel 7.0 (or glibc 2.43), not a prx bug. All the 2-3 checks above were run with `-e PROOT_NO_SECCOMP=1`.

### Extra: proot fallback per seccomp option

Command: `prx login debian -b /tmp/prxb:/mnt/prxb -e PRX_PROOT_FORCE=cat [option] -- cat /mnt/prxb/f`

| Option | Result |
|---|---|
| Host env `PRX_SECCOMP=1` (same as default) | `rc=255`, no output |
| `--no-seccomp` | `rc=255` |
| Host env `PRX_SECCOMP=0` | `rc=255` |
| Guest env `-e PRX_SECCOMP=1` | `rc=255` |
| Host env `PROOT_NO_SECCOMP=1` | `rc=255` (prx does not pass it to the guest) |
| `-e PROOT_NO_SECCOMP=1` (together with `PRX_SECCOMP=1`) | `hello`, `rc=0` |

- `PRX_SECCOMP` being 0 or 1 is unrelated to this failure. prx's own seccomp bypass is not the cause.
- The cause is proot's seccomp acceleration. The only way to turn it off is `-e PROOT_NO_SECCOMP=1`. A host env variable does not reach proot.
- prx is meant for Termux, so this desktop issue is not fixed here. It is only recorded.
