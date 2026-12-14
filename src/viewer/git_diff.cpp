/*
 * Structural & Hunk-level Git Diff Engine (Phase 2):
 *   - Supports Working Tree (HEAD), Last Commit (HEAD~1..HEAD), Branch vs main/master,
 *     and Custom ref ranges (A..B).
 *   - Classifies Added / Modified / Deleted files & symbols.
 *   - Tracks per-line added/deleted markers for inline Inspector diff rendering.
 *   - Computes Agent Watchdog metrics: blast radius (touched subsystems), orphan sprawl,
 *     struct/function bloat, cross-boundary wall crossings, and thrashing files.
 */
#include "viewer_state.h"
#include "mc_prof.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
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

static const char *diff_scope_label(DiffScope sc) {
    switch (sc) {
        case DiffScope::WorkingTree:  return "HEAD";
        case DiffScope::LastCommit:   return "HEAD~1..HEAD";
        case DiffScope::BranchVsMain: return "main..HEAD";
        case DiffScope::CustomRange:  return "A..B";
        default:                      return "HEAD";
    }
}

void viewer_refresh_git_diff(ViewerState &st) {
    st.file_changed.assign(st.idx.file_count, 0);
    st.node_changed.assign(st.nodes.size(), 0);
    st.node_blast_radius.assign(st.nodes.size(), 0);
    st.edge_wall_crossing.assign(st.agg_edges.size(), 0);
    st.file_line_diffs.assign(st.idx.file_count, FileLineDiff());
    st.watchdog = AgentWatchdogReport();
    st.changed_file_count = 0;
    st.changed_node_count = 0;
    st.git_diff_summary.clear();

    std::string dir = st.project_dir;
    if (dir.empty() && !st.index_path.empty()) {
        dir = fs::path(st.index_path).parent_path().string();
    }
    if (dir.empty()) return;

    struct Hunk { uint32_t s, e; int del_count; };
    struct GitDiffCache {
        std::string dir;
        uint64_t gen_ts = 0;
        DiffScope scope = DiffScope::WorkingTree;
        std::string ref_a, ref_b;
        std::string git_root;
        std::unordered_map<std::string, std::vector<Hunk>> changed_hunks;
        std::unordered_map<std::string, uint8_t> file_status; /* DiffKind */
        std::vector<std::string> deleted_files;
        bool valid = false;
    };
    static GitDiffCache s_cache;
    static std::mutex s_cache_mu;
    mc_prof_begin("git_diff_lock_wait");
    std::lock_guard<std::mutex> lk(s_cache_mu);
    mc_prof_end();

    bool cache_stale = !s_cache.valid || s_cache.dir != dir || s_cache.gen_ts != st.idx.generated_at ||
                       s_cache.scope != st.diff_scope || s_cache.ref_a != st.diff_ref_a || s_cache.ref_b != st.diff_ref_b;
    if (cache_stale) {
        s_cache.dir = dir;
        s_cache.gen_ts = st.idx.generated_at;
        s_cache.scope = st.diff_scope;
        s_cache.ref_a = st.diff_ref_a;
        s_cache.ref_b = st.diff_ref_b;
        s_cache.git_root.clear();
        s_cache.changed_hunks.clear();
        s_cache.file_status.clear();
        s_cache.deleted_files.clear();
        s_cache.valid = true;

        {
            MC_PROF_SCOPE("git_diff_rev_parse");
            std::string top_cmd = "GIT_TERMINAL_PROMPT=0 git -C " + sh_quote(dir) + " rev-parse --show-toplevel 2>/dev/null";
            FILE *fp = popen(top_cmd.c_str(), "r");
            if (!fp) return;
            char lbuf[1024] = {};
            if (fgets(lbuf, sizeof(lbuf), fp)) {
                size_t len = strlen(lbuf);
                while (len > 0 && (lbuf[len - 1] == '\n' || lbuf[len - 1] == '\r')) lbuf[--len] = '\0';
                s_cache.git_root = lbuf;
            }
            if (pclose(fp) != 0 || s_cache.git_root.empty()) { s_cache.git_root.clear(); return; }
        }
        FILE *fp = nullptr;
        char lbuf[1024] = {};

        std::error_code ec;
        fs::path root_p = fs::weakly_canonical(fs::path(s_cache.git_root), ec);
        if (!ec) s_cache.git_root = root_p.string();

        /* Determine git diff range expression */
        std::string range_args = "HEAD";
        if (st.diff_scope == DiffScope::LastCommit) {
            range_args = "HEAD~1 HEAD";
        } else if (st.diff_scope == DiffScope::BranchVsMain) {
            std::string mb_cmd = "GIT_TERMINAL_PROMPT=0 git -C " + sh_quote(s_cache.git_root) +
                                 " merge-base main HEAD 2>/dev/null || GIT_TERMINAL_PROMPT=0 git -C " +
                                 sh_quote(s_cache.git_root) + " merge-base master HEAD 2>/dev/null";
            FILE *mfp = popen(mb_cmd.c_str(), "r");
            std::string base_sha;
            if (mfp) {
                if (fgets(lbuf, sizeof(lbuf), mfp)) {
                    size_t l = strlen(lbuf);
                    while (l > 0 && (lbuf[l - 1] == '\n' || lbuf[l - 1] == '\r')) lbuf[--l] = '\0';
                    base_sha = lbuf;
                }
                pclose(mfp);
            }
            range_args = base_sha.empty() ? "HEAD~1 HEAD" : (base_sha + " HEAD");
        } else if (st.diff_scope == DiffScope::CustomRange && !st.diff_ref_a.empty()) {
            range_args = sh_quote(st.diff_ref_a) + " " + (st.diff_ref_b.empty() ? "HEAD" : sh_quote(st.diff_ref_b));
        }

        /* 1. Get exact Added / Modified / Deleted file statuses */
        {
            MC_PROF_SCOPE("git_diff_name_status");
            std::string ns_cmd = "GIT_TERMINAL_PROMPT=0 git -C " + sh_quote(s_cache.git_root) +
                                 " diff --name-status " + range_args + " -- 2>/dev/null";
            fp = popen(ns_cmd.c_str(), "r");
            if (fp) {
                while (fgets(lbuf, sizeof(lbuf), fp)) {
                    size_t len = strlen(lbuf);
                    while (len > 0 && (lbuf[len - 1] == '\n' || lbuf[len - 1] == '\r')) lbuf[--len] = '\0';
                    const char *t1 = strchr(lbuf, '\t');
                    if (!t1) continue;
                    char kind = lbuf[0];
                    const char *t2 = strchr(t1 + 1, '\t');
                    std::string rel = t2 ? std::string(t2 + 1) : std::string(t1 + 1);
                    if (kind == 'A') s_cache.file_status[rel] = (uint8_t)DiffKind::Added;
                    else if (kind == 'D') s_cache.deleted_files.push_back(rel);
                    else s_cache.file_status[rel] = (uint8_t)DiffKind::Modified;
                }
                pclose(fp);
            }
        }

        /* 2. Parse unified=0 hunks (skip on partial clones for historical scopes to avoid network blob fetches) */
        bool skip_hunks = st.git_history.is_partial_clone && (st.diff_scope != DiffScope::WorkingTree);
        {
            MC_PROF_SCOPE("git_diff_hunks");
            std::string diff_cmd = "GIT_TERMINAL_PROMPT=0 git -C " + sh_quote(s_cache.git_root) +
                                   " diff --unified=0 " + range_args + " -- 2>/dev/null";
            fp = skip_hunks ? nullptr : popen(diff_cmd.c_str(), "r");
            if (fp) {
                std::string cur_file;
                while (fgets(lbuf, sizeof(lbuf), fp)) {
                    if (strncmp(lbuf, "+++ b/", 6) == 0) {
                        cur_file = lbuf + 6;
                        while (!cur_file.empty() && (cur_file.back() == '\n' || cur_file.back() == '\r'))
                            cur_file.pop_back();
                    } else if (strncmp(lbuf, "+++ /dev/null", 13) == 0) {
                        cur_file.clear();
                    } else if (strncmp(lbuf, "@@ ", 3) == 0 && !cur_file.empty()) {
                        int del_cnt = 1;
                        const char *minus = strchr(lbuf + 3, '-');
                        if (minus) {
                            unsigned int os = 0, oc = 1;
                            if (sscanf(minus + 1, "%u,%u", &os, &oc) == 2) del_cnt = (int)oc;
                        }
                        const char *plus = strchr(lbuf + 3, '+');
                        if (plus) {
                            unsigned int ns = 0, nc = 1;
                            if (sscanf(plus + 1, "%u,%u", &ns, &nc) == 2) {
                                uint32_t ne = (nc == 0) ? ns : (ns + nc - 1);
                                s_cache.changed_hunks[cur_file].push_back({ns, ne, del_cnt});
                            } else if (sscanf(plus + 1, "%u", &ns) == 1) {
                                s_cache.changed_hunks[cur_file].push_back({ns, ns, del_cnt});
                            }
                        }
                    }
                }
                pclose(fp);
            }
        }

        /* 3. WorkingTree mode: also include untracked source files */
        if (st.diff_scope == DiffScope::WorkingTree) {
            MC_PROF_SCOPE("git_diff_status_untracked");
            std::string st_cmd = "GIT_TERMINAL_PROMPT=0 git -C " + sh_quote(s_cache.git_root) +
                                 " status --porcelain 2>/dev/null";
            fp = popen(st_cmd.c_str(), "r");
            if (fp) {
                while (fgets(lbuf, sizeof(lbuf), fp)) {
                    if (lbuf[0] == '?' && lbuf[1] == '?' && lbuf[2] == ' ') {
                        std::string rel = lbuf + 3;
                        while (!rel.empty() && (rel.back() == '\n' || rel.back() == '\r')) rel.pop_back();
                        s_cache.file_status[rel] = (uint8_t)DiffKind::Added;
                    }
                }
                pclose(fp);
            }
        }
    }

    if (s_cache.git_root.empty()) return;
    st.watchdog.deleted_files = s_cache.deleted_files;
    if (s_cache.changed_hunks.empty() && s_cache.file_status.empty() && s_cache.deleted_files.empty()) return;

    MC_PROF_SCOPE("git_diff_apply_nodes");

    std::error_code ec;
    const std::string &git_root = s_cache.git_root;
    std::string prefix = git_root;
    if (!prefix.empty() && prefix.back() != '/') prefix.push_back('/');

    std::vector<const std::vector<Hunk>*> file_hunks(st.idx.file_count, nullptr);
    std::set<uint32_t> touched_clusters;

    for (uint32_t fi = 0; fi < st.idx.file_count; fi++) {
        std::string p = st.idx.files[fi].path;
        std::string rel;
        if (p.rfind(prefix, 0) == 0) {
            rel = p.substr(prefix.size());
        } else {
            fs::path cp = fs::weakly_canonical(fs::path(p), ec);
            if (!ec) {
                std::string cs = cp.string();
                if (cs.rfind(prefix, 0) == 0) rel = cs.substr(prefix.size());
            }
        }
        if (rel.empty()) continue;

        uint8_t dk = 0;
        auto it_s = s_cache.file_status.find(rel);
        if (it_s != s_cache.file_status.end()) dk = it_s->second;
        auto it_h = s_cache.changed_hunks.find(rel);
        if (it_h != s_cache.changed_hunks.end() && !it_h->second.empty()) {
            file_hunks[fi] = &it_h->second;
            if (dk == 0) dk = (uint8_t)DiffKind::Modified;
            /* Record per-line diff markers for Inspector inline diff */
            auto &fld = st.file_line_diffs[fi];
            for (const auto &hk : it_h->second) {
                if (hk.del_count > 0) fld.del_at_lines.push_back(hk.s);
                uint32_t span = (hk.e >= hk.s) ? std::min<uint32_t>(hk.e - hk.s + 1, 500u) : 0u;
                for (uint32_t k = 0; k < span; k++) fld.added_lines.push_back(hk.s + k);
            }
        }
        if (dk != 0) {
            st.file_changed[fi] = dk;
            st.changed_file_count++;
            touched_clusters.insert(st.idx.files[fi].cluster);
            if (st.git_history.ready && fi < st.git_history.file_stats.size() &&
                st.git_history.file_stats[fi].thrash_score >= 0.6f) {
                st.watchdog.thrashing_files++;
            }
        }
    }
    st.watchdog.touched_subsystems = (int)touched_clusters.size();

    /* Map changed hunks onto functions & structs + compute bloat/orphan anomalies */
    for (size_t ni = 0; ni < st.nodes.size(); ni++) {
        const GraphNode &n = st.nodes[ni];
        uint32_t fi = n.is_struct ? st.idx.structs[n.row_idx].file_idx : st.idx.funcs[n.row_idx].file_idx;
        if (fi >= st.idx.file_count || !st.file_changed[fi]) continue;

        uint8_t fk = st.file_changed[fi];
        int added_lines_in_node = 0;
        bool matched = false;
        if (fk == (uint8_t)DiffKind::Added) {
            matched = true;
            added_lines_in_node = n.is_struct ? (int)st.idx.structs[n.row_idx].field_count : n.loc;
        } else if (file_hunks[fi]) {
            uint32_t s_ln = 0, e_ln = 0;
            if (n.is_struct) {
                const StructRow &sr = st.idx.structs[n.row_idx];
                s_ln = sr.line;
                e_ln = sr.line + sr.field_count + 14u;
            } else {
                const FuncRow &fr = st.idx.funcs[n.row_idx];
                s_ln = fr.line;
                e_ln = (fr.end_line >= fr.line) ? fr.end_line : fr.line;
            }
            if (s_ln > 0) {
                for (const auto &hk : *file_hunks[fi]) {
                    if (hk.s <= e_ln && hk.e >= s_ln) {
                        matched = true;
                        uint32_t lo = std::max(s_ln, hk.s);
                        uint32_t hi = std::min(e_ln, hk.e);
                        if (hi >= lo) added_lines_in_node += (int)(hi - lo + 1);
                    }
                }
            }
        }
        if (!matched) continue;

        st.node_changed[ni] = fk;
        st.changed_node_count++;
        if (n.is_unused) {
            st.watchdog.added_unused_count++;
            st.watchdog.orphan_nodes.push_back((int)ni);
        }
        if (n.is_struct && added_lines_in_node >= 4) {
            st.watchdog.bloated_structs++;
            st.watchdog.bloated_nodes.push_back((int)ni);
        } else if (!n.is_struct && (added_lines_in_node >= 60 || (fk == (uint8_t)DiffKind::Added && n.loc >= 120))) {
            st.watchdog.bloated_funcs++;
            st.watchdog.bloated_nodes.push_back((int)ni);
        }
    }

    /* Compute 1-hop blast radius & cross-boundary wall crossings from changed nodes */
    for (size_t ni = 0; ni < st.nodes.size(); ni++) {
        if (!st.node_changed[ni]) continue;
        uint32_t from_fi = st.nodes[ni].is_struct ? st.idx.structs[st.nodes[ni].row_idx].file_idx
                                                  : st.idx.funcs[st.nodes[ni].row_idx].file_idx;
        uint32_t from_cl = (from_fi < st.idx.file_count) ? st.idx.files[from_fi].cluster : 0;
        if (ni < st.node_adj_edges.size()) {
            for (int ei : st.node_adj_edges[ni]) {
                if (ei < 0 || (size_t)ei >= st.agg_edges.size()) continue;
                const AggEdge &ae = st.agg_edges[ei];
                int other = (ae.from_node == (int)ni) ? ae.to_node : ae.from_node;
                if (other >= 0 && (size_t)other < st.node_blast_radius.size()) {
                    st.node_blast_radius[other] = 1;
                }
                if (ae.from_node == (int)ni && ae.to_node >= 0 && (size_t)ae.to_node < st.nodes.size()) {
                    uint32_t to_fi = st.nodes[ae.to_node].is_struct ? st.idx.structs[st.nodes[ae.to_node].row_idx].file_idx
                                                                    : st.idx.funcs[st.nodes[ae.to_node].row_idx].file_idx;
                    uint32_t to_cl = (to_fi < st.idx.file_count) ? st.idx.files[to_fi].cluster : from_cl;
                    if (to_cl != from_cl) {
                        st.edge_wall_crossing[ei] = 1;
                        st.watchdog.wall_crossings++;
                    }
                }
            }
        }
    }

    char sbuf[192];
    snprintf(sbuf, sizeof(sbuf), "%s: %d files, %d symbols%s",
             diff_scope_label(st.diff_scope), st.changed_file_count, st.changed_node_count,
             s_cache.deleted_files.empty() ? "" : " (+del)");
    st.git_diff_summary = sbuf;
}
