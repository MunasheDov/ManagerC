/*
 * src/mc_prof.c — Always-on Spall binary profiler wrapper for ManagerC.
 *
 * - Zero-lock per-thread 256 KB SpallBuffer (pre-faulted on first use).
 * - Monotonic nanosecond timestamps via clock_gettime(CLOCK_MONOTONIC),
 *   timestamp_unit = 1.0 (Spall v3 uses nanoseconds).
 * - Writes append-only chunked .spall stream to:
 *       $HOME/.local/state/managerc/last_run.spall
 *   (rotating previous run to prev_run.spall), or a custom path via mc_prof_init().
 * - Mutex is ONLY acquired during the rare 256 KB buffer flush or shutdown.
 * - Thread-safe across UI thread + background worker threads; tracks all
 *   active thread buffers so mc_prof_shutdown() flushes every thread cleanly.
 */
#define _GNU_SOURCE
#include "mc_prof.h"
#include "spall.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define MC_PROF_BUF_BYTES (256 * 1024)
#define MC_PROF_MAX_THREADS 64

typedef struct {
    SpallBuffer buf;
    uint8_t    *mem;
    int         inited;
    uint32_t    tid;
} McProfThreadSlot;

static SpallProfile      g_spall;
static int               g_fd = -1;
static int               g_enabled = 0;
static uint32_t          g_pid = 0;
static uint32_t          g_main_tid = 0;
static char              g_path[512] = {0};
static pthread_mutex_t   g_flush_mu = PTHREAD_MUTEX_INITIALIZER;
static McProfThreadSlot *g_slots[MC_PROF_MAX_THREADS];
static int               g_slot_count = 0;

static __thread McProfThreadSlot *t_slot = NULL;
static __thread int               t_is_main = 0;
static __thread const char       *t_zone_stack[32];
static __thread int               t_zone_depth = 0;

static uint32_t mc_get_tid(void) {
#ifdef SYS_gettid
    return (uint32_t)syscall(SYS_gettid);
#else
    return (uint32_t)(uintptr_t)pthread_self();
#endif
}

static uint64_t mc_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static SPALL_NOINSTRUMENT bool mc_spall_write(SpallProfile *self, const void *data, size_t length) {
    (void)self;
    if (g_fd < 0) return false;
    pthread_mutex_lock(&g_flush_mu);
    const uint8_t *p = (const uint8_t *)data;
    size_t rem = length;
    while (rem > 0) {
        ssize_t n = write(g_fd, p, rem);
        if (n < 0) {
            if (errno == EINTR) continue;
            pthread_mutex_unlock(&g_flush_mu);
            return false;
        }
        p += n;
        rem -= (size_t)n;
    }
    pthread_mutex_unlock(&g_flush_mu);
    return true;
}

static SPALL_NOINSTRUMENT bool mc_spall_flush(SpallProfile *self) {
    (void)self;
    return true; /* unbuffered POSIX write() already commits to OS page cache */
}

static SPALL_NOINSTRUMENT void mc_spall_close(SpallProfile *self) {
    (void)self;
    pthread_mutex_lock(&g_flush_mu);
    if (g_fd >= 0) {
        close(g_fd);
        g_fd = -1;
    }
    pthread_mutex_unlock(&g_flush_mu);
}

static void mkdir_p_parent(const char *path) {
    char tmp[512];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof(tmp)) return;
    memcpy(tmp, path, n + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
}

static McProfThreadSlot *mc_prof_get_slot(void) {
    if (!g_enabled) return NULL;
    if (t_slot) return t_slot;

    McProfThreadSlot *s = (McProfThreadSlot *)calloc(1, sizeof(McProfThreadSlot));
    if (!s) return NULL;
    s->mem = (uint8_t *)malloc(MC_PROF_BUF_BYTES);
    if (!s->mem) {
        free(s);
        return NULL;
    }
    /* Pre-fault pages so first events don't hit minor page faults. */
    memset(s->mem, 0, MC_PROF_BUF_BYTES);
    s->tid = mc_get_tid();
    s->buf.data   = s->mem;
    s->buf.length = MC_PROF_BUF_BYTES;
    s->buf.pid    = g_pid;
    s->buf.tid    = s->tid;
    if (!spall_buffer_init(&g_spall, &s->buf)) {
        free(s->mem);
        free(s);
        return NULL;
    }
    s->inited = 1;
    t_slot = s;

    pthread_mutex_lock(&g_flush_mu);
    if (g_slot_count < MC_PROF_MAX_THREADS) {
        g_slots[g_slot_count++] = s;
    }
    pthread_mutex_unlock(&g_flush_mu);
    return s;
}

int mc_prof_init(const char *path) {
    if (g_enabled) return 1;

    if (path && path[0]) {
        snprintf(g_path, sizeof(g_path), "%s", path);
    } else {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            snprintf(g_path, sizeof(g_path), "%s/.local/state/managerc/last_run.spall", home);
            char prev[512];
            snprintf(prev, sizeof(prev), "%s/.local/state/managerc/prev_run.spall", home);
            mkdir_p_parent(g_path);
            rename(g_path, prev); /* ignore failure if first run */
        } else {
            snprintf(g_path, sizeof(g_path), "/tmp/managerc_last_run.spall");
        }
    }
    mkdir_p_parent(g_path);

    g_fd = open(g_path, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
    if (g_fd < 0) return 0;

    g_pid      = (uint32_t)getpid();
    g_main_tid = mc_get_tid();
    t_is_main  = 1;

    if (!spall_init_callbacks(1.0, mc_spall_write, mc_spall_flush, mc_spall_close, NULL, &g_spall)) {
        close(g_fd);
        g_fd = -1;
        return 0;
    }

    g_enabled = 1;

    /* Name the process and main UI thread. */
    McProfThreadSlot *s = mc_prof_get_slot();
    if (s) {
        const char *pname = "managerc_viewer";
        spall_buffer_name_process(&g_spall, &s->buf, pname, (int32_t)strlen(pname));
        const char *tname = "UI";
        spall_buffer_name_thread(&g_spall, &s->buf, tname, (int32_t)strlen(tname));
    }
    return 1;
}

void mc_prof_thread_name(const char *name) {
    if (!g_enabled || !name) return;
    McProfThreadSlot *s = mc_prof_get_slot();
    if (!s) return;
    spall_buffer_name_thread(&g_spall, &s->buf, name, (int32_t)strlen(name));
}

void mc_prof_begin(const char *name) {
    if (t_zone_depth < 32) t_zone_stack[t_zone_depth++] = name;
    if (!g_enabled || !name) return;
    McProfThreadSlot *s = mc_prof_get_slot();
    if (!s) return;
    spall_buffer_begin(&g_spall, &s->buf, name, (int32_t)strlen(name), mc_now_ns());
}

void mc_prof_begin_args(const char *name, const char *args) {
    if (t_zone_depth < 32) t_zone_stack[t_zone_depth++] = name;
    if (!g_enabled || !name) return;
    McProfThreadSlot *s = mc_prof_get_slot();
    if (!s) return;
    if (!args) args = "";
    spall_buffer_begin_args(&g_spall, &s->buf, name, (int32_t)strlen(name),
                            args, (int32_t)strlen(args), mc_now_ns());
}

void mc_prof_end(void) {
    if (t_zone_depth > 0) t_zone_depth--;
    if (!g_enabled) return;
    McProfThreadSlot *s = t_slot;
    if (!s) return;
    spall_buffer_end(&g_spall, &s->buf, mc_now_ns());
}

void mc_prof_emergency_flush(void) {
    /* Best-effort async-signal-safe flush of the crashing/interrupted thread's buffer. */
    if (!g_enabled || g_fd < 0) return;
    McProfThreadSlot *s = t_slot;
    if (!s || !s->inited || s->buf.head <= sizeof(SpallBufferHeader)) return;
    SpallBufferHeader hdr;
    hdr.size     = (uint32_t)(s->buf.head - sizeof(SpallBufferHeader));
    hdr.pid      = s->buf.pid;
    hdr.tid      = s->buf.tid;
    hdr.first_ts = s->buf.first_ts;
    memcpy(s->buf.data, &hdr, sizeof(hdr));
    ssize_t unused = write(g_fd, s->buf.data, s->buf.head);
    (void)unused;
    s->buf.head = sizeof(SpallBufferHeader);
}

const char *mc_prof_current_zone(void) {
    if (t_zone_depth > 0) return t_zone_stack[t_zone_depth - 1];
    return "";
}

void mc_prof_flush(void) {
    if (!g_enabled) return;
    McProfThreadSlot *s = t_slot;
    if (!s || s->buf.head <= sizeof(SpallBufferHeader)) return;
    spall_buffer_flush(&g_spall, &s->buf);
}

void mc_prof_shutdown(void) {
    if (!g_enabled) return;
    g_enabled = 0;

    /* Flush all registered thread buffers. */
    for (int i = 0; i < g_slot_count; i++) {
        McProfThreadSlot *s = g_slots[i];
        if (s && s->inited && s->buf.head > sizeof(SpallBufferHeader)) {
            spall_buffer_quit(&g_spall, &s->buf);
        }
    }
    spall_quit(&g_spall);
}

const char *mc_prof_path(void) {
    return g_path;
}

int mc_prof_is_main_thread(void) {
    return t_is_main;
}
