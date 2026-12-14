#ifndef MANAGERC_DIAG_H
#define MANAGERC_DIAG_H

/*
 * include/mc_diag.h — Zero-dependency crash & force-close stacktrace handler.
 *
 * Installs sigaltstack + handlers for:
 *   - Crash signals: SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS
 *   - Force-close/hang signals: SIGTERM, SIGINT, SIGQUIT
 *   - Live stack dump (no exit): SIGUSR1
 *
 * Writes async-signal-safe backtrace + active MC_PROF_SCOPE zone + best-effort
 * addr2line file:line resolution to both stderr and
 * ~/.local/state/managerc/last_crash.txt, and flushes Spall profiler buffers.
 */

#ifdef __cplusplus
extern "C" {
#endif

void mc_diag_install(const char *app_name);
void mc_diag_set_context(const char *ctx_str); /* e.g. current view/project */

#ifdef __cplusplus
}
#endif

#endif /* MANAGERC_DIAG_H */
