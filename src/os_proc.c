/*
 * src/os_proc.c — Safe subprocess execution.
 * Linux: fork + execvp + poll + pgid kill.
 * Windows: CreateProcessA + CreatePipe + PeekNamedPipe + Job Object kill.
 */
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "os_proc.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

static int64_t now_ms(void) {
    return (int64_t)GetTickCount64();
}

/* Append one argv token using Windows CommandLineToArgvW escaping rules. */
static int sb_append(char **buf, size_t *len, size_t *cap, const char *s, size_t n) {
    if (*len + n + 1 > *cap) {
        size_t ncap = *cap ? *cap : 256;
        while (ncap < *len + n + 1) ncap *= 2;
        char *nb = (char *)realloc(*buf, ncap);
        if (!nb) return 0;
        *buf = nb;
        *cap = ncap;
    }
    memcpy(*buf + *len, s, n);
    *len += n;
    (*buf)[*len] = '\0';
    return 1;
}

static int append_win_arg(char **buf, size_t *len, size_t *cap, const char *arg) {
    int need_quote = (!arg[0]);
    for (const char *p = arg; *p; p++) {
        if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\v' || *p == '"') {
            need_quote = 1;
            break;
        }
    }
    if (!need_quote) return sb_append(buf, len, cap, arg, strlen(arg));
    if (!sb_append(buf, len, cap, "\"", 1)) return 0;
    size_t bs = 0;
    for (const char *p = arg; *p; p++) {
        if (*p == '\\') {
            bs++;
        } else if (*p == '"') {
            for (size_t i = 0; i < bs * 2 + 1; i++)
                if (!sb_append(buf, len, cap, "\\", 1)) return 0;
            if (!sb_append(buf, len, cap, "\"", 1)) return 0;
            bs = 0;
        } else {
            for (size_t i = 0; i < bs; i++)
                if (!sb_append(buf, len, cap, "\\", 1)) return 0;
            bs = 0;
            if (!sb_append(buf, len, cap, p, 1)) return 0;
        }
    }
    for (size_t i = 0; i < bs * 2; i++)
        if (!sb_append(buf, len, cap, "\\", 1)) return 0;
    return sb_append(buf, len, cap, "\"", 1);
}

static char *build_cmdline(const char *const *argv) {
    char *buf = NULL;
    size_t len = 0, cap = 0;
    for (size_t i = 0; argv[i]; i++) {
        if (i > 0 && !sb_append(&buf, &len, &cap, " ", 1)) { free(buf); return NULL; }
        if (!append_win_arg(&buf, &len, &cap, argv[i])) { free(buf); return NULL; }
    }
    return buf;
}

/* Build a child environment block with GIT_TERMINAL_PROMPT=0 & GIT_OPTIONAL_LOCKS=0. */
static char *build_git_safe_env(void) {
    LPCH base = GetEnvironmentStringsA();
    if (!base) return NULL;
    size_t total = 0;
    for (const char *p = base; *p; ) {
        size_t n = strlen(p) + 1;
        total += n;
        p += n;
    }
    const char *e1 = "GIT_TERMINAL_PROMPT=0";
    const char *e2 = "GIT_OPTIONAL_LOCKS=0";
    size_t cap = total + strlen(e1) + 1 + strlen(e2) + 1 + 2;
    char *out = (char *)malloc(cap);
    if (!out) { FreeEnvironmentStringsA(base); return NULL; }
    char *w = out;
    for (const char *p = base; *p; ) {
        size_t n = strlen(p) + 1;
        if (_strnicmp(p, "GIT_TERMINAL_PROMPT=", 20) != 0 &&
            _strnicmp(p, "GIT_OPTIONAL_LOCKS=", 19) != 0) {
            memcpy(w, p, n);
            w += n;
        }
        p += n;
    }
    memcpy(w, e1, strlen(e1) + 1); w += strlen(e1) + 1;
    memcpy(w, e2, strlen(e2) + 1); w += strlen(e2) + 1;
    *w = '\0';
    FreeEnvironmentStringsA(base);
    return out;
}

typedef struct {
    HANDLE hProc;
    HANDLE hJob;
    HANDLE hRead;
} WinChild;

static int spawn_child_win(const char *const *argv, const OsProcOpts *opts, WinChild *out) {
    memset(out, 0, sizeof(*out));
    char *cmdline = build_cmdline(argv);
    if (!cmdline) return 0;

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hRead = NULL, hWrite = NULL;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
        free(cmdline);
        return 0;
    }
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    HANDLE hNulIn = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    HANDLE hNulErr = NULL;
    if (!opts || !opts->merge_stderr) {
        hNulErr = CreateFileA("NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    }

    STARTUPINFOA si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput  = (hNulIn != INVALID_HANDLE_VALUE) ? hNulIn : NULL;
    si.hStdOutput = hWrite;
    si.hStdError  = (opts && opts->merge_stderr) ? hWrite
                  : ((hNulErr && hNulErr != INVALID_HANDLE_VALUE) ? hNulErr : NULL);

    char *env_block = (opts && opts->git_safe_env) ? build_git_safe_env() : NULL;
    const char *cwd = (opts && opts->cwd && opts->cwd[0]) ? opts->cwd : NULL;

    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    BOOL ok = CreateProcessA(NULL, cmdline, NULL, NULL, TRUE,
                             CREATE_NO_WINDOW, env_block, cwd, &si, &pi);

    free(env_block);
    free(cmdline);
    CloseHandle(hWrite);
    if (hNulIn && hNulIn != INVALID_HANDLE_VALUE) CloseHandle(hNulIn);
    if (hNulErr && hNulErr != INVALID_HANDLE_VALUE) CloseHandle(hNulErr);

    if (!ok) {
        CloseHandle(hRead);
        return 0;
    }
    CloseHandle(pi.hThread);

    HANDLE hJob = CreateJobObjectA(NULL, NULL);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli;
        memset(&jeli, 0, sizeof(jeli));
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
        AssignProcessToJobObject(hJob, pi.hProcess);
    }

    out->hProc = pi.hProcess;
    out->hJob  = hJob;
    out->hRead = hRead;
    return 1;
}

static int reap_child_win(WinChild *c, int force_kill) {
    if (c->hRead) { CloseHandle(c->hRead); c->hRead = NULL; }
    if (force_kill) {
        if (c->hJob) { CloseHandle(c->hJob); c->hJob = NULL; }
        TerminateProcess(c->hProc, 1);
    }
    WaitForSingleObject(c->hProc, force_kill ? 2000 : INFINITE);
    DWORD code = 1;
    int rc = -1;
    if (!force_kill && GetExitCodeProcess(c->hProc, &code)) {
        rc = (int)code;
    }
    CloseHandle(c->hProc); c->hProc = NULL;
    if (c->hJob) { CloseHandle(c->hJob); c->hJob = NULL; }
    return rc;
}

int os_proc_run(const char *const *argv, const OsProcOpts *opts, OsProcResult *res) {
    memset(res, 0, sizeof(*res));
    res->exit_code = -1;
    if (!argv || !argv[0]) return 0;

    int timeout_ms   = (opts && opts->timeout_ms > 0) ? opts->timeout_ms : 15000;
    size_t max_bytes = (opts && opts->max_bytes > 0)  ? opts->max_bytes  : (8u * 1024u * 1024u);
    const McCancel *cancel = opts ? opts->cancel_flag : NULL;

    WinChild ch;
    if (!spawn_child_win(argv, opts, &ch)) return 0;

    size_t cap = 4096;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        reap_child_win(&ch, 1);
        return 0;
    }
    size_t len = 0;
    int64_t deadline = now_ms() + timeout_ms;
    int killed = 0;

    for (;;) {
        if (mc_cancelled(cancel)) { res->cancelled = 1; killed = 1; break; }
        int64_t rem = deadline - now_ms();
        if (rem <= 0) { res->timed_out = 1; killed = 1; break; }

        DWORD avail = 0;
        if (!PeekNamedPipe(ch.hRead, NULL, 0, NULL, &avail, NULL)) {
            break; /* pipe closed / EOF */
        }
        if (avail > 0) {
            char tmp[8192];
            DWORD want = (avail < sizeof(tmp)) ? avail : (DWORD)sizeof(tmp);
            DWORD got = 0;
            if (!ReadFile(ch.hRead, tmp, want, &got, NULL) || got == 0) break;
            size_t to_copy = (size_t)got;
            if (len + to_copy > max_bytes) {
                to_copy = (max_bytes > len) ? (max_bytes - len) : 0;
                res->truncated = 1;
            }
            if (to_copy > 0) {
                if (len + to_copy + 1 > cap) {
                    size_t ncap = cap;
                    while (ncap < len + to_copy + 1) ncap *= 2;
                    char *nb = (char *)realloc(buf, ncap);
                    if (!nb) { killed = 1; break; }
                    buf = nb;
                    cap = ncap;
                }
                memcpy(buf + len, tmp, to_copy);
                len += to_copy;
            }
            if (res->truncated) { killed = 1; break; }
        } else {
            DWORD wait_ms = (rem > 10) ? 10 : (DWORD)rem;
            if (WaitForSingleObject(ch.hProc, wait_ms) == WAIT_OBJECT_0) {
                /* Process exited: drain any remaining buffered pipe bytes */
                for (;;) {
                    DWORD a2 = 0;
                    if (!PeekNamedPipe(ch.hRead, NULL, 0, NULL, &a2, NULL) || a2 == 0) break;
                    char tmp[8192];
                    DWORD want = (a2 < sizeof(tmp)) ? a2 : (DWORD)sizeof(tmp);
                    DWORD got = 0;
                    if (!ReadFile(ch.hRead, tmp, want, &got, NULL) || got == 0) break;
                    size_t to_copy = (size_t)got;
                    if (len + to_copy > max_bytes) {
                        to_copy = (max_bytes > len) ? (max_bytes - len) : 0;
                        res->truncated = 1;
                    }
                    if (to_copy > 0) {
                        if (len + to_copy + 1 > cap) {
                            size_t ncap = cap;
                            while (ncap < len + to_copy + 1) ncap *= 2;
                            char *nb = (char *)realloc(buf, ncap);
                            if (!nb) { killed = 1; break; }
                            buf = nb;
                            cap = ncap;
                        }
                        memcpy(buf + len, tmp, to_copy);
                        len += to_copy;
                    }
                    if (res->truncated) break;
                }
                break;
            }
        }
    }

    res->exit_code = reap_child_win(&ch, killed);
    buf[len] = '\0';
    res->out = buf;
    res->len = len;
    return 1;
}

void os_proc_free(OsProcResult *res) {
    if (!res) return;
    free(res->out);
    memset(res, 0, sizeof(*res));
    res->exit_code = -1;
}

int os_proc_run_lines(const char *const *argv, const OsProcOpts *opts,
                      OsProcLineFn on_line, void *ctx, int *out_exit_code) {
    if (out_exit_code) *out_exit_code = -1;
    if (!argv || !argv[0]) return 0;

    int timeout_ms = (opts && opts->timeout_ms > 0) ? opts->timeout_ms : 600000;
    const McCancel *cancel = opts ? opts->cancel_flag : NULL;

    WinChild ch;
    if (!spawn_child_win(argv, opts, &ch)) return 0;

    char lbuf[4096];
    size_t llen = 0;
    int64_t deadline = now_ms() + timeout_ms;
    int killed = 0;

    for (;;) {
        if (mc_cancelled(cancel)) { killed = 1; break; }
        int64_t rem = deadline - now_ms();
        if (rem <= 0) { killed = 1; break; }

        DWORD avail = 0;
        if (!PeekNamedPipe(ch.hRead, NULL, 0, NULL, &avail, NULL)) {
            if (llen > 0) {
                if (lbuf[llen - 1] == '\r') llen--;
                lbuf[llen] = '\0';
                if (on_line) on_line(lbuf, llen, ctx);
                llen = 0;
            }
            break;
        }
        if (avail > 0) {
            char tmp[4096];
            DWORD want = (avail < sizeof(tmp)) ? avail : (DWORD)sizeof(tmp);
            DWORD got = 0;
            if (!ReadFile(ch.hRead, tmp, want, &got, NULL) || got == 0) break;
            for (DWORD i = 0; i < got; i++) {
                char c = tmp[i];
                if (c == '\n') {
                    if (llen > 0 && lbuf[llen - 1] == '\r') llen--;
                    lbuf[llen] = '\0';
                    if (on_line) on_line(lbuf, llen, ctx);
                    llen = 0;
                } else if (llen + 1 < sizeof(lbuf)) {
                    lbuf[llen++] = c;
                }
            }
        } else {
            DWORD wait_ms = (rem > 10) ? 10 : (DWORD)rem;
            if (WaitForSingleObject(ch.hProc, wait_ms) == WAIT_OBJECT_0) {
                for (;;) {
                    DWORD a2 = 0;
                    if (!PeekNamedPipe(ch.hRead, NULL, 0, NULL, &a2, NULL) || a2 == 0) break;
                    char tmp[4096];
                    DWORD want = (a2 < sizeof(tmp)) ? a2 : (DWORD)sizeof(tmp);
                    DWORD got = 0;
                    if (!ReadFile(ch.hRead, tmp, want, &got, NULL) || got == 0) break;
                    for (DWORD i = 0; i < got; i++) {
                        char c = tmp[i];
                        if (c == '\n') {
                            if (llen > 0 && lbuf[llen - 1] == '\r') llen--;
                            lbuf[llen] = '\0';
                            if (on_line) on_line(lbuf, llen, ctx);
                            llen = 0;
                        } else if (llen + 1 < sizeof(lbuf)) {
                            lbuf[llen++] = c;
                        }
                    }
                }
                if (llen > 0) {
                    if (lbuf[llen - 1] == '\r') llen--;
                    lbuf[llen] = '\0';
                    if (on_line) on_line(lbuf, llen, ctx);
                    llen = 0;
                }
                break;
            }
        }
    }

    int rc = reap_child_win(&ch, killed);
    if (out_exit_code) *out_exit_code = rc;
    return 1;
}

int os_proc_launch_detached(const char *const *argv, const char *raw_win_cmdline, const char *cwd) {
    char *cmdline = NULL;
    if (raw_win_cmdline && raw_win_cmdline[0]) {
        size_t n = strlen(raw_win_cmdline) + 1;
        cmdline = (char *)malloc(n);
        if (!cmdline) return 0;
        memcpy(cmdline, raw_win_cmdline, n);
    } else {
        if (!argv || !argv[0]) return 0;
        cmdline = build_cmdline(argv);
        if (!cmdline) return 0;
    }

    STARTUPINFOA si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));

    const char *dir = (cwd && cwd[0]) ? cwd : NULL;
    DWORD flags = CREATE_NO_WINDOW | CREATE_BREAKAWAY_FROM_JOB;
    BOOL ok = CreateProcessA(NULL, cmdline, NULL, NULL, FALSE, flags, NULL, dir, &si, &pi);
    if (!ok) {
        /* Some job objects forbid CREATE_BREAKAWAY_FROM_JOB; retry without it. */
        ok = CreateProcessA(NULL, cmdline, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, dir, &si, &pi);
    }
    free(cmdline);
    if (!ok) return 0;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}

#else /* POSIX / Linux */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
}

static void kill_pgid(pid_t pid) {
    if (pid <= 0) return;
    kill(-pid, SIGKILL);
    kill(pid, SIGKILL);
}

static pid_t spawn_child(const char *const *argv, const OsProcOpts *opts, int *out_read_fd) {
    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC) != 0) return -1;

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }

    if (pid == 0) {
        /* Child process: own process group so parent can kill entire subtree cleanly. */
        setpgid(0, 0);
        close(pipefd[0]);

        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            if (!opts || !opts->merge_stderr) dup2(devnull, STDERR_FILENO);
            if (devnull > 2) close(devnull);
        }
        dup2(pipefd[1], STDOUT_FILENO);
        if (opts && opts->merge_stderr) dup2(pipefd[1], STDERR_FILENO);
        if (pipefd[1] > 2) close(pipefd[1]);

        if (opts && opts->cwd && opts->cwd[0]) {
            if (chdir(opts->cwd) != 0) _exit(126);
        }
        if (opts && opts->git_safe_env) {
            setenv("GIT_TERMINAL_PROMPT", "0", 1);
            setenv("GIT_OPTIONAL_LOCKS", "0", 1);
        }

        /* Reset default signal dispositions for child. */
        signal(SIGPIPE, SIG_DFL);
        signal(SIGINT,  SIG_DFL);
        signal(SIGTERM, SIG_DFL);

        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }

    /* Parent */
    setpgid(pid, pid); /* race-safe pgid setup */
    close(pipefd[1]);
    int flags = fcntl(pipefd[0], F_GETFL, 0);
    if (flags >= 0) fcntl(pipefd[0], F_SETFL, flags | O_NONBLOCK);
    *out_read_fd = pipefd[0];
    return pid;
}

static int reap_child(pid_t pid, int force_kill) {
    if (force_kill) kill_pgid(pid);
    int status = 0;
    for (;;) {
        pid_t r = waitpid(pid, &status, 0);
        if (r < 0 && errno == EINTR) continue;
        break;
    }
    if (!force_kill && WIFEXITED(status)) return WEXITSTATUS(status);
    return -1;
}

int os_proc_run(const char *const *argv, const OsProcOpts *opts, OsProcResult *res) {
    memset(res, 0, sizeof(*res));
    res->exit_code = -1;
    if (!argv || !argv[0]) return 0;

    int timeout_ms   = (opts && opts->timeout_ms > 0) ? opts->timeout_ms : 15000;
    size_t max_bytes = (opts && opts->max_bytes > 0)  ? opts->max_bytes  : (8u * 1024u * 1024u);
    const McCancel *cancel = opts ? opts->cancel_flag : NULL;

    int rfd = -1;
    pid_t pid = spawn_child(argv, opts, &rfd);
    if (pid < 0) return 0;

    size_t cap = 4096;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        close(rfd);
        reap_child(pid, 1);
        return 0;
    }
    size_t len = 0;
    int64_t deadline = now_ms() + timeout_ms;
    int killed = 0;

    for (;;) {
        if (mc_cancelled(cancel)) {
            res->cancelled = 1;
            killed = 1;
            break;
        }
        int64_t rem = deadline - now_ms();
        if (rem <= 0) {
            res->timed_out = 1;
            killed = 1;
            break;
        }
        int poll_ms = (rem > 50) ? 50 : (int)rem;
        struct pollfd pfd;
        pfd.fd = rfd;
        pfd.events = POLLIN | POLLHUP | POLLERR;
        pfd.revents = 0;

        int pr = poll(&pfd, 1, poll_ms);
        if (pr < 0) {
            if (errno == EINTR) continue;
            killed = 1;
            break;
        }
        if (pr == 0) continue;

        if (pfd.revents & (POLLIN | POLLHUP | POLLERR)) {
            char tmp[8192];
            ssize_t n = read(rfd, tmp, sizeof(tmp));
            if (n > 0) {
                size_t to_copy = (size_t)n;
                if (len + to_copy > max_bytes) {
                    to_copy = (max_bytes > len) ? (max_bytes - len) : 0;
                    res->truncated = 1;
                }
                if (to_copy > 0) {
                    if (len + to_copy + 1 > cap) {
                        size_t ncap = cap;
                        while (ncap < len + to_copy + 1) ncap *= 2;
                        char *nb = (char *)realloc(buf, ncap);
                        if (!nb) {
                            killed = 1;
                            break;
                        }
                        buf = nb;
                        cap = ncap;
                    }
                    memcpy(buf + len, tmp, to_copy);
                    len += to_copy;
                }
                if (res->truncated) {
                    killed = 1;
                    break;
                }
            } else if (n == 0) {
                break; /* EOF */
            } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                break;
            }
        }
    }

    close(rfd);
    res->exit_code = reap_child(pid, killed);
    buf[len] = '\0';
    res->out = buf;
    res->len = len;
    return 1;
}

void os_proc_free(OsProcResult *res) {
    if (!res) return;
    free(res->out);
    memset(res, 0, sizeof(*res));
    res->exit_code = -1;
}

int os_proc_run_lines(const char *const *argv, const OsProcOpts *opts,
                      OsProcLineFn on_line, void *ctx, int *out_exit_code) {
    if (out_exit_code) *out_exit_code = -1;
    if (!argv || !argv[0]) return 0;

    int timeout_ms = (opts && opts->timeout_ms > 0) ? opts->timeout_ms : 600000; /* 10 min default for introspect */
    const McCancel *cancel = opts ? opts->cancel_flag : NULL;

    int rfd = -1;
    pid_t pid = spawn_child(argv, opts, &rfd);
    if (pid < 0) return 0;

    char lbuf[4096];
    size_t llen = 0;
    int64_t deadline = now_ms() + timeout_ms;
    int killed = 0;

    for (;;) {
        if (mc_cancelled(cancel)) {
            killed = 1;
            break;
        }
        int64_t rem = deadline - now_ms();
        if (rem <= 0) {
            killed = 1;
            break;
        }
        int poll_ms = (rem > 50) ? 50 : (int)rem;
        struct pollfd pfd;
        pfd.fd = rfd;
        pfd.events = POLLIN | POLLHUP | POLLERR;
        pfd.revents = 0;

        int pr = poll(&pfd, 1, poll_ms);
        if (pr < 0) {
            if (errno == EINTR) continue;
            killed = 1;
            break;
        }
        if (pr == 0) continue;

        if (pfd.revents & (POLLIN | POLLHUP | POLLERR)) {
            char tmp[4096];
            ssize_t n = read(rfd, tmp, sizeof(tmp));
            if (n > 0) {
                for (ssize_t i = 0; i < n; i++) {
                    char c = tmp[i];
                    if (c == '\n') {
                        if (llen > 0 && lbuf[llen - 1] == '\r') llen--;
                        lbuf[llen] = '\0';
                        if (on_line) on_line(lbuf, llen, ctx);
                        llen = 0;
                    } else if (llen + 1 < sizeof(lbuf)) {
                        lbuf[llen++] = c;
                    }
                }
            } else if (n == 0) {
                if (llen > 0) {
                    if (lbuf[llen - 1] == '\r') llen--;
                    lbuf[llen] = '\0';
                    if (on_line) on_line(lbuf, llen, ctx);
                }
                break;
            } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                break;
            }
        }
    }

    close(rfd);
    int rc = reap_child(pid, killed);
    if (out_exit_code) *out_exit_code = rc;
    return 1;
}

int os_proc_launch_detached(const char *const *argv, const char *raw_win_cmdline, const char *cwd) {
    (void)raw_win_cmdline;
    if (!argv || !argv[0]) return 0;
    pid_t pid = fork();
    if (pid < 0) return 0;
    if (pid == 0) {
        setsid();
        pid_t gpid = fork();
        if (gpid < 0) _exit(127);
        if (gpid > 0) _exit(0);
        if (cwd && cwd[0]) {
            if (chdir(cwd) != 0) { /* ignore, continue in inherited cwd */ }
        }
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) close(devnull);
        }
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return 1;
}

#endif /* _WIN32 */
