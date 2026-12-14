#ifndef MANAGERC_PROF_H
#define MANAGERC_PROF_H

/*
 * Lightweight zero-dependency RAII frame & layout profiler for ManagerC.
 * - ~25ns per scope (std::chrono::steady_clock)
 * - Per-frame breakdown + rolling 60-frame average / max / call count
 * - Toggleable ImGui HUD overlay (F3) and stdout/file dump for headless benchmarking.
 */

#include <chrono>
#include <cstdio>
#include <cstring>
#include <algorithm>

struct McProfZone {
    const char *name;
    double last_ms;
    double ema_ms;
    double max_ms;
    double accum_ms;
    int    last_calls;
    int    cur_calls;
};

struct McProfiler {
    static constexpr int MAX_ZONES = 64;
    static constexpr int HIST_LEN  = 120;

    McProfZone zones[MAX_ZONES] = {};
    int        n_zones = 0;

    float      frame_hist[HIST_LEN] = {};
    int        hist_pos = 0;
    double     last_frame_ms = 0.0;
    double     ema_frame_ms  = 0.0;
    double     max_frame_ms  = 0.0;
    int        frame_count   = 0;
    bool       show_hud      = false;

    std::chrono::steady_clock::time_point frame_t0;

    static McProfiler &get() {
        static McProfiler inst;
        return inst;
    }

    int find_or_add(const char *name) {
        for (int i = 0; i < n_zones; i++) {
            if (zones[i].name == name || strcmp(zones[i].name, name) == 0) return i;
        }
        if (n_zones >= MAX_ZONES) return -1;
        int id = n_zones++;
        zones[id] = {};
        zones[id].name = name;
        return id;
    }

    void record(const char *name, double ms) {
        int id = find_or_add(name);
        if (id < 0) return;
        zones[id].accum_ms += ms;
        zones[id].cur_calls++;
    }

    void begin_frame() {
        frame_t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < n_zones; i++) {
            zones[i].accum_ms = 0.0;
            zones[i].cur_calls = 0;
        }
    }

    void end_frame() {
        auto t1 = std::chrono::steady_clock::now();
        double fms = std::chrono::duration<double, std::milli>(t1 - frame_t0).count();
        last_frame_ms = fms;
        ema_frame_ms  = (frame_count == 0) ? fms : (ema_frame_ms * 0.90 + fms * 0.10);
        if (fms > max_frame_ms) max_frame_ms = fms;
        frame_hist[hist_pos] = (float)fms;
        hist_pos = (hist_pos + 1) % HIST_LEN;
        frame_count++;

        for (int i = 0; i < n_zones; i++) {
            double ms = zones[i].accum_ms;
            zones[i].last_ms = ms;
            zones[i].last_calls = zones[i].cur_calls;
            zones[i].ema_ms = (zones[i].ema_ms == 0.0) ? ms : (zones[i].ema_ms * 0.88 + ms * 0.12);
            if (ms > zones[i].max_ms) zones[i].max_ms = ms;
        }
    }

    void reset_peaks() {
        max_frame_ms = 0.0;
        for (int i = 0; i < n_zones; i++) zones[i].max_ms = 0.0;
    }

    void dump(FILE *out, const char *tag) const {
        if (!out) out = stdout;
        fprintf(out, "\n=== MC_PROF [%s] frame=%.2fms (ema=%.2fms, max=%.2fms, %.1f FPS) ===\n",
                tag ? tag : "frame", last_frame_ms, ema_frame_ms, max_frame_ms,
                ema_frame_ms > 0.001 ? 1000.0 / ema_frame_ms : 0.0);
        int order[MAX_ZONES];
        for (int i = 0; i < n_zones; i++) order[i] = i;
        std::sort(order, order + n_zones, [&](int a, int b) {
            return zones[a].ema_ms > zones[b].ema_ms;
        });
        for (int k = 0; k < n_zones; k++) {
            const McProfZone &z = zones[order[k]];
            if (z.last_calls == 0 && z.ema_ms < 0.01) continue;
            fprintf(out, "  %-28s  last=%6.2fms  ema=%6.2fms  max=%6.2fms  calls=%d\n",
                    z.name, z.last_ms, z.ema_ms, z.max_ms, z.last_calls);
        }
        fflush(out);
    }
};

struct McProfScope {
    const char *name;
    std::chrono::steady_clock::time_point t0;
    explicit McProfScope(const char *n) : name(n), t0(std::chrono::steady_clock::now()) {}
    ~McProfScope() {
        auto t1 = std::chrono::steady_clock::now();
        double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        McProfiler::get().record(name, ms);
    }
};

#define MC_PROF_CAT2(a, b) a##b
#define MC_PROF_CAT(a, b)  MC_PROF_CAT2(a, b)
#define MC_PROF_SCOPE(name) McProfScope MC_PROF_CAT(_mc_prof_, __LINE__)(name)

#endif /* MANAGERC_PROF_H */
