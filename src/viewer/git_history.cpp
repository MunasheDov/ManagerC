/*
 * Async git history engine (git log --numstat), thermal/age/author color ramps,
 * fossil & thrash heuristics, and lazy per-file git blame --porcelain cache.
 */
#include "viewer_state.h"
#include "mc_prof.h"
#include "imgui.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

static std::string sh_quote(const std::string &s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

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
    std::thread worker;
    std::mutex mu;
    std::atomic<bool> running{false};
    std::atomic<bool> completed{false};
    uint64_t gen = 0;
    GitHistoryState result;
};

static GitHistoryJob g_hist_job;
static uint64_t g_hist_gen = 0;

void viewer_stop_git_history() {
    if (g_hist_job.worker.joinable()) g_hist_job.worker.join();
    g_hist_job.running.store(false);
    g_hist_job.completed.store(false);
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

void viewer_start_git_history(ViewerState &st, int max_commits) {
    viewer_stop_git_history();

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

    uint64_t my_gen = ++g_hist_gen;
    g_hist_job.gen = my_gen;
    g_hist_job.completed.store(false);
    g_hist_job.running.store(true);
    st.git_history.loading = true;
    float tau_days = st.git_history.tau_days;

    g_hist_job.worker = std::thread([proj, file_paths, file_loc, file_in_deg, max_commits, tau_days, my_gen]() {
        auto t0 = std::chrono::steady_clock::now();
        GitHistoryState res;
        res.max_commits = max_commits;
        res.tau_days = tau_days;
        res.now_ts = (int64_t)std::time(nullptr);
        res.file_stats.resize(file_paths.size());
        res.file_blame.resize(file_paths.size());

        /* 1. Find git repo top-level */
        std::string top_cmd = "git -C " + sh_quote(proj) + " rev-parse --show-toplevel 2>/dev/null";
        FILE *fp = popen(top_cmd.c_str(), "r");
        if (fp) {
            char buf[1024];
            if (fgets(buf, sizeof(buf), fp)) {
                size_t l = strlen(buf);
                while (l > 0 && (buf[l - 1] == '\n' || buf[l - 1] == '\r')) buf[--l] = '\0';
                res.git_root = buf;
            }
            pclose(fp);
        }
        if (res.git_root.empty()) {
            res.is_git_repo = false;
            res.ready = true;
            res.last_load_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            std::lock_guard<std::mutex> lk(g_hist_job.mu);
            if (g_hist_job.gen == my_gen) {
                g_hist_job.result = std::move(res);
                g_hist_job.completed.store(true);
            }
            g_hist_job.running.store(false);
            return;
        }
        res.is_git_repo = true;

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
            std::string pcmd = "GIT_TERMINAL_PROMPT=0 git -C " + sh_quote(res.git_root) +
                               " config --get extensions.partialclone 2>/dev/null";
            FILE *pfp = popen(pcmd.c_str(), "r");
            if (pfp) {
                char pb[64];
                if (fgets(pb, sizeof(pb), pfp) && pb[0] != '\n' && pb[0] != '\0') is_promisor = true;
                pclose(pfp);
            }
        }

        /* 2. Single-shot git log (--numstat on full clones, --name-status on partial clones) */
        char log_cmd[2048];
        snprintf(log_cmd, sizeof(log_cmd),
                 "GIT_TERMINAL_PROMPT=0 git -C %s log -n %d %s --date=unix --format=\"COMMIT%%x09%%H%%x09%%at%%x09%%an%%x09%%ae%%x09%%s\" 2>/dev/null",
                 sh_quote(res.git_root).c_str(), max_commits,
                 is_promisor ? "--name-status" : "--numstat");
        FILE *lfp = popen(log_cmd, "r");
        std::unordered_map<std::string, int> author_map;
        if (lfp) {
            char line[4096];
            CommitMeta *cur_cm = nullptr;
            while (fgets(line, sizeof(line), lfp)) {
                size_t len = strlen(line);
                while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
                if (len == 0) continue;

                if (len > 7 && strncmp(line, "COMMIT\t", 7) == 0) {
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
            pclose(lfp);
        }

        if (res.commits.size() <= 1) res.shallow_clone = true;
        recompute_metrics_impl(res, file_loc, file_in_deg);
        res.ready = true;
        res.last_load_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

        std::lock_guard<std::mutex> lk(g_hist_job.mu);
        if (g_hist_job.gen == my_gen) {
            g_hist_job.result = std::move(res);
            g_hist_job.completed.store(true);
        }
        g_hist_job.running.store(false);
    });
}

void viewer_poll_git_history(ViewerState &st) {
    if (!g_hist_job.completed.load()) return;
    std::lock_guard<std::mutex> lk(g_hist_job.mu);
    if (!g_hist_job.completed.load()) return;
    st.git_history = std::move(g_hist_job.result);
    st.git_history.loading = false;
    g_hist_job.completed.store(false);
    if (st.view_mode == ViewMode::Buoyancy) {
        viewer_build_layout(st);
        viewer_fit_view(st, st.last_canvas_w, st.last_canvas_h);
    }
}

/* ---------- Lazy per-file git blame --porcelain (used in Phase 4) ---------- */

const FileBlameCache *viewer_get_file_blame(ViewerState &st, uint32_t file_idx) {
    if (!st.git_history.is_git_repo || !st.git_history.ready) return nullptr;
    if (file_idx >= st.idx.file_count) return nullptr;
    if (st.git_history.file_blame.size() < st.idx.file_count)
        st.git_history.file_blame.resize(st.idx.file_count);

    FileBlameCache &cache = st.git_history.file_blame[file_idx];
    struct stat sb;
    int64_t mtime = (stat(st.idx.files[file_idx].path, &sb) == 0) ? (int64_t)sb.st_mtime : 0;
    if (cache.loaded && cache.file_mtime == mtime) return &cache;

    cache.loaded = true;
    cache.file_mtime = mtime;
    cache.lines.clear();

    std::string ap = st.idx.files[file_idx].path;
    std::string rpre = st.git_history.git_root;
    if (!rpre.empty() && rpre.back() != '/') rpre.push_back('/');
    if (ap.size() <= rpre.size() || ap.compare(0, rpre.size(), rpre) != 0) return &cache;
    std::string rel = ap.substr(rpre.size());

    std::string cmd = "GIT_TERMINAL_PROMPT=0 git -C " + sh_quote(st.git_history.git_root) +
                      " blame --porcelain -- " + sh_quote(rel) + " 2>/dev/null";
    FILE *fp = popen(cmd.c_str(), "r");
    if (!fp) return &cache;

    struct CommitInfo { std::string short_hash; int author_idx = -1; int64_t ts = 0; std::string summary; };
    std::unordered_map<std::string, CommitInfo> cinfo;
    std::unordered_map<std::string, int> name_to_aidx;
    for (size_t i = 0; i < st.git_history.authors.size(); i++)
        name_to_aidx[st.git_history.authors[i].name] = (int)i;

    char line[2048];
    std::string cur_hash;
    int cur_final_ln = 0;
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (len == 0) continue;

        if (line[0] == '\t') {
            /* Source content line concludes this blame entry */
            if (cur_final_ln > 0 && !cur_hash.empty()) {
                if ((int)cache.lines.size() < cur_final_ln)
                    cache.lines.resize((size_t)cur_final_ln);
                const auto &ci = cinfo[cur_hash];
                BlameLineInfo &bi = cache.lines[cur_final_ln - 1];
                bi.short_hash = ci.short_hash;
                bi.author_idx = ci.author_idx;
                bi.timestamp  = ci.ts;
                bi.summary    = ci.summary;
            }
            cur_final_ln = 0;
            continue;
        }
        /* Header line: "<40-hex-sha> <orig_ln> <final_ln> [<num_lines>]" */
        if (len >= 42 && isxdigit((unsigned char)line[0]) && line[40] == ' ') {
            cur_hash.assign(line, 40);
            int orig_ln = 0, fin_ln = 0;
            sscanf(line + 41, "%d %d", &orig_ln, &fin_ln);
            cur_final_ln = fin_ln;
            if (cinfo.find(cur_hash) == cinfo.end()) {
                CommitInfo ci;
                ci.short_hash = cur_hash.substr(0, 7);
                cinfo[cur_hash] = std::move(ci);
            }
        } else if (!cur_hash.empty()) {
            if (strncmp(line, "author ", 7) == 0) {
                std::string aname = line + 7;
                auto it = name_to_aidx.find(aname);
                if (it != name_to_aidx.end()) {
                    cinfo[cur_hash].author_idx = it->second;
                } else {
                    int aidx = (int)st.git_history.authors.size();
                    GitAuthor ga;
                    ga.name = aname;
                    ga.is_agent = is_agent_author(aname, "");
                    ga.color_rgba = make_author_color(aidx, ga.is_agent);
                    st.git_history.authors.push_back(std::move(ga));
                    name_to_aidx[aname] = aidx;
                    cinfo[cur_hash].author_idx = aidx;
                }
            } else if (strncmp(line, "author-time ", 12) == 0) {
                cinfo[cur_hash].ts = std::strtoll(line + 12, nullptr, 10);
            } else if (strncmp(line, "summary ", 8) == 0) {
                cinfo[cur_hash].summary = line + 8;
            }
        }
    }
    pclose(fp);
    return &cache;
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
