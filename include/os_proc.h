#ifndef MANAGERC_OS_PROC_H
#define MANAGERC_OS_PROC_H

/*
 * include/os_proc.h — Safe subprocess execution (fork + execvp + poll + pgid kill).
 *
 * Replaces all popen()/system() calls:
 *  - Direct argv[] (no /bin/sh -c, no shell quoting, no 110 KB cmdlines)
 *  - Hard timeout_ms and max_bytes output cap
 *  - Optional atomic cancel_flag -> kills child process group immediately
 *  - Optional git_safe_env -> injects GIT_TERMINAL_PROMPT=0 & GIT_OPTIONAL_LOCKS=0
 */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** A job owns this flag until its completion has been delivered. */
typedef struct McCancel { int requested; } McCancel;
static inline int mc_cancelled(const McCancel *c) {
    return c && __atomic_load_n(&c->requested, __ATOMIC_RELAXED);
}
static inline void mc_cancel_set(McCancel *c, int value) {
    __atomic_store_n(&c->requested, value, __ATOMIC_RELAXED);
}

typedef struct OsProcOpts {
    const char *cwd;            /* NULL = inherit current working directory */
    int         timeout_ms;     /* <= 0 means default 15000 ms */
    size_t      max_bytes;      /* 0 means default 8 MB */
    int         git_safe_env;   /* 1 = set GIT_TERMINAL_PROMPT=0 & GIT_OPTIONAL_LOCKS=0 */
    int         merge_stderr;   /* 0 = redirect stderr to /dev/null; 1 = merge into stdout */
    const McCancel *cancel_flag; /* non-NULL: if cancelled, kill(-pgid, SIGKILL) */
} OsProcOpts;

typedef struct OsProcResult {
    char  *out;        /* NUL-terminated stdout buffer (malloc'd; free with os_proc_free) */
    size_t len;        /* bytes captured */
    int    exit_code;  /* 0..255 if exited normally, -1 if killed/timed_out/error */
    int    timed_out;  /* 1 if killed due to timeout_ms */
    int    cancelled;  /* 1 if killed due to cancel_flag */
    int    truncated;  /* 1 if output exceeded max_bytes */
} OsProcResult;

/* Run argv[0..] and capture stdout up to max_bytes. Returns 1 on launch, 0 on fork/pipe error. */
int  os_proc_run(const char *const *argv, const OsProcOpts *opts, OsProcResult *res);
void os_proc_free(OsProcResult *res);

/* Streaming line-by-line variant (does not buffer whole output; great for progress parsers). */
typedef void (*OsProcLineFn)(const char *line, size_t len, void *ctx);
int os_proc_run_lines(const char *const *argv, const OsProcOpts *opts,
                      OsProcLineFn on_line, void *ctx, int *out_exit_code);

/* Launch a detached background process that outlives this process (e.g. post-update relaunch).
   On Windows, if raw_win_cmdline is non-NULL, it is passed directly to CreateProcessA; otherwise
   argv[] is quoted. On POSIX, argv[] is execvp'd in a new session (double-fork + setsid).
   Returns 1 on launch, 0 on failure. */
int os_proc_launch_detached(const char *const *argv, const char *raw_win_cmdline, const char *cwd);

#ifdef __cplusplus
}
#endif

#endif /* MANAGERC_OS_PROC_H */
