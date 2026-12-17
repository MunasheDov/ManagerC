/*
 * src/mc_diag.c — Crash & force-close stacktrace handler + Spall flush.
 */
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "mc_diag.h"
#include "mc_prof.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <direct.h>

static char g_app_name[64]    = "managerc";
static char g_crash_path[512] = "managerc_last_crash.txt";
static char g_ctx_str[256]    = "";

static void mkdir_p_win(const char *path) {
    char tmp[512];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof(tmp)) return;
    memcpy(tmp, path, n + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/' || *p == '\\') {
            if (p > tmp && p[-1] == ':') continue;
            char saved = *p;
            *p = '\0';
            _mkdir(tmp);
            *p = saved;
        }
    }
    _mkdir(tmp);
}

static LONG WINAPI mc_win_exception_filter(EXCEPTION_POINTERS *ep) {
    mc_prof_emergency_flush();

    void *frames[48];
    USHORT nframes = CaptureStackBackTrace(0, 48, frames, NULL);
    DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
    const char *zone = mc_prof_current_zone();
    const char *ppath = mc_prof_path();

    FILE *outs[2];
    outs[0] = stderr;
    outs[1] = fopen(g_crash_path, "wb");

    for (int i = 0; i < 2; i++) {
        FILE *f = outs[i];
        if (!f) continue;
        fprintf(f, "\n=== %s EXCEPTION 0x%08lx ===\n", g_app_name, (unsigned long)code);
        if (zone && zone[0]) fprintf(f, "Active zone: %s\n", zone);
        if (g_ctx_str[0])    fprintf(f, "Context:     %s\n", g_ctx_str);
        if (ppath && ppath[0]) fprintf(f, "Spall trace: %s\n", ppath);
        fprintf(f, "--- Raw stack frames ---\n");
        for (USHORT k = 0; k < nframes; k++) {
            fprintf(f, "  #%02u: %p\n", (unsigned)k, frames[k]);
        }
        fprintf(f, "--- End stacktrace (%u frames) ---\n", (unsigned)nframes);
        fflush(f);
    }
    if (outs[1]) fclose(outs[1]);
    return EXCEPTION_EXECUTE_HANDLER;
}

void mc_diag_install(const char *app_name) {
    if (app_name && app_name[0]) {
        snprintf(g_app_name, sizeof(g_app_name), "%s", app_name);
    }
    const char *base = getenv("LOCALAPPDATA");
    if (!base || !base[0]) base = getenv("TEMP");
    if (base && base[0]) {
        char dir[480];
        snprintf(dir, sizeof(dir), "%s\\managerc", base);
        mkdir_p_win(dir);
        snprintf(g_crash_path, sizeof(g_crash_path), "%s\\last_crash.txt", dir);
    }
    SetUnhandledExceptionFilter(mc_win_exception_filter);
}

void mc_diag_set_context(const char *ctx_str) {
    if (!ctx_str) { g_ctx_str[0] = '\0'; return; }
    snprintf(g_ctx_str, sizeof(g_ctx_str), "%s", ctx_str);
}

#else /* POSIX / Linux */

#include <execinfo.h>
#include <fcntl.h>
#include <link.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static char g_app_name[64]  = "managerc";
static char g_crash_path[512] = "/tmp/managerc_last_crash.txt";
static char g_ctx_str[256]  = "";
static uint8_t g_altstack[64 * 1024];
static volatile sig_atomic_t g_in_handler = 0;

static void write_str(int fd, const char *s) {
    if (fd < 0 || !s) return;
    size_t n = 0;
    while (s[n]) n++;
    while (n > 0) {
        ssize_t w = write(fd, s, n);
        if (w <= 0) break;
        s += w;
        n -= (size_t)w;
    }
}

static const char *sig_name(int sig) {
    switch (sig) {
        case SIGSEGV: return "SIGSEGV (segmentation fault)";
        case SIGABRT: return "SIGABRT (abort)";
        case SIGFPE:  return "SIGFPE (arithmetic exception)";
        case SIGILL:  return "SIGILL (illegal instruction)";
        case SIGBUS:  return "SIGBUS (bus error)";
        case SIGTERM: return "SIGTERM (terminated)";
        case SIGINT:  return "SIGINT (interrupted)";
        case SIGQUIT: return "SIGQUIT (quit)";
        case SIGUSR1: return "SIGUSR1 (live stack dump)";
        default:      return "SIGNAL";
    }
}

static void format_hex_buf(uint64_t v, char out[20]) {
    static const char hex[] = "0123456789abcdef";
    out[0] = '0';
    out[1] = 'x';
    int pos = 2;
    int started = 0;
    for (int shift = 60; shift >= 0; shift -= 4) {
        int d = (int)((v >> shift) & 0xF);
        if (d || started || shift == 0) {
            out[pos++] = hex[d];
            started = 1;
        }
    }
    out[pos] = '\0';
}

/* addr2line's /proc/self/exe is addr2line, not the waiting process.
 * The main ELF image comes first; its load bias is zero for non-PIE. */
static char g_exe[64];
static uintptr_t g_bias;

static int main_image(struct dl_phdr_info *info, size_t size, void *data) {
    (void)size;
    (void)data;
    g_bias = info->dlpi_addr;
    return 1;
}

/* Best-effort addr2line resolution via fork+execvp (no malloc in parent). */
static void try_addr2line(int fd, void *const *frames, int nframes) {
    if (nframes <= 0) return;
    if (nframes > 32) nframes = 32;

    char addrs[32][20];
    char *argv[32 + 7];
    int ac = 0;
    argv[ac++] = (char *)"addr2line";
    argv[ac++] = (char *)"-e";
    argv[ac++] = g_exe;
    argv[ac++] = (char *)"-f";
    argv[ac++] = (char *)"-C";
    argv[ac++] = (char *)"-p";
    for (int i = 0; i < nframes; i++) {
        /* Subtract 1 from return address (except frame 0) to point inside call instruction. */
        uintptr_t pc = (uintptr_t)frames[i];
        if (i > 0 && pc > 0) pc -= 1;
        format_hex_buf(pc - g_bias, addrs[i]);
        argv[ac++] = addrs[i];
    }
    argv[ac] = NULL;

    pid_t pid = fork();
    if (pid == 0) {
        if (fd >= 0 && fd != STDOUT_FILENO) {
            dup2(fd, STDOUT_FILENO);
            dup2(fd, STDERR_FILENO);
        }
        execvp("addr2line", argv);
        _exit(127);
    } else if (pid > 0) {
        int status = 0;
        waitpid(pid, &status, 0);
    }
}

static void mc_diag_handler(int sig) {
    int is_live_dump = (sig == SIGUSR1);
    if (!is_live_dump) {
        if (g_in_handler) _exit(128 + sig);
        g_in_handler = 1;
    }

    /* Flush Spall profiler buffers so the trace up to this exact moment survives! */
    mc_prof_emergency_flush();

    void *frames[48];
    int nframes = backtrace(frames, 48);

    int fds[2];
    fds[0] = STDERR_FILENO;
    fds[1] = open(g_crash_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    const char *zone = mc_prof_current_zone();
    const char *ppath = mc_prof_path();

    for (int i = 0; i < 2; i++) {
        int fd = fds[i];
        if (fd < 0) continue;
        write_str(fd, "\n=== ");
        write_str(fd, g_app_name);
        write_str(fd, " ");
        write_str(fd, sig_name(sig));
        write_str(fd, " ===\n");
        if (zone && zone[0]) {
            write_str(fd, "Active zone: ");
            write_str(fd, zone);
            write_str(fd, "\n");
        }
        if (g_ctx_str[0]) {
            write_str(fd, "Context:     ");
            write_str(fd, g_ctx_str);
            write_str(fd, "\n");
        }
        if (ppath && ppath[0]) {
            write_str(fd, "Spall trace: ");
            write_str(fd, ppath);
            write_str(fd, "\n");
        }
        write_str(fd, "--- Raw stack frames ---\n");
        backtrace_symbols_fd(frames, nframes, fd);
        write_str(fd, "--- Resolved (addr2line) ---\n");
        try_addr2line(fd, frames, nframes);
        write_str(fd, "--- End stacktrace (");
        char count[20];
        format_hex_buf((uint64_t)nframes, count);
        write_str(fd, count);
        write_str(fd, " frames) ---\n");
    }

    if (fds[1] >= 0) close(fds[1]);

    if (!is_live_dump) {
        signal(sig, SIG_DFL);
        raise(sig);
        _exit(128 + sig);
    }
}

void mc_diag_install(const char *app_name) {
    snprintf(g_exe, sizeof(g_exe), "/proc/%ld/exe", (long)getpid());
    dl_iterate_phdr(main_image, NULL);
    if (app_name && app_name[0]) {
        snprintf(g_app_name, sizeof(g_app_name), "%s", app_name);
    }
    const char *home = getenv("HOME");
    if (home && home[0]) {
        char dir[480];
        snprintf(dir, sizeof(dir), "%s/.local/state/managerc", home);
        for (char *p = dir + 1; *p; p++) {
            if (*p != '/') continue;
            *p = 0;
            mkdir(dir, 0755);
            *p = '/';
        }
        mkdir(dir, 0755);
        snprintf(g_crash_path, sizeof(g_crash_path), "%s/last_crash.txt", dir);
    }

    /* Warm up backtrace() once so libgcc_s is already loaded before any crash. */
    void *warm[2];
    (void)backtrace(warm, 2);

    stack_t ss;
    memset(&ss, 0, sizeof(ss));
    ss.ss_sp = g_altstack;
    ss.ss_size = sizeof(g_altstack);
    ss.ss_flags = 0;
    sigaltstack(&ss, NULL);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = mc_diag_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_ONSTACK;

    const int sigs[] = { SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS, SIGTERM, SIGINT, SIGQUIT, SIGUSR1 };
    for (size_t i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++) {
        sigaction(sigs[i], &sa, NULL);
    }
}

void mc_diag_set_context(const char *ctx_str) {
    if (!ctx_str) {
        g_ctx_str[0] = '\0';
        return;
    }
    snprintf(g_ctx_str, sizeof(g_ctx_str), "%s", ctx_str);
}

#endif /* _WIN32 */
