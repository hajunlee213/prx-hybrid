# 데스크톱 Linux 검증 가이드 (2026-11-29)

hardening v2(`6379653`)의 수정 중 Android(Termux) 기기에서는 검증할 수 없었던 3가지를 데스크톱 Linux에서 확인한다.
이 문서만으로 작업할 수 있게 썼다. 폰 쪽 상세 기록(`~/docs/prx-hardening-v2-plan.md` 등)은 저장소 밖에 있어 랩탑에는 없다.

**상태: 완료 (2026-11-29).** 세 항목 모두 통과했다. 업스트림 proot 5.4.0도 `!` 바인드 문법을 지원해 `PRX_PROOT_NODEREF=1`이 정상이고,
커널 7.0 호스트의 proot seccomp 가속 실패(`rc=255`)는 prx 밖의 문제라 고치지 않고 `-e PROOT_NO_SECCOMP=1` 우회만 기록한다. 아래 "결과" 절 참고.

## 0. 작업 방식

- 사용자는 20달러 요금제다. 리드 세션은 계획·검토·커밋만 하고, 빌드·시험처럼 출력이 큰 일은
  `Agent`(`model: "haiku"`, `effort: "xhigh"`) 워커에 맡긴다. 워커 보고의 핵심 주장 1~2개는 리드가 직접 확인한다.
- 워커에게는 "커밋·푸시·`sudo make install` 금지, 결과는 간결하게"를 명시한다.
- 폰 전용 안전 규칙(`tx11*` 수정 금지, `ld-debian.so` comm 때문에 `pkill -f` 금지 등)은 랩탑과 무관하다.
  단 `pkill -f ld-` 같은 넓은 패턴은 여기서도 쓰지 않는다.

## 1. 준비

```sh
git clone https://github.com/hajunlee213/prx-hybrid.git && cd prx-hybrid
sudo apt install -y build-essential proot xz-utils   # 배포판에 맞게. proot는 3번 항목용 (업스트림 proot)
uname -r; ldd --version | head -1; proot --version 2>&1 | head -2   # 결과 기록
prx build && bash tests/smoke.sh                      # 폰(Termux) 73개, Ubuntu 랩탑 79개 통과 (`make` 단독은 사용법만 출력)
make install PREFIX="$HOME/.local"                    # 사용자 경로에만 설치
export PATH="$HOME/.local/bin:$PATH"
prx build
```

rootfs: glibc가 호스트보다 너무 낮으면 호스트에서 빌드한 시험 바이너리가 안 돌 수 있으므로 Debian trixie(glibc 2.41)를 권장한다.
LXC 이미지 목록(`https://images.linuxcontainers.org/images/debian/trixie/amd64/default/`)에서 최신 날짜 디렉터리의
`rootfs.tar.xz`와 `SHA256SUMS`를 받는다.

```sh
prx install debian rootfs.tar.xz --sha256 <HEX>
prx login debian -- cat /etc/os-release | head -2    # 동작 확인
```

모든 시험은 `prx help`/`man ./man/prx.1`의 실제 옵션 이름을 먼저 확인하고 돌린다(아래 명령은 설계 문서 기준).

## 2. 검증 항목

### 2-1. `openat2` `RESOLVE_BENEATH` / `RESOLVE_IN_ROOT` (`src/shim/fs_open.h:97-115`)

배경: 예전 shim은 `openat2(dfd, "rel", RESOLVE_BENEATH)`의 상대 경로를 호스트 절대경로로 바꿔 커널이 `EXDEV`를 냈다.
수정 후에는 `dfd != AT_FDCWD`이고 상대 경로이며 `RESOLVE_BENEATH`(0x08)나 `RESOLVE_IN_ROOT`(0x10)가 있으면 경로를 바꾸지 않는다.
폰에서는 seccomp가 `openat2`를 막아(ENOSYS, raw 호출은 SIGSYS) 확인하지 못했다.

시험 프로그램(`/tmp/oa2.c`, 호스트에서 동적 링크로 빌드해 rootfs의 `/tmp`에 복사):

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
    t(d, "hostname", 0x08, "OK");            /* BENEATH, 안쪽 */
    t(d, "../etc/hostname", 0x08, "EXDEV");  /* BENEATH, 밖으로 나감 */
    t(d, "hostname", 0x10, "OK");            /* IN_ROOT */
    t(d, "/hostname", 0x10, "ENOENT");       /* IN_ROOT: /는 dfd 기준 → /etc/hostname 아님 */
    t(AT_FDCWD, "/etc/hostname", 0, "OK");   /* 일반 경로 번역 회귀 확인 */
    return 0;
}
```

```sh
gcc -O2 -o /tmp/oa2 /tmp/oa2.c && cp /tmp/oa2 ~/.local/share/prx/rootfs/debian/tmp/   # rootfs 경로는 prx 설치 위치에 맞게
prx login debian -- /tmp/oa2
```

판정: 다섯 줄 모두 `want`와 같으면 통과. 첫 줄이 `EXDEV`면 수정이 동작하지 않는 것.
마지막 줄이 실패하면 일반 번역 회귀다. `/etc/hostname`이 rootfs에 없으면 다른 파일로 바꾼다.

### 2-2. `sem_open`의 `renameat2(RENAME_NOREPLACE)` 폴백 (`src/shim/glob_tmp.h:270-290`)

배경: shim의 `sem_open`은 32바이트 임시 파일을 `linkat`으로 공개한다. Android SELinux는 `linkat`을 `EACCES`/`EPERM`으로 막으므로,
그때 `renameat2(..., RENAME_NOREPLACE)`를 먼저 시도한다. `ENOSYS`/`EINVAL`이면 예전 `O_CREAT|O_EXCL` 경로로 간다.
폰에서는 `linkat`이 성공해 이 분기를 타지 않았고, 데스크톱도 그냥 두면 성공한다.
그래서 seccomp 필터로 `linkat`/`link`만 `EPERM`이 나게 해서 강제로 분기를 태운다(root 불필요).

래퍼(`/tmp/nolink.c`, x86_64 기준. aarch64면 `__NR_link`가 없으니 그 줄을 지운다):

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

시험 프로그램(`/tmp/sem.c`, rootfs `/tmp`에 복사, `-pthread`로 빌드):

```c
#include <fcntl.h>
#include <semaphore.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
int main(void) {
    char n[64]; int bad = 0;
    for (int i = 0; i < 300; i++) {                 /* 256슬롯 상한 제거도 같이 확인 */
        snprintf(n, sizeof n, "/prxsem%d", i);
        sem_t *s = sem_open(n, O_CREAT | O_EXCL, 0600, 1);
        if (s == SEM_FAILED) { perror(n); bad++; continue; }
        sem_t *s2 = sem_open(n, O_CREAT | O_EXCL, 0600, 1);   /* 중복은 EEXIST여야 함 */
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
prx login debian -- /tmp/sem                 # 기준: 일반 linkat 경로
/tmp/nolink prx login debian -- /tmp/sem     # 폴백: linkat EPERM → renameat2 경로
```

판정: 두 실행 모두 `bad=0`, 자식 프로세스가 `SIGBUS` 없이 끝나야 한다.
폴백 경로를 정말 탔는지는 `strace -f -e trace=linkat,renameat2 /tmp/nolink prx login debian -- /tmp/sem 2>&1 | grep -m3 -E 'linkat|renameat2'`로
`linkat ... = -1 EPERM` 다음에 `renameat2(..., RENAME_NOREPLACE) = 0`이 보이는지 확인한다(strace도 seccomp 필터 아래에서 돈다).
`prx login` 자체가 `link`를 써서 실패하면 그 오류를 기록하고, 래퍼를 컨테이너 안쪽(`prx login debian -- /tmp/nolink /tmp/sem`)으로 옮겨 다시 시도한다.

### 2-3. 업스트림 proot에서 `PRX_PROOT_NODEREF` 미설정 경로 (`prx:969`, `prx:1161`, `src/shim/exec.h`)

배경: Termux의 proot만 `-b host:guest!`(심볼릭 링크를 따라가지 않는 바인드) 문법을 지원한다. v2 전에는 `!`를 무조건 붙여
업스트림 proot에서 모든 사용자 바인드가 깨졌다. 지금은 `prx`가 `proot --help`에서 `guest_location!` 또는 `! character`를 찾을 때만
`PRX_PROOT_NODEREF=1`을 넘기고, shim은 그때만 `!`를 붙인다. 폰에는 Termux proot밖에 없어 미설정 경로를 확인하지 못했다.

```sh
proot --help 2>&1 | grep -nE 'guest_location!|! character'   # 업스트림이면 아무것도 안 나와야 함
mkdir -p /tmp/prxb && echo hello > /tmp/prxb/f
# proot 폴백을 강제할 대상: 정적 바이너리 또는 PRX_PROOT_FORCE에 넣은 이름 (man 페이지의 PRX_PROOT_FORCE 항목 참고)
prx login debian -b /tmp/prxb:/mnt/prxb -e PRX_PROOT_FORCE=cat -- cat /mnt/prxb/f
# proot 인자 확인: sleep을 proot로 돌리는 동안 /proc에서 argv를 읽는다
prx login debian -b /tmp/prxb:/mnt/prxb -e PRX_PROOT_FORCE=sleep -- sleep 5 &
sleep 2; for p in $(pgrep -x proot); do tr '\0' ' ' < /proc/$p/cmdline; echo; done
```

판정: `hello`가 출력되고, proot argv에 `-b /tmp/prxb:/mnt/prxb`가 `!` 없이 들어가야 한다(proot 프로세스가 없으면 폴백이 안 탄 것이니 기록).
`prx login debian -- env | grep PRX_PROOT_NODEREF`에도 아무것도 없어야 한다.

## 3. 끝나면

- 결과(커널·glibc·proot 버전, 항목별 통과/실패와 출력 몇 줄)를 이 문서 끝 "결과" 절에 적고 커밋·푸시한다.
- 실패한 항목은 원인을 조사해 수정 커밋을 따로 만든다. 고친 뒤 `bash tests/smoke.sh`에 `not ok`가 없어야 한다.
- 폰 세션은 `git pull` 후 이 결과를 `~/docs/prx-handoff-2026-11-29.md`에 반영한다.

## 결과

환경: Ubuntu, 커널 `7.0.0-44-generic`, 호스트 glibc 2.43, proot `5.4.0-3`(Ubuntu 패키지, 업스트림).
rootfs: Debian trixie LXC `20261118_05:24`, sha256 `93f62a2e324d1a7e8514a12738f48d1461fdf6bf07ff244846648ada5b1a783a`, 게스트 glibc 2.41.

문서와 실제의 차이:
- `make` 단독은 사용법만 출력한다. shim은 `prx build`가 빌드한다.
- `bash tests/smoke.sh`는 79개 `ok`, 0개 `not ok`. 폰(Termux)은 73개라 환경마다 시험 수가 다르다. 판정은 `not ok` 0개로 한다.
- rootfs 경로는 `~/.local/share/prx/rootfs/debian`.
- Ubuntu coreutils는 Rust 멀티콜(`/usr/lib/cargo/bin/coreutils/cat`)이라 호스트에서 proot로 `cat`을 돌리면
  `Security violation: Requested utility 'cat' does not match executable name`이 난다. rootfs 안(GNU coreutils)에서는 무관.

### 2-1 openat2: 통과

```
hostname       resolve=0x8 -> OK (want OK)
../etc/hostname resolve=0x8 -> Invalid cross-device link (want EXDEV)
hostname       resolve=0x10 -> OK (want OK)
/hostname      resolve=0x10 -> No such file or directory (want ENOENT)
/etc/hostname  resolve=0 -> OK (want OK)
```

### 2-2 sem_open 폴백: 통과

- 일반 실행, `nolink` 래퍼 실행 모두 `bad=0`, 종료 코드 0, SIGBUS 없음. 래퍼가 `prx login` 자체를 깨지 않았다.
- strace: `linkat(...) = -1 EPERM` 다음 `renameat2(..., RENAME_NOREPLACE) = 0`. 전체 집계는
  linkat EPERM 600회, renameat2 성공 300회, renameat2 `EEXIST` 300회(중복 생성 확인), `link(2)` 0회.

### 2-3 업스트림 proot / `PRX_PROOT_NODEREF`: 통과(조건부), 별도 문제 1건

- 문서 전제와 다르게 업스트림 proot 5.4.0의 `--help`에도 `! character: -b *host_path*:*guest_location!*.`가 있다.
  그래서 실제 proot로는 `PRX_PROOT_NODEREF=1`이 설정되고 argv에 `-b /tmp/prxb:/mnt/prxb!`가 들어간다(정상 동작).
- 미설정 경로는 `--help`에서 해당 줄만 지우는 래퍼를 `PRX_PROOT`로 지정해 확인했다:
  `hello` 출력, argv `-b /tmp/prxb:/mnt/prxb`(`!` 없음), 게스트 env에 `PRX_PROOT_NODEREF` 없음.
- 별도 문제: 이 호스트에서는 proot의 seccomp 가속이 켜져 있으면 proot 폴백이 전부 조용히 `rc=255`로 끝난다
  (`PRX_PROOT_FORCE=true -- true`도 실패). prx 없이 `proot -r <rootfs> /usr/bin/cat /etc/hostname`도 `rc=255`이고,
  `-r` 없이 바인드하면 경로 번역이 빠진다. `PROOT_NO_SECCOMP=1`이면 모두 정상이다.
  prx 버그가 아니라 proot 5.4.0과 커널 7.0(또는 glibc 2.43) 조합 문제로 보인다. 위 2-3 확인은 모두 `-e PROOT_NO_SECCOMP=1`로 했다.

### 추가: seccomp 옵션별 proot 폴백 (태블릿 세션 요청)

명령: `prx login debian -b /tmp/prxb:/mnt/prxb -e PRX_PROOT_FORCE=cat [옵션] -- cat /mnt/prxb/f`

| 옵션 | 결과 |
|---|---|
| 호스트 env `PRX_SECCOMP=1` (기본값과 같음) | `rc=255`, 출력 없음 |
| `--no-seccomp` | `rc=255` |
| 호스트 env `PRX_SECCOMP=0` | `rc=255` |
| 게스트 env `-e PRX_SECCOMP=1` | `rc=255` |
| 호스트 env `PROOT_NO_SECCOMP=1` | `rc=255` (prx가 게스트로 넘기지 않음) |
| `-e PROOT_NO_SECCOMP=1` (`PRX_SECCOMP=1`과 함께) | `hello`, `rc=0` |

- `PRX_SECCOMP`는 0이든 1이든 이 실패와 무관하다. prx 자체의 seccomp 우회는 원인이 아니다.
- 원인은 proot의 seccomp 가속이고, 끄는 방법은 `-e PROOT_NO_SECCOMP=1`뿐이다. 호스트 env로는 proot까지 전달되지 않는다.
- prx는 Termux용이라 이 랩탑 문제는 고치지 않는다. 기록만 남긴다.
