/*
 * Structural & Hunk-level Git Diff Engine (Milestone 2: zero popen, zero static cache):
 *   - Uses os_proc_run() with direct argv[], --no-optional-locks, 5 s timeout,
 *     8 MB output cap, GIT_TERMINAL_PROMPT=0, and instant cancel_flag support.
 *   - Supports Working Tree (HEAD), Last Commit (HEAD~1..HEAD), Branch vs main/master,
 *     and Custom ref ranges (A..B).
 */
#include "viewer_state.h"
#include "mc_prof.h"
#include "os_proc.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

static const char *diff_scope_label(DiffScope sc) {
    switch (sc) {
        case DiffScope::WorkingTree:  return "Working Tree";
        case DiffScope::LastCommit:   return "Last Commit";
        case DiffScope::BranchVsMain: return "Branch vs Main";
        case DiffScope::CustomRange:  return "Custom Range";
    }
    return "Diff";
}

struct GitDiffHunk { uint32_t s, e; int del_count; };

static std::string run_git_trim(const std::string &dir, const char *const *argv,
                                const volatile int *cancel_flag, int timeout_ms = 5000) {
    OsProcOpts opts = {};
    opts.cwd = dir.c_str();
    opts.timeout_ms = timeout_ms;
    opts.max_bytes = 64 * 1024;
    opts.git_safe_env = 1;
    opts.cancel_flag = cancel_flag;
    OsProcResult res;
    if (!os_proc_run(argv, &opts, &res)) return "";
    std::string out;
    if (res.exit_code == 0 && res.out) {
        out.assign(res.out, res.len);
        while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' '))
            out.pop_back();
    }
    os_proc_free(&res);
    return out;
}

template <typename Fn>
static void for_each_line(const char *buf, size_t len, Fn &&cb) {
    size_t i = 0;
    while (i < len) {
        size_t s = i;
        while (i < len && buf[i] != '\n') i++;
        size_t e = i;
        if (e > s && buf[e - 1] == '\r') e--;
        cb(buf + s, e - s);
        if (i < len && buf[i] == '\n') i++;
    }
}

void viewer_refresh_git_diff_cancellable(ViewerState &st, const volatile int *cancel_flag) {
    st.file_changed.assign(st.idx.file_count, 0);
    st.node_changed.assign(st.nodes.size(), 0);
    st.node_blast_radius.assign(st.nodes.size(), 0);
    st.edge_wall_crossing.assign(st.agg_edges.size(), 0);
    st.file_line_diffs.assign(st.idx.file_count, {});
    st.changed_file_count = 0;
    st.changed_node_count = 0;
    st.git_diff_summary.clear();
    st.watchdog = {};
    if (st.idx.file_count == 0) return;

    std::string dir = st.project_dir;
    if (dir.empty() && !st.index_path.empty()) {
        dir = fs::path(st.index_path).parent_path().string();
    }
    if (dir.empty()) dir = ".";

    std::string git_root;
    {
        MC_PROF_SCOPE("git_diff_rev_parse");
        const char *argv[] = { "git", "--no-optional-locks", "rev-parse", "--show-toplevel", nullptr };
        git_root = run_git_trim(dir, argv, cancel_flag, 3000);
    }
    if (git_root.empty() || (cancel_flag && *cancel_flag)) return;

    std::error_code ec;
    fs::path root_p = fs::weakly_canonical(fs::path(git_root), ec);
    if (!ec) git_root = root_p.string();

    /* Determine git diff range argv tokens (direct argv, zero shell quoting!) */
    std::string ref1 = "HEAD", ref2;
    if (st.diff_scope == DiffScope::LastCommit) {
        ref1 = "HEAD~1"; ref2 = "HEAD";
    } else if (st.diff_scope == DiffScope::BranchVsMain) {
        const char *mb_main[]   = { "git", "--no-optional-locks", "merge-base", "main", "HEAD", nullptr };
        const char *mb_master[] = { "git", "--no-optional-locks", "merge-base", "master", "HEAD", nullptr };
        std::string base_sha = run_git_trim(git_root, mb_main, cancel_flag, 3000);
        if (base_sha.empty()) base_sha = run_git_trim(git_root, mb_master, cancel_flag, 3000);
        ref1 = base_sha.empty() ? "HEAD~1" : base_sha;
        ref2 = "HEAD";
    } else if (st.diff_scope == DiffScope::CustomRange && !st.diff_ref_a.empty()) {
        ref1 = st.diff_ref_a;
        ref2 = st.diff_ref_b.empty() ? "HEAD" : st.diff_ref_b;
    }

    std::unordered_map<std::string, uint8_t> file_status;
    std::unordered_map<std::string, std::vector<GitDiffHunk>> changed_hunks;
    std::vector<std::string> deleted_files;

    OsProcOpts proc_opts = {};
    proc_opts.cwd = git_root.c_str();
    proc_opts.timeout_ms = 5000;
    proc_opts.max_bytes = 8u * 1024u * 1024u;
    proc_opts.git_safe_env = 1;
    proc_opts.cancel_flag = cancel_flag;

    /* 1. Exact Added / Modified / Deleted file statuses */
    {
        MC_PROF_SCOPE("git_diff_name_status");
        const char *argv[10];
        int ac = 0;
        argv[ac++] = "git";
        argv[ac++] = "--no-optional-locks";
        argv[ac++] = "diff";
        argv[ac++] = "--name-status";
        argv[ac++] = ref1.c_str();
        if (!ref2.empty()) argv[ac++] = ref2.c_str();
        argv[ac++] = "--";
        argv[ac++] = nullptr;

        OsProcResult res;
        if (os_proc_run(argv, &proc_opts, &res)) {
            if (res.out && res.len > 0) {
                for_each_line(res.out, res.len, [&](const char *ln, size_t n) {
                    if (n < 3) return;
                    const char *t1 = (const char *)memchr(ln, '\t', n);
                    if (!t1) return;
                    char kind = ln[0];
                    size_t rem = n - (size_t)((t1 + 1) - ln);
                    const char *t2 = (const char *)memchr(t1 + 1, '\t', rem);
                    std::string rel = t2 ? std::string(t2 + 1, (size_t)((ln + n) - (t2 + 1)))
                                         : std::string(t1 + 1, rem);
                    if (kind == 'A') file_status[rel] = (uint8_t)DiffKind::Added;
                    else if (kind == 'D') deleted_files.push_back(rel);
                    else file_status[rel] = (uint8_t)DiffKind::Modified;
                });
            }
            os_proc_free(&res);
        }
    }
    if (cancel_flag && *cancel_flag) return;

    /* 2. Unified=0 hunks (skip on partial clones for historical scopes to avoid blob network fetches) */
    bool skip_hunks = st.git_history.is_partial_clone && (st.diff_scope != DiffScope::WorkingTree);
    if (!skip_hunks) {
        MC_PROF_SCOPE("git_diff_hunks");
        const char *argv[10];
        int ac = 0;
        argv[ac++] = "git";
        argv[ac++] = "--no-optional-locks";
        argv[ac++] = "diff";
        argv[ac++] = "--unified=0";
        argv[ac++] = ref1.c_str();
        if (!ref2.empty()) argv[ac++] = ref2.c_str();
        argv[ac++] = "--";
        argv[ac++] = nullptr;

        OsProcResult res;
        if (os_proc_run(argv, &proc_opts, &res)) {
            if (res.out && res.len > 0) {
                std::string cur_file;
                for_each_line(res.out, res.len, [&](const char *ln, size_t n) {
                    if (n > 6 && memcmp(ln, "+++ b/", 6) == 0) {
                        cur_file.assign(ln + 6, n - 6);
                    } else if (n >= 13 && memcmp(ln, "+++ /dev/null", 13) == 0) {
                        cur_file.clear();
                    } else if (n > 3 && memcmp(ln, "@@ ", 3) == 0 && !cur_file.empty()) {
                        char tmp[128];
                        size_t cl = n < sizeof(tmp) - 1 ? n : sizeof(tmp) - 1;
                        memcpy(tmp, ln, cl); tmp[cl] = '\0';
                        int del_cnt = 1;
                        const char *minus = strchr(tmp + 3, '-');
                        if (minus) {
                            unsigned int os = 0, oc = 1;
                            if (sscanf(minus + 1, "%u,%u", &os, &oc) == 2) del_cnt = (int)oc;
                        }
                        const char *plus = strchr(tmp + 3, '+');
                        if (plus) {
                            unsigned int ns = 0, nc = 1;
                            if (sscanf(plus + 1, "%u,%u", &ns, &nc) == 2) {
                                uint32_t ne = (nc == 0) ? ns : (ns + nc - 1);
                                changed_hunks[cur_file].push_back({ns, ne, del_cnt});
                            } else if (sscanf(plus + 1, "%u", &ns) == 1) {
                                changed_hunks[cur_file].push_back({ns, ns, del_cnt});
                            }
                        }
                    }
                });
            }
            os_proc_free(&res);
        }
    }
    if (cancel_flag && *cancel_flag) return;

    /* 3. WorkingTree mode: also include untracked files (fast --untracked-files=normal) */
    if (st.diff_scope == DiffScope::WorkingTree) {
        MC_PROF_SCOPE("git_diff_status_untracked");
        const char *argv[] = { "git", "--no-optional-locks", "status", "--porcelain", "-uno", nullptr };
        /* Note: -uno skips expensive untracked dir walk on huge Unity repos; use ls-files only if small */
        (void)argv;
        const char *ls_argv[] = { "git", "--no-optional-locks", "ls-files", "--others", "--exclude-standard", nullptr };
        OsProcResult res;
        if (os_proc_run(ls_argv, &proc_opts, &res)) {
            if (res.out && res.len > 0) {
                for_each_line(res.out, res.len, [&](const char *ln, size_t n) {
                    if (n > 0) file_status[std::string(ln, n)] = (uint8_t)DiffKind::Added;
                });
            }
            os_proc_free(&res);
        }
    }

    st.watchdog.deleted_files = std::move(deleted_files);
    if (changed_hunks.empty() && file_status.empty() && st.watchdog.deleted_files.empty()) return;

    MC_PROF_SCOPE("git_diff_apply_nodes");
    std::string prefix = git_root;
    if (!prefix.empty() && prefix.back() != '/') prefix.push_back('/');

    std::vector<const std::vector<GitDiffHunk>*> file_hunks(st.idx.file_count, nullptr);
    std::set<uint32_t> touched_clusters;

    for (uint32_t fi = 0; fi < st.idx.file_count; fi++) {
        const char *p = st.idx.files[fi].path;
        size_t plen = strlen(p);
        std::string rel;
        if (plen > prefix.size() && memcmp(p, prefix.data(), prefix.size()) == 0) {
            rel.assign(p + prefix.size(), plen - prefix.size());
        } else {
            fs::path cp = fs::weakly_canonical(fs::path(p), ec);
            if (!ec) {
                std::string cs = cp.string();
                if (cs.rfind(prefix, 0) == 0) rel = cs.substr(prefix.size());
            }
        }
        if (rel.empty()) continue;

        uint8_t dk = 0;
        auto it_s = file_status.find(rel);
        if (it_s != file_status.end()) dk = it_s->second;
        auto it_h = changed_hunks.find(rel);
        if (it_h != changed_hunks.end() && !it_h->second.empty()) {
            file_hunks[fi] = &it_h->second;
            if (dk == 0) dk = (uint8_t)DiffKind::Modified;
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
             st.watchdog.deleted_files.empty() ? "" : " (+del)");
    st.git_diff_summary = sbuf;
}

void viewer_refresh_git_diff(ViewerState &st) {
    viewer_refresh_git_diff_cancellable(st, nullptr);
}
