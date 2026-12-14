/*
 * Async git history engine (git log --numstat), thermal/age/author color ramps,
 * fossil & thrash heuristics, and lazy per-file git blame --porcelain cache.
 */
#include "viewer_state.h"
#include "mc_prof.h"
#include "os_proc.h"
#include "imgui.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;


static bool is_agent_author(const std::string &name, const std::string &email) {
    auto low = [](const std::string &s) {
        std::string r = s;
        for (char &c : r) c = (char)std::tolower((unsigned char)c);
        return r;
    };
    std::string nl = low(name), el = low(email);
    static const char *pats[] = {
        "claude", "copilot", "cursor", "antigravity", "codex", "openai",
        "anthropic", "gemini", "bot", "[bot]", "ai-agent", "devin", nullptr
    };
    for (int i = 0; pats[i]; i++) {
        if (nl.find(pats[i]) != std::string::npos || el.find(pats[i]) != std::string::npos)
            return true;
    }
    return false;
}

static uint32_t make_author_color(int idx, bool is_agent) {
    if (is_agent) return IM_COL32(236, 128, 62, 255); /* distinctive warm orange for AI agents */
    static const uint32_t pal[10] = {
        IM_COL32( 86, 178, 245, 255),
        IM_COL32( 96, 208, 152, 255),
        IM_COL32(188, 136, 244, 255),
        IM_COL32(242, 202,  92, 255),
        IM_COL32( 92, 214, 224, 255),
        IM_COL32(236, 122, 168, 255),
        IM_COL32(148, 212,  98, 255),
        IM_COL32(130, 158, 242, 255),
        IM_COL32(232, 168, 112, 255),
        IM_COL32(168, 198, 218, 255),
    };
    return pal[(idx >= 0 ? idx : 0) % 10];
}

/* Normalize git numstat rename syntax: "src/{old.c => new.c}" or "a.c => b.c" -> new path */
static std::string normalize_numstat_path(const std::string &raw) {
    size_t arr = raw.find(" => ");
    if (arr == std::string::npos) return raw;
    size_t lb = raw.find('{');
    size_t rb = raw.find('}');
    if (lb != std::string::npos && rb != std::string::npos && lb < arr && arr < rb) {
        std::string pre = raw.substr(0, lb);
        std::string rhs = raw.substr(arr + 4, rb - (arr + 4));
        std::string suf = raw.substr(rb + 1);
        std::string res = pre + rhs + suf;
        /* Collapse double slashes if rhs was empty */
        size_t ds;
        while ((ds = res.find("//")) != std::string::npos) res.erase(ds, 1);
        return res;
    }
    return raw.substr(arr + 4);
}

/* ---------- Async Worker State ---------- */

struct GitHistoryJob {
    std::mutex mu;
    std::atomic<bool> running{false};
    std::atomic<bool> completed{false};
    std::atomic<int>  cancel_flag{0};
    uint64_t gen = 0;
    GitHistoryState result;
};

static GitHistoryJob g_hist_job;
static std::atomic<uint64_t> g_hist_gen{0};

/* ---------- Async Background Blame Worker (zero UI-thread stalls!) ---------- */

struct BlameReq {
    uint64_t gen = 0;
    uint32_t file_idx = 0;
    std::string git_root;
    std::string abs_path;
    int64_t mtime = 0;
};

struct BlameDone {
    uint64_t gen = 0;
    uint32_t file_idx = 0;
    int64_t mtime = 0;
    struct RawLine {
        std::string short_hash;
        std::string author_name;
        int64_t ts = 0;
        std::string summary;
    };
    std::vector<RawLine> lines;
};

struct BlameWorker {
    std::thread th;
    std::mutex mu;
    std::condition_variable cv;
    bool running = false;
    bool stop_flag = false;
    std::deque<BlameReq> q;
    std::vector<BlameDone> done;
    std::unordered_map<uint32_t, uint64_t> queued_gen;
};

static BlameWorker g_blame;

static void blame_worker_loop() {
    mc_prof_thread_name("GitBlame");
    for (;;) {
        BlameReq req;
        {
            std::unique_lock<std::mutex> lk(g_blame.mu);
            g_blame.cv.wait(lk, [&]() { return g_blame.stop_flag || !g_blame.q.empty(); });
            if (g_blame.stop_flag) break;
            req = std::move(g_blame.q.front());
            g_blame.q.pop_front();
        }
        BlameDone res;
        res.gen = req.gen;
        res.file_idx = req.file_idx;
        res.mtime = req.mtime;

        std::string rpre = req.git_root;
        if (!rpre.empty() && rpre.back() != '/') rpre.push_back('/');
        if (req.abs_path.size() > rpre.size() && req.abs_path.compare(0, rpre.size(), rpre) == 0) {
            std::string rel = req.abs_path.substr(rpre.size());
            MC_PROF_SCOPE_ARGS("git_blame_file", rel.c_str());
            const char *argv[] = { "git", "--no-optional-locks", "blame", "--porcelain", "--", rel.c_str(), nullptr };
            OsProcOpts opts = {};
            opts.cwd = req.git_root.c_str();
            opts.timeout_ms = 5000;
            opts.max_bytes = 8u * 1024u * 1024u;
            opts.git_safe_env = 1;
            OsProcResult pres;
            if (os_proc_run(argv, &opts, &pres)) {
                if (pres.out && pres.len > 0) {
                    struct CInfo { std::string sh, auth, sum; int64_t ts = 0; };
                    std::unordered_map<std::string, CInfo> cinfo;
                    std::string cur_hash;
                    int cur_ln = 0;
                    size_t pos = 0;
                    while (pos < pres.len) {
                        size_t s = pos;
                        while (pos < pres.len && pres.out[pos] != '\n') pos++;
                        size_t e = pos;
                        if (e > s && pres.out[e - 1] == '\r') e--;
                        if (pos < pres.len && pres.out[pos] == '\n') pos++;
                        size_t len = e - s;
                        if (len == 0) continue;
                        const char *line = pres.out + s;
                        if (line[0] == '\t') {
                            if (cur_ln > 0 && !cur_hash.empty()) {
                                if ((int)res.lines.size() < cur_ln) res.lines.resize((size_t)cur_ln);
                                const auto &ci = cinfo[cur_hash];
                                res.lines[cur_ln - 1] = { ci.sh, ci.auth, ci.ts, ci.sum };
                            }
                            cur_ln = 0;
                            continue;
                        }
                        if (len >= 42 && isxdigit((unsigned char)line[0]) && line[40] == ' ') {
                            cur_hash.assign(line, 40);
                            int o = 0, f = 0;
                            char nbuf[64];
                            size_t nl = (len - 41 < sizeof(nbuf) - 1) ? (len - 41) : (sizeof(nbuf) - 1);
                            memcpy(nbuf, line + 41, nl); nbuf[nl] = '\0';
                            sscanf(nbuf, "%d %d", &o, &f);
                            cur_ln = f;
                            if (cinfo.find(cur_hash) == cinfo.end()) {
                                CInfo ci; ci.sh = cur_hash.substr(0, 7);
                                cinfo[cur_hash] = std::move(ci);
                            }
                        } else if (!cur_hash.empty()) {
                            if (len > 7 && memcmp(line, "author ", 7) == 0)
                                cinfo[cur_hash].auth.assign(line + 7, len - 7);
                            else if (len > 12 && memcmp(line, "author-time ", 12) == 0) {
                                char tbuf[32];
                                size_t tl = (len - 12 < sizeof(tbuf) - 1) ? (len - 12) : (sizeof(tbuf) - 1);
                                memcpy(tbuf, line + 12, tl); tbuf[tl] = '\0';
                                cinfo[cur_hash].ts = std::strtoll(tbuf, nullptr, 10);
                            } else if (len > 8 && memcmp(line, "summary ", 8) == 0)
                                cinfo[cur_hash].sum.assign(line + 8, len - 8);
                        }
                    }
                }
                os_proc_free(&pres);
            }
        }
        {
            std::lock_guard<std::mutex> lk(g_blame.mu);
            g_blame.done.push_back(std::move(res));
        }
    }
}

void viewer_stop_git_history() {
    /* Non-blocking cancel: never join worker threads on the UI thread! */
    g_hist_gen.fetch_add(1);
    g_hist_job.cancel_flag.store(1);
    g_hist_job.completed.store(false);
    {
        std::lock_guard<std::mutex> lk(g_blame.mu);
        g_blame.stop_flag = true;
        g_blame.q.clear();
        g_blame.done.clear();
        g_blame.queued_gen.clear();
    }
    g_blame.cv.notify_all();
    g_blame.running = false;
}

static void reset_blame_queue_nonblocking() {
    std::lock_guard<std::mutex> lk(g_blame.mu);
    g_blame.q.clear();
    g_blame.done.clear();
    g_blame.queued_gen.clear();
}

static void recompute_metrics_impl(GitHistoryState &gh,
                                   const std::vector<int> &file_loc,
                                   const std::vector<int> &file_in_deg) {
    size_t nf = gh.file_stats.size();
    int64_t now = gh.now_ts > 0 ? gh.now_ts : (int64_t)std::time(nullptr);
    float tau = std::max(1.0f, gh.tau_days);

    std::vector<double> raw_heat(nf, 0.0);
    std::vector<std::unordered_map<int, int>> author_lines(nf);
    std::vector<std::vector<int64_t>> touch_times(nf);

    for (size_t i = 0; i < nf; i++) {
        FileHistoryStats &fs_st = gh.file_stats[i];
        fs_st.first_touch_ts = 0;
        fs_st.last_touch_ts = 0;
        fs_st.commit_count = 0;
        fs_st.commits_7d = 0;
        fs_st.commits_30d = 0;
        fs_st.lines_added = 0;
        fs_st.lines_deleted = 0;
        fs_st.age_days = 9999.0f;
        fs_st.recency_score = 0.0f;
        fs_st.heat_score = 0.0f;
        fs_st.thrash_score = 0.0f;
        fs_st.is_fossil = false;
        fs_st.dominant_author = -1;
        fs_st.author_shares.clear();
    }

    for (const auto &cm : gh.commits) {
        double age_d = std::max(0.0, (double)(now - cm.timestamp) / 86400.0);
        double w_decay = std::exp(-age_d / (double)tau);
        for (const auto &d : cm.deltas) {
            if (d.file_idx < 0 || (size_t)d.file_idx >= nf) continue;
            FileHistoryStats &fs_st = gh.file_stats[d.file_idx];
            fs_st.commit_count++;
            if (age_d <= 7.0)  fs_st.commits_7d++;
            if (age_d <= 30.0) fs_st.commits_30d++;
            fs_st.lines_added += d.added;
            fs_st.lines_deleted += d.deleted;
            if (fs_st.last_touch_ts == 0 || cm.timestamp > fs_st.last_touch_ts)
                fs_st.last_touch_ts = cm.timestamp;
            if (fs_st.first_touch_ts == 0 || cm.timestamp < fs_st.first_touch_ts)
                fs_st.first_touch_ts = cm.timestamp;
            double churn = std::log2(1.0 + (double)(d.added + d.deleted));
            raw_heat[d.file_idx] += w_decay * (0.5 + churn);
            if (cm.author_idx >= 0) {
                author_lines[d.file_idx][cm.author_idx] += std::max(1, d.added + d.deleted);
            }
            touch_times[d.file_idx].push_back(cm.timestamp);
        }
    }

    /* 95th percentile normalization for heat so one giant refactor doesn't crush the ramp */
    std::vector<double> nonzero_heat;
    nonzero_heat.reserve(nf);
    for (double h : raw_heat) if (h > 0.0) nonzero_heat.push_back(h);
    double p95 = 1.0;
    if (!nonzero_heat.empty()) {
        std::sort(nonzero_heat.begin(), nonzero_heat.end());
        size_t idx95 = std::min(nonzero_heat.size() - 1, (size_t)(nonzero_heat.size() * 0.95));
        p95 = std::max(0.5, nonzero_heat[idx95]);
    }

    gh.fossil_count = 0;
    gh.thrash_count = 0;

    for (size_t i = 0; i < nf; i++) {
        FileHistoryStats &fs_st = gh.file_stats[i];
        if (fs_st.last_touch_ts > 0) {
            fs_st.age_days = (float)std::max(0.0, (double)(now - fs_st.last_touch_ts) / 86400.0);
            fs_st.recency_score = (float)std::exp(-(double)fs_st.age_days / (double)tau);
        }
        fs_st.heat_score = (float)std::min(1.0, raw_heat[i] / p95);

        /* Thrash: count consecutive commit pairs within 48h of each other */
        int bursts = 0;
        auto &tt = touch_times[i];
        if (tt.size() >= 2) {
            std::sort(tt.begin(), tt.end());
            for (size_t k = 1; k < tt.size(); k++) {
                if (tt[k] - tt[k - 1] <= 48 * 3600) bursts++;
            }
        }
        fs_st.thrash_score = std::min(1.0f, (float)bursts / 5.0f);
        if (bursts >= 3 && fs_st.age_days <= 14.0f) gh.thrash_count++;

        /* Author ownership shares */
        int total_al = 0;
        for (const auto &kv : author_lines[i]) total_al += kv.second;
        if (total_al > 0) {
            for (const auto &kv : author_lines[i]) {
                fs_st.author_shares.push_back({kv.first, (float)kv.second / (float)total_al});
            }
            std::sort(fs_st.author_shares.begin(), fs_st.author_shares.end(),
                      [](const auto &a, const auto &b) { return a.second > b.second; });
            fs_st.dominant_author = fs_st.author_shares[0].first;
        }

        /* Fossil: old (>180d) + meaningful size + load-bearing fan-in */
        int loc = (i < file_loc.size()) ? file_loc[i] : 0;
        int ind = (i < file_in_deg.size()) ? file_in_deg[i] : 0;
        if (fs_st.last_touch_ts > 0 && fs_st.age_days > 180.0f && loc >= 80 && ind >= 2) {
            fs_st.is_fossil = true;
            gh.fossil_count++;
        }
    }
}

void viewer_recompute_history_metrics(ViewerState &st) {
    if (!st.git_history.ready || st.idx.file_count == 0) return;
    std::vector<int> file_loc(st.idx.file_count, 0);
    std::vector<int> file_in_deg(st.idx.file_count, 0);
    for (const auto &c : st.containers) {
        if (!c.is_struct_container && c.id < st.idx.file_count)
            file_loc[c.id] = c.total_loc;
    }
    for (const auto &fe : st.file_agg_edges) {
        if (fe.to_container >= 0 && fe.to_container < (int)st.containers.size()) {
            uint32_t fid = st.containers[fe.to_container].id;
            if (!st.containers[fe.to_container].is_struct_container && fid < st.idx.file_count)
                file_in_deg[fid]++;
        }
    }
    recompute_metrics_impl(st.git_history, file_loc, file_in_deg);
}

void viewer_compute_timeline_stats(const ViewerState &st, int cursor, std::vector<FileHistoryStats> &out_stats) {
    const GitHistoryState &gh = st.git_history;
    size_t nf = st.idx.file_count;
    out_stats.assign(nf, FileHistoryStats{});
    if (!gh.ready || gh.commits.empty() || nf == 0) return;
    if (cursor < 0) cursor = 0;
    if (cursor >= (int)gh.commits.size()) cursor = (int)gh.commits.size() - 1;

    int64_t ref_ts = gh.commits[cursor].timestamp;
    float tau = std::max(1.0f, gh.tau_days);
    std::vector<double> raw_heat(nf, 0.0);
    std::vector<std::unordered_map<int, int>> author_lines(nf);

    /* commits are newest-first: commits[cursor .. N-1] are all commits at or before ref_ts */
    for (size_t ci = (size_t)cursor; ci < gh.commits.size(); ci++) {
        const auto &cm = gh.commits[ci];
        double age_d = std::max(0.0, (double)(ref_ts - cm.timestamp) / 86400.0);
        double w_decay = std::exp(-age_d / (double)tau);
        for (const auto &d : cm.deltas) {
            if (d.file_idx < 0 || (size_t)d.file_idx >= nf) continue;
            FileHistoryStats &fs_st = out_stats[d.file_idx];
            fs_st.commit_count++;
            if (age_d <= 7.0)  fs_st.commits_7d++;
            if (age_d <= 30.0) fs_st.commits_30d++;
            fs_st.lines_added += d.added;
            fs_st.lines_deleted += d.deleted;
            if (fs_st.last_touch_ts == 0 || cm.timestamp > fs_st.last_touch_ts)
                fs_st.last_touch_ts = cm.timestamp;
            if (fs_st.first_touch_ts == 0 || cm.timestamp < fs_st.first_touch_ts)
                fs_st.first_touch_ts = cm.timestamp;
            double churn = std::log2(1.0 + (double)(d.added + d.deleted));
            raw_heat[d.file_idx] += w_decay * (0.5 + churn);
            if (cm.author_idx >= 0) {
                author_lines[d.file_idx][cm.author_idx] += std::max(1, d.added + d.deleted);
            }
        }
    }

    double max_heat = 1e-6;
    for (size_t i = 0; i < nf; i++) if (raw_heat[i] > max_heat) max_heat = raw_heat[i];

    for (size_t i = 0; i < nf; i++) {
        FileHistoryStats &fs_st = out_stats[i];
        if (fs_st.last_touch_ts > 0) {
            fs_st.age_days = (float)std::max(0.0, (double)(ref_ts - fs_st.last_touch_ts) / 86400.0);
            fs_st.recency_score = (float)std::exp(-(double)fs_st.age_days / (double)tau);
        } else {
            fs_st.age_days = 9999.0f;
            fs_st.recency_score = 0.0f;
        }
        fs_st.heat_score = (float)std::min(1.0, std::log1p(raw_heat[i]) / std::log1p(max_heat));

        int best_a = -1, best_v = 0, total_v = 0;
        for (const auto &kv : author_lines[i]) {
            total_v += kv.second;
            if (kv.second > best_v) { best_v = kv.second; best_a = kv.first; }
        }
        fs_st.dominant_author = best_a;
        if (total_v > 0) {
            fs_st.author_shares.reserve(author_lines[i].size());
            for (const auto &kv : author_lines[i]) {
                fs_st.author_shares.push_back({ kv.first, (float)kv.second / (float)total_v });
            }
            std::sort(fs_st.author_shares.begin(), fs_st.author_shares.end(),
                      [](const auto &a, const auto &b) { return a.second > b.second; });
        }
    }
}

void viewer_start_git_history(ViewerState &st, int max_commits) {
    /* Non-blocking cancel of any prior history/blame job (zero .join() on UI thread!) */
    reset_blame_queue_nonblocking();
    g_hist_job.cancel_flag.store(1);
    g_hist_job.completed.store(false);

    st.git_history = GitHistoryState();
    st.git_history.max_commits = max_commits;
    st.git_history.file_stats.resize(st.idx.file_count);
    st.git_history.file_blame.resize(st.idx.file_count);

    std::string proj = st.project_dir;
    if (proj.empty() && !st.index_path.empty())
        proj = fs::path(st.index_path).parent_path().string();
    if (proj.empty() || st.idx.file_count == 0) return;

    /* Snapshot file paths & metrics for worker thread */
    std::vector<std::string> file_paths(st.idx.file_count);
    for (uint32_t i = 0; i < st.idx.file_count; i++) file_paths[i] = st.idx.files[i].path;
    std::vector<int> file_loc(st.idx.file_count, 0);
    std::vector<int> file_in_deg(st.idx.file_count, 0);
    for (const auto &c : st.containers) {
        if (!c.is_struct_container && c.id < st.idx.file_count) file_loc[c.id] = c.total_loc;
    }
    for (const auto &fe : st.file_agg_edges) {
        if (fe.to_container >= 0 && fe.to_container < (int)st.containers.size()) {
            uint32_t fid = st.containers[fe.to_container].id;
            if (!st.containers[fe.to_container].is_struct_container && fid < st.idx.file_count)
                file_in_deg[fid]++;
        }
    }

    uint64_t my_gen = g_hist_gen.fetch_add(1) + 1;
    {
        std::lock_guard<std::mutex> lk(g_hist_job.mu);
        g_hist_job.gen = my_gen;
    }
    g_hist_job.cancel_flag.store(0);
    g_hist_job.completed.store(false);
    g_hist_job.running.store(true);
    st.git_history.loading = true;
    float tau_days = st.git_history.tau_days;

    std::thread([proj, file_paths, file_loc, file_in_deg, max_commits, tau_days, my_gen]() {
        mc_prof_thread_name("GitHistory");
        MC_PROF_SCOPE("git_history_total");
        auto t0 = std::chrono::steady_clock::now();
        GitHistoryState res;
        res.max_commits = max_commits;
        res.tau_days = tau_days;
        res.now_ts = (int64_t)std::time(nullptr);
        res.file_stats.resize(file_paths.size());
        res.file_blame.resize(file_paths.size());

        OsProcOpts base_opts = {};
        base_opts.cwd = proj.c_str();
        base_opts.timeout_ms = 5000;
        base_opts.max_bytes = 64 * 1024;
        base_opts.git_safe_env = 1;
        base_opts.cancel_flag = reinterpret_cast<const volatile int *>(&g_hist_job.cancel_flag);

        /* 1. Find git repo top-level */
        {
            MC_PROF_SCOPE("git_hist_rev_parse");
            const char *argv[] = { "git", "--no-optional-locks", "rev-parse", "--show-toplevel", nullptr };
            OsProcResult pres;
            if (os_proc_run(argv, &base_opts, &pres)) {
                if (pres.exit_code == 0 && pres.out && pres.len > 0) {
                    res.git_root.assign(pres.out, pres.len);
                    while (!res.git_root.empty() && (res.git_root.back() == '\n' || res.git_root.back() == '\r'))
                        res.git_root.pop_back();
                }
                os_proc_free(&pres);
            }
        }
        if (res.git_root.empty() || g_hist_gen.load() != my_gen) {
            res.is_git_repo = false;
            res.ready = true;
            res.last_load_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            std::lock_guard<std::mutex> lk(g_hist_job.mu);
            if (g_hist_job.gen == my_gen) {
                g_hist_job.result = std::move(res);
                g_hist_job.completed.store(true);
                g_hist_job.running.store(false);
            }
            return;
        }
        res.is_git_repo = true;
        base_opts.cwd = res.git_root.c_str();

        /* Map repo-relative paths -> file_idx */
        std::unordered_map<std::string, int> rel_to_fid;
        rel_to_fid.reserve(file_paths.size() * 2);
        std::string rprefix = res.git_root;
        if (!rprefix.empty() && rprefix.back() != '/') rprefix.push_back('/');
        for (size_t i = 0; i < file_paths.size(); i++) {
            const std::string &ap = file_paths[i];
            if (ap.size() > rprefix.size() && ap.compare(0, rprefix.size(), rprefix) == 0) {
                rel_to_fid[ap.substr(rprefix.size())] = (int)i;
            }
        }

        /* Detect partial/promisor clone: --numstat fetches missing blobs over network,
           whereas --name-status reads commit trees only (100% local & instant!). */
        bool is_promisor = false;
        {
            MC_PROF_SCOPE("git_hist_check_partial");
            const char *argv[] = { "git", "--no-optional-locks", "config", "--get", "extensions.partialclone", nullptr };
            OsProcResult pres;
            if (os_proc_run(argv, &base_opts, &pres)) {
                if (pres.exit_code == 0 && pres.out && pres.len > 0 && pres.out[0] != '\n') is_promisor = true;
                os_proc_free(&pres);
            }
        }
        res.is_partial_clone = is_promisor;

        /* 2. Single-shot git log (--numstat on full clones, --name-status on partial clones) */
        {
            MC_PROF_SCOPE_ARGS("git_hist_git_log", is_promisor ? "name-status" : "numstat");
            char nbuf[32];
            snprintf(nbuf, sizeof(nbuf), "%d", max_commits);
            const char *argv[] = {
                "git", "--no-optional-locks", "log", "-n", nbuf,
                is_promisor ? "--name-status" : "--numstat",
                "--date=unix",
                "--format=COMMIT%x09%H%x09%at%x09%an%x09%ae%x09%s",
                nullptr
            };
            OsProcOpts log_opts = base_opts;
            log_opts.timeout_ms = 15000;
            log_opts.max_bytes = 16u * 1024u * 1024u;
            OsProcResult lres;
            std::unordered_map<std::string, int> author_map;
            if (os_proc_run(argv, &log_opts, &lres)) {
                if (lres.out && lres.len > 0) {
                    CommitMeta *cur_cm = nullptr;
                    size_t pos = 0;
                    while (pos < lres.len) {
                        size_t ls = pos;
                        while (pos < lres.len && lres.out[pos] != '\n') pos++;
                        size_t le = pos;
                        if (le > ls && lres.out[le - 1] == '\r') le--;
                        if (pos < lres.len && lres.out[pos] == '\n') pos++;
                        size_t len = le - ls;
                        if (len == 0) continue;
                        char line[4096];
                        size_t cl = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
                        memcpy(line, lres.out + ls, cl);
                        line[cl] = '\0';

                        if (cl > 7 && strncmp(line, "COMMIT\t", 7) == 0) {
                    /* COMMIT \t hash \t ts \t author_name \t author_email \t subject */
                    CommitMeta cm;
                    const char *p = line + 7;
                    auto next_tab = [&](std::string &out) {
                        const char *t = strchr(p, '\t');
                        if (t) { out.assign(p, (size_t)(t - p)); p = t + 1; }
                        else   { out.assign(p); p += strlen(p); }
                    };
                    std::string ts_s, aname, aemail;
                    next_tab(cm.hash);
                    next_tab(ts_s);
                    next_tab(aname);
                    next_tab(aemail);
                    cm.subject = p;
                    cm.short_hash = cm.hash.size() >= 7 ? cm.hash.substr(0, 7) : cm.hash;
                    cm.timestamp = std::strtoll(ts_s.c_str(), nullptr, 10);

                    std::string akey = aname + "<" + aemail + ">";
                    auto ait = author_map.find(akey);
                    int aidx = -1;
                    if (ait != author_map.end()) {
                        aidx = ait->second;
                    } else {
                        aidx = (int)res.authors.size();
                        GitAuthor ga;
                        ga.name = aname;
                        ga.email = aemail;
                        ga.is_agent = is_agent_author(aname, aemail);
                        ga.color_rgba = make_author_color(aidx, ga.is_agent);
                        res.authors.push_back(std::move(ga));
                        author_map[akey] = aidx;
                    }
                    cm.author_idx = aidx;
                    res.authors[aidx].total_commits++;
                    res.commits.push_back(std::move(cm));
                    cur_cm = &res.commits.back();
                } else if (cur_cm) {
                    int add = 0, del = 0;
                    char st_ch = 'M';
                    std::string rpath;
                    if (is_promisor) {
                        /* --name-status line: "<status>\t<path>[\t<new_path>]" */
                        const char *t1 = strchr(line, '\t');
                        if (!t1) continue;
                        st_ch = line[0];
                        const char *t2 = strchr(t1 + 1, '\t');
                        rpath = t2 ? std::string(t2 + 1) : std::string(t1 + 1);
                        add = 10; del = 0; /* tree-only estimate so churn heat still works */
                    } else {
                        /* --numstat line: "<added>\t<deleted>\t<path>" */
                        const char *t1 = strchr(line, '\t');
                        if (!t1) continue;
                        const char *t2 = strchr(t1 + 1, '\t');
                        if (!t2) continue;
                        add = (line[0] == '-') ? 0 : std::atoi(line);
                        del = (t1[1] == '-')   ? 0 : std::atoi(t1 + 1);
                        rpath = normalize_numstat_path(std::string(t2 + 1));
                    }

                    CommitFileDelta fd;
                    fd.rel_path = rpath;
                    fd.added = add;
                    fd.deleted = del;
                    fd.status = st_ch;
                    auto fit = rel_to_fid.find(rpath);
                    fd.file_idx = (fit != rel_to_fid.end()) ? fit->second : -1;
                    cur_cm->files_changed++;
                    cur_cm->lines_added += add;
                    cur_cm->lines_deleted += del;
                    if (cur_cm->author_idx >= 0)
                        res.authors[cur_cm->author_idx].total_lines_touched += add + del;
                    cur_cm->deltas.push_back(std::move(fd));
                }
                    }
                }
                os_proc_free(&lres);
            }
        }

        if (g_hist_gen.load() != my_gen) return;
        if (res.commits.size() <= 1) res.shallow_clone = true;
        {
            MC_PROF_SCOPE("git_hist_compute_metrics");
            recompute_metrics_impl(res, file_loc, file_in_deg);
        }
        res.ready = true;
        res.last_load_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

        std::lock_guard<std::mutex> lk(g_hist_job.mu);
        if (g_hist_job.gen == my_gen) {
            g_hist_job.result = std::move(res);
            g_hist_job.completed.store(true);
            g_hist_job.running.store(false);
        }
    }).detach();
}

void viewer_poll_git_history(ViewerState &st) {
    if (g_hist_job.completed.load()) {
        std::lock_guard<std::mutex> lk(g_hist_job.mu);
        if (g_hist_job.completed.load()) {
            st.git_history = std::move(g_hist_job.result);
            st.git_history.loading = false;
            g_hist_job.completed.store(false);
            if (st.view_mode == ViewMode::Buoyancy) {
                st.async_relayout_needed = true;
            }
        }
    }

    /* Drain any completed async git blame results on main thread */
    std::vector<BlameDone> batch;
    {
        std::lock_guard<std::mutex> lk(g_blame.mu);
        if (!g_blame.done.empty()) batch.swap(g_blame.done);
    }
    if (!batch.empty() && st.git_history.ready) {
        std::unordered_map<std::string, int> name_to_aidx;
        for (size_t i = 0; i < st.git_history.authors.size(); i++)
            name_to_aidx[st.git_history.authors[i].name] = (int)i;
        for (auto &bd : batch) {
            if (bd.gen != g_hist_gen || bd.file_idx >= st.idx.file_count) continue;
            if (st.git_history.file_blame.size() < st.idx.file_count)
                st.git_history.file_blame.resize(st.idx.file_count);
            FileBlameCache &cache = st.git_history.file_blame[bd.file_idx];
            cache.loaded = true;
            cache.file_mtime = bd.mtime;
            cache.lines.resize(bd.lines.size());
            for (size_t li = 0; li < bd.lines.size(); li++) {
                const auto &rl = bd.lines[li];
                int aidx = -1;
                if (!rl.author_name.empty()) {
                    auto it = name_to_aidx.find(rl.author_name);
                    if (it != name_to_aidx.end()) {
                        aidx = it->second;
                    } else {
                        aidx = (int)st.git_history.authors.size();
                        GitAuthor ga;
                        ga.name = rl.author_name;
                        ga.is_agent = is_agent_author(rl.author_name, "");
                        ga.color_rgba = make_author_color(aidx, ga.is_agent);
                        st.git_history.authors.push_back(std::move(ga));
                        name_to_aidx[rl.author_name] = aidx;
                    }
                }
                cache.lines[li] = { rl.short_hash, aidx, rl.ts, rl.summary };
            }
        }
    }
}

/* ---------- Non-blocking async per-file git blame --porcelain ---------- */

const FileBlameCache *viewer_get_file_blame(ViewerState &st, uint32_t file_idx) {
    /* Never run git blame on partial/blobless clones — it tries to fetch historical blobs over network! */
    if (!st.git_history.is_git_repo || !st.git_history.ready || st.git_history.is_partial_clone) return nullptr;
    if (file_idx >= st.idx.file_count) return nullptr;
    if (st.git_history.file_blame.size() < st.idx.file_count)
        st.git_history.file_blame.resize(st.idx.file_count);

    FileBlameCache &cache = st.git_history.file_blame[file_idx];
    if (cache.loaded) return &cache;

    /* Enqueue onto background blame thread (zero UI-thread blocking!) */
    std::lock_guard<std::mutex> lk(g_blame.mu);
    auto qit = g_blame.queued_gen.find(file_idx);
    if (qit != g_blame.queued_gen.end() && qit->second == g_hist_gen) return nullptr;
    g_blame.queued_gen[file_idx] = g_hist_gen;

    struct stat sb;
    int64_t mtime = (stat(st.idx.files[file_idx].path, &sb) == 0) ? (int64_t)sb.st_mtime : 0;
    if (!g_blame.running) {
        g_blame.stop_flag = false;
        g_blame.running = true;
        std::thread(blame_worker_loop).detach();
    }
    g_blame.q.push_back({ g_hist_gen, file_idx, st.git_history.git_root, st.idx.files[file_idx].path, mtime });
    g_blame.cv.notify_one();
    return nullptr;
}

/* ---------- Perceptual Color Ramps & Formatting ---------- */

static inline uint32_t lerp_rgba(int r0, int g0, int b0, int r1, int g1, int b1, float t, int alpha) {
    t = std::max(0.0f, std::min(1.0f, t));
    int r = (int)(r0 + (r1 - r0) * t);
    int g = (int)(g0 + (g1 - g0) * t);
    int b = (int)(b0 + (b1 - b0) * t);
    return IM_COL32(r, g, b, alpha);
}

uint32_t viewer_heat_fill_col(float heat, int alpha) {
    float t = std::max(0.0f, std::min(1.0f, heat));
    if (t < 0.35f)      return lerp_rgba(24, 30, 44,  28, 62, 74, t / 0.35f, alpha);
    else if (t < 0.70f) return lerp_rgba(28, 62, 74,  92, 62, 24, (t - 0.35f) / 0.35f, alpha);
    else                return lerp_rgba(92, 62, 24, 128, 38, 28, (t - 0.70f) / 0.30f, alpha);
}

uint32_t viewer_heat_border_col(float heat, int alpha) {
    float t = std::max(0.0f, std::min(1.0f, heat));
    if (t < 0.35f)      return lerp_rgba(64, 78, 106,  62, 152, 168, t / 0.35f, alpha);
    else if (t < 0.70f) return lerp_rgba(62, 152, 168, 224, 156, 52, (t - 0.35f) / 0.35f, alpha);
    else                return lerp_rgba(224, 156, 52, 246, 86, 62, (t - 0.70f) / 0.30f, alpha);
}

uint32_t viewer_age_fill_col(float recency, int alpha) {
    float t = std::max(0.0f, std::min(1.0f, recency));
    if (t < 0.50f) return lerp_rgba(22, 28, 44, 32, 54, 72, t / 0.50f, alpha);
    else           return lerp_rgba(32, 54, 72, 76, 82, 34, (t - 0.50f) / 0.50f, alpha);
}

uint32_t viewer_age_border_col(float recency, int alpha) {
    float t = std::max(0.0f, std::min(1.0f, recency));
    if (t < 0.50f) return lerp_rgba(62, 76, 108, 74, 148, 188, t / 0.50f, alpha);
    else           return lerp_rgba(74, 148, 188, 236, 206, 86, (t - 0.50f) / 0.50f, alpha);
}

uint32_t viewer_author_fill_col(int author_idx, const GitHistoryState &gh, int alpha) {
    if (author_idx < 0 || author_idx >= (int)gh.authors.size())
        return IM_COL32(25, 31, 45, alpha);
    uint32_t c = gh.authors[author_idx].color_rgba;
    int r = (c >> IM_COL32_R_SHIFT) & 0xFF;
    int g = (c >> IM_COL32_G_SHIFT) & 0xFF;
    int b = (c >> IM_COL32_B_SHIFT) & 0xFF;
    return IM_COL32(18 + r / 5, 18 + g / 5, 22 + b / 5, alpha);
}

uint32_t viewer_author_border_col(int author_idx, const GitHistoryState &gh, int alpha) {
    if (author_idx < 0 || author_idx >= (int)gh.authors.size())
        return IM_COL32(68, 84, 114, alpha);
    uint32_t c = gh.authors[author_idx].color_rgba;
    int r = (c >> IM_COL32_R_SHIFT) & 0xFF;
    int g = (c >> IM_COL32_G_SHIFT) & 0xFF;
    int b = (c >> IM_COL32_B_SHIFT) & 0xFF;
    return IM_COL32(r, g, b, alpha);
}

void viewer_format_age(float age_days, char *out, size_t cap) {
    if (age_days >= 9000.0f) { snprintf(out, cap, "untracked"); return; }
    if (age_days < 1.0f / 24.0f) snprintf(out, cap, "<1h ago");
    else if (age_days < 1.0f)    snprintf(out, cap, "%dh ago", std::max(1, (int)(age_days * 24.0f)));
    else if (age_days < 30.0f)   snprintf(out, cap, "%dd ago", (int)age_days);
    else if (age_days < 365.0f)  snprintf(out, cap, "%dmo ago", std::max(1, (int)(age_days / 30.0f)));
    else                         snprintf(out, cap, "%.1fy ago", age_days / 365.0f);
}
