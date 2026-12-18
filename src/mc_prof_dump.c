/*
 * src/mc_prof_dump.c — Tiny zero-dependency CLI inspector for .spall v3 traces.
 *
 * Usage:
 *   bin/mc_prof_dump <trace.spall> [--spikes <ms>] [--zone <substr>]
 */
#include "spall.h"
#include "mc_cli.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char     name[256];
    uint64_t calls;
    double   total_ms;
    double   max_ms;
} ZoneStat;

typedef struct {
    char     name[256];
    char     args[256];
    uint64_t t0;
} StackFrame;

typedef struct {
    uint32_t   tid;
    char       name[256];
    StackFrame *stack;
    size_t     depth, stack_cap;
    ZoneStat  *zones;
    size_t     n_zones, zone_cap;
    uint64_t   events;
} ThreadState;

/* A long trace can have far more thread IDs than live workers. */
static ThreadState *g_threads;
static size_t g_nthreads, g_thread_cap;

static void *grow(void *data, size_t *cap, size_t stride) {
    size_t n = *cap ? 2 * *cap : 4;
    void *p = n <= SIZE_MAX / stride ? realloc(data, n * stride) : NULL;
    if (!p) {
        fprintf(stderr, "Cannot allocate trace statistics\n");
        exit(1);
    }
    *cap = n;
    return p;
}

static ThreadState *get_thread(uint32_t tid) {
    for (size_t i = 0; i < g_nthreads; i++) {
        if (g_threads[i].tid == tid) return &g_threads[i];
    }
    if (g_nthreads == g_thread_cap)
        g_threads = grow(g_threads, &g_thread_cap, sizeof(*g_threads));
    ThreadState *t = &g_threads[g_nthreads++];
    memset(t, 0, sizeof(*t));
    t->tid = tid;
    snprintf(t->name, sizeof(t->name), "tid-%u", tid);
    return t;
}

static ZoneStat *get_zone(ThreadState *t, const char *name) {
    for (size_t i = 0; i < t->n_zones; i++) {
        if (strcmp(t->zones[i].name, name) == 0) return &t->zones[i];
    }
    if (t->n_zones == t->zone_cap)
        t->zones = grow(t->zones, &t->zone_cap, sizeof(*t->zones));
    ZoneStat *z = &t->zones[t->n_zones++];
    memset(z, 0, sizeof(*z));
    snprintf(z->name, sizeof(z->name), "%s", name);
    return z;
}

static int cmp_zone_total(const void *a, const void *b) {
    const ZoneStat *za = (const ZoneStat *)a;
    const ZoneStat *zb = (const ZoneStat *)b;
    if (zb->total_ms > za->total_ms) return 1;
    if (zb->total_ms < za->total_ms) return -1;
    return 0;
}

int mc_prof_dump_main(int argc, char **argv) {
    g_threads = NULL;
    g_nthreads = 0;
    g_thread_cap = 0;
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <trace.spall> [--spikes <ms>] [--zone <substr>]\n", argv[0]);
        return 1;
    }
    const char *path = argv[1];
    double spike_ms = -1.0;
    const char *zone_filter = NULL;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--spikes") == 0 && i + 1 < argc) {
            spike_ms = atof(argv[++i]);
        } else if (strcmp(argv[i], "--zone") == 0 && i + 1 < argc) {
            zone_filter = argv[++i];
        }
    }

    FILE *f = fopen(path, "rb");
    if (!f) {
        perror("fopen");
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsize < (long)sizeof(SpallHeader)) {
        fprintf(stderr, "File too small to be a .spall trace (%ld bytes)\n", fsize);
        fclose(f);
        return 1;
    }

    uint8_t *buf = (uint8_t *)malloc((size_t)fsize);
    if (!buf || fread(buf, 1, (size_t)fsize, f) != (size_t)fsize) {
        fprintf(stderr, "Failed to read %s\n", path);
        free(buf);
        fclose(f);
        return 1;
    }
    fclose(f);

    SpallHeader hdr;
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic_header != 0x0BADF00D || hdr.version != 3) {
        fprintf(stderr, "Unsupported .spall header: magic=0x%llx version=%llu\n",
                (unsigned long long)hdr.magic_header, (unsigned long long)hdr.version);
        free(buf);
        return 1;
    }
    double ts_to_ms = hdr.timestamp_unit * 1e-6; /* timestamp_unit converts to ns -> *1e-6 = ms */

    uint64_t t_min = UINT64_MAX, t_max = 0;
    size_t pos = sizeof(SpallHeader);
    int chunks = 0;

    if (spike_ms >= 0.0) {
        printf("=== Spikes >= %.2f ms in %s ===\n", spike_ms, path);
    }

    while (pos + sizeof(SpallBufferHeader) <= (size_t)fsize) {
        SpallBufferHeader bh;
        memcpy(&bh, buf + pos, sizeof(bh));
        pos += sizeof(bh);
        if (pos + bh.size > (size_t)fsize) goto malformed;
        size_t chunk_end = pos + bh.size;
        chunks++;

        ThreadState *t = get_thread(bh.tid);
        while (pos < chunk_end) {
            uint8_t type = buf[pos];
            if (type == SpallEventType_Begin) {
                if (pos + sizeof(SpallBeginEvent) > chunk_end) goto malformed;
                SpallBeginEvent ev;
                memcpy(&ev, buf + pos, sizeof(ev));
                pos += sizeof(ev);
                if (pos + ev.name_length + ev.args_length > chunk_end) goto malformed;
                if (ev.when < t_min) t_min = ev.when;
                if (ev.when > t_max) t_max = ev.when;
                if (t->depth == t->stack_cap)
                    t->stack = grow(t->stack, &t->stack_cap, sizeof(*t->stack));
                StackFrame *sf = &t->stack[t->depth++];
                memcpy(sf->name, buf + pos, ev.name_length);
                sf->name[ev.name_length] = '\0';
                memcpy(sf->args, buf + pos + ev.name_length, ev.args_length);
                sf->args[ev.args_length] = '\0';
                sf->t0 = ev.when;
                pos += ev.name_length + ev.args_length;
                t->events++;
            } else if (type == SpallEventType_End) {
                if (pos + sizeof(SpallEndEvent) > chunk_end) goto malformed;
                SpallEndEvent ev;
                memcpy(&ev, buf + pos, sizeof(ev));
                pos += sizeof(ev);
                if (ev.when > t_max) t_max = ev.when;
                if (t->depth > 0) {
                    StackFrame *sf = &t->stack[--t->depth];
                    double dur_ms = (ev.when >= sf->t0) ? (double)(ev.when - sf->t0) * ts_to_ms : 0.0;
                    ZoneStat *z = get_zone(t, sf->name);
                    z->calls++;
                    z->total_ms += dur_ms;
                    if (dur_ms > z->max_ms) z->max_ms = dur_ms;
                    if (spike_ms >= 0.0 && dur_ms >= spike_ms &&
                        (!zone_filter || strstr(sf->name, zone_filter))) {
                        double rel_ms = (t_min != UINT64_MAX && sf->t0 >= t_min)
                                        ? (double)(sf->t0 - t_min) * ts_to_ms : 0.0;
                        printf("  t=%8.1fms  [%-14s]  %-28s  %7.2f ms%s%s\n",
                               rel_ms, t->name, sf->name, dur_ms,
                               sf->args[0] ? "  args=" : "", sf->args);
                    }
                }
                t->events++;
            } else if (type == SpallEventType_NameThread || type == SpallEventType_NameProcess) {
                if (pos + sizeof(SpallNameContainerEvent) > chunk_end) goto malformed;
                SpallNameContainerEvent ev;
                memcpy(&ev, buf + pos, sizeof(ev));
                pos += sizeof(ev);
                if (pos + ev.name_length > chunk_end) goto malformed;
                if (type == SpallEventType_NameThread) {
                    memcpy(t->name, buf + pos, ev.name_length);
                    t->name[ev.name_length] = '\0';
                }
                pos += ev.name_length;
            } else if (type == SpallEventType_Pad_Skip) {
                if (pos + sizeof(SpallPadSkipEvent) > chunk_end) goto malformed;
                SpallPadSkipEvent ev;
                memcpy(&ev, buf + pos, sizeof(ev));
                pos += sizeof(ev);
                if (ev.size > chunk_end - pos) goto malformed;
                pos += ev.size;
            } else {
                goto malformed;
            }
        }
    }
    if (pos != (size_t)fsize) goto malformed;

    double span_ms = (t_min != UINT64_MAX && t_max >= t_min) ? (double)(t_max - t_min) * ts_to_ms : 0.0;
    printf("\n=== Spall Trace: %s (%.1f KB, %d chunks, %.1f ms span, %zu threads) ===\n",
           path, (double)fsize / 1024.0, chunks, span_ms, g_nthreads);

    for (size_t i = 0; i < g_nthreads; i++) {
        ThreadState *t = &g_threads[i];
        if (t->n_zones > 1) qsort(t->zones, t->n_zones, sizeof(ZoneStat), cmp_zone_total);
        printf("\nThread [%s] (tid=%u, %llu events):\n",
               t->name, t->tid, (unsigned long long)t->events);
        printf("  %-30s  %7s  %9s  %8s  %8s\n", "Zone", "Calls", "Total ms", "Avg ms", "Max ms");
        for (size_t k = 0; k < t->n_zones; k++) {
            ZoneStat *z = &t->zones[k];
            if (zone_filter && !strstr(z->name, zone_filter)) continue;
            printf("  %-30s  %7llu  %9.2f  %8.2f  %8.2f\n",
                   z->name, (unsigned long long)z->calls, z->total_ms,
                   z->calls ? z->total_ms / (double)z->calls : 0.0, z->max_ms);
        }
    }

    int status = 0;
    goto cleanup;
malformed:
    fprintf(stderr, "Malformed or truncated trace at byte %zu\n", pos);
    status = 1;
cleanup:
    for (size_t i = 0; i < g_nthreads; i++) {
        free(g_threads[i].stack);
        free(g_threads[i].zones);
    }
    free(g_threads);
    free(buf);
    return status;
}
