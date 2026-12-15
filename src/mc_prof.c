/*
 * src/mc_prof.c — Always-on Spall binary profiler wrapper for ManagerC.
 *
 * - Zero-lock per-thread 256 KB SpallBuffer.
 * - Monotonic nanosecond timestamps via clock_gettime(CLOCK_MONOTONIC),
 *   timestamp_unit = 1.0 (Spall v3 uses nanoseconds).
 * - Writes append-only chunked .spall stream to:
 *       $HOME/.local/state/managerc/last_run.spall
 *   (rotating previous run to prev_run.spall), or a custom path via mc_prof_init().
 * - Mutex is ONLY acquired during the rare 256 KB buffer flush or shutdown.
 * - Workers flush and free their own buffers at thread exit.
 */
#define _GNU_SOURCE
#include "mc_prof.h"
#include "spall.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define MC_PROF_BUF_BYTES (256 * 1024)

static SpallProfile    g_spall;
static int             g_fd = -1;
static atomic_bool     g_enabled;
static uint32_t        g_pid;
static char            g_path[512];
static pthread_mutex_t g_flush_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_key_t   g_key;
static int             g_key_ready;

static __thread SpallBuffer *t_slot;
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
    pthread_mutex_lock(&g_flush_mu);
    const uint8_t *p = (const uint8_t *)data;
    size_t rem = length;
    while (rem > 0) {
        ssize_t n = write(g_fd, p, rem);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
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

/* The pthread key owns the allocation; TLS avoids a lookup on every event. */
static void mc_prof_release(void *slot) {
    SpallBuffer *s = slot;
    t_slot = NULL;
    if (s->head > sizeof(SpallBufferHeader)) spall_buffer_quit(&g_spall, s);
    free(s);
}

static SpallBuffer *mc_prof_get_slot(void) {
    if (!g_enabled) return NULL;
    if (t_slot) return t_slot;

    SpallBuffer *s = calloc(1, sizeof(*s) + MC_PROF_BUF_BYTES);
    if (!s) return NULL;
    s->data = s + 1;
    s->length = MC_PROF_BUF_BYTES;
    s->pid = g_pid;
    s->tid = mc_get_tid();
    if (!spall_buffer_init(&g_spall, s) || pthread_setspecific(g_key, s) != 0) {
        free(s);
        return NULL;
    }
    t_slot = s;
    return s;
}

int mc_prof_init(const char *path) {
    if (g_enabled) return 1;
    if (!g_key_ready) {
        if (pthread_key_create(&g_key, mc_prof_release) != 0) return 0;
        g_key_ready = 1;
    }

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

    g_fd = open(g_path, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644);
    if (g_fd < 0) return 0;

    g_pid      = (uint32_t)getpid();

    if (!spall_init_callbacks(1.0, mc_spall_write, mc_spall_flush, mc_spall_close, NULL, &g_spall)) {
        return 0;
    }

    t_is_main = 1;
    g_enabled = 1;

    /* Name the process and main UI thread. */
    SpallBuffer *s = mc_prof_get_slot();
    if (s) {
        const char *pname = "managerc_viewer";
        spall_buffer_name_process(&g_spall, s, pname, (int32_t)strlen(pname));
        const char *tname = "UI";
        spall_buffer_name_thread(&g_spall, s, tname, (int32_t)strlen(tname));
    }
    return 1;
}

void mc_prof_thread_name(const char *name) {
    if (!name) return;
    SpallBuffer *s = mc_prof_get_slot();
    if (!s) return;
    /* Spall checks room for the fixed header only on a name event. */
    if (s->head + sizeof(SpallNameContainerEventMax) > s->length &&
        !spall_buffer_flush(&g_spall, s)) return;
    spall_buffer_name_thread(&g_spall, s, name, (int32_t)strlen(name));
}

void mc_prof_begin(const char *name) {
    if (t_zone_depth < 32) t_zone_stack[t_zone_depth++] = name;
    if (!name) return;
    SpallBuffer *s = mc_prof_get_slot();
    if (!s) return;
    spall_buffer_begin(&g_spall, s, name, (int32_t)strlen(name), mc_now_ns());
}

void mc_prof_begin_args(const char *name, const char *args) {
    if (t_zone_depth < 32) t_zone_stack[t_zone_depth++] = name;
    if (!name) return;
    SpallBuffer *s = mc_prof_get_slot();
    if (!s) return;
    if (!args) args = "";
    spall_buffer_begin_args(&g_spall, s, name, (int32_t)strlen(name),
                            args, (int32_t)strlen(args), mc_now_ns());
}

void mc_prof_end(void) {
    if (t_zone_depth > 0) t_zone_depth--;
    if (!g_enabled) return;
    SpallBuffer *s = t_slot;
    if (!s) return;
    spall_buffer_end(&g_spall, s, mc_now_ns());
}

void mc_prof_emergency_flush(void) {
    /* Best-effort async-signal-safe flush of the crashing/interrupted thread's buffer. */
    if (!g_enabled || g_fd < 0) return;
    SpallBuffer *s = t_slot;
    if (!s || s->head <= sizeof(SpallBufferHeader)) return;
    SpallBufferHeader hdr;
    hdr.size     = (uint32_t)(s->head - sizeof(SpallBufferHeader));
    hdr.pid      = s->pid;
    hdr.tid      = s->tid;
    hdr.first_ts = s->first_ts;
    memcpy(s->data, &hdr, sizeof(hdr));
    ssize_t unused = write(g_fd, s->data, s->head);
    (void)unused;
    s->head = sizeof(SpallBufferHeader);
}

const char *mc_prof_current_zone(void) {
    if (t_zone_depth > 0) return t_zone_stack[t_zone_depth - 1];
    return "";
}

void mc_prof_flush(void) {
    if (!g_enabled) return;
    SpallBuffer *s = t_slot;
    if (!s || s->head <= sizeof(SpallBufferHeader)) return;
    spall_buffer_flush(&g_spall, s);
}

void mc_prof_shutdown(void) {
    if (!g_enabled) return;
    g_enabled = 0;

    if (t_slot) {
        pthread_setspecific(g_key, NULL);
        mc_prof_release(t_slot);
    }
    t_is_main = 0;
    t_zone_depth = 0;
    /* Keep callbacks valid even for a late thread destructor. */
    mc_spall_close(&g_spall);
}

const char *mc_prof_path(void) {
    return g_path;
}

int mc_prof_is_main_thread(void) {
    return t_is_main;
}
