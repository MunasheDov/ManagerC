/*
 * src/os_proc.c — Safe subprocess execution via fork + execvp + poll + pgid kill.
 */
#define _GNU_SOURCE
#include "os_proc.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    const volatile int *cancel = opts ? opts->cancel_flag : NULL;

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
        if (cancel && *cancel) {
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
    const volatile int *cancel = opts ? opts->cancel_flag : NULL;

    int rfd = -1;
    pid_t pid = spawn_child(argv, opts, &rfd);
    if (pid < 0) return 0;

    char lbuf[4096];
    size_t llen = 0;
    int64_t deadline = now_ms() + timeout_ms;
    int killed = 0;

    for (;;) {
        if (cancel && *cancel) {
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
