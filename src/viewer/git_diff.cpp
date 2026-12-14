#include "viewer_state.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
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

void viewer_refresh_git_diff(ViewerState &st) {
    st.file_changed.assign(st.idx.file_count, 0);
    st.node_changed.assign(st.nodes.size(), 0);
    st.node_blast_radius.assign(st.nodes.size(), 0);
    st.changed_file_count = 0;
    st.changed_node_count = 0;
    st.git_diff_summary.clear();

    std::string dir = st.project_dir;
    if (dir.empty() && !st.index_path.empty()) {
        dir = fs::path(st.index_path).parent_path().string();
    }
    if (dir.empty()) return;

    struct Hunk { uint32_t s, e; };
    struct GitDiffCache {
        std::string dir;
        uint64_t gen_ts = 0;
        std::string git_root;
        std::unordered_map<std::string, std::vector<Hunk>> changed_hunks;
        std::unordered_map<std::string, bool> whole_file_changed;
        bool valid = false;
    };
    static GitDiffCache s_cache;
    static std::mutex s_cache_mu;
    std::lock_guard<std::mutex> lk(s_cache_mu);

    if (!s_cache.valid || s_cache.dir != dir || s_cache.gen_ts != st.idx.generated_at) {
        s_cache.dir = dir;
        s_cache.gen_ts = st.idx.generated_at;
        s_cache.git_root.clear();
        s_cache.changed_hunks.clear();
        s_cache.whole_file_changed.clear();
        s_cache.valid = true;

        /* Check if inside a git repository and get its canonical toplevel */
        std::string top_cmd = "git -C " + sh_quote(dir) + " rev-parse --show-toplevel 2>/dev/null";
        FILE *fp = popen(top_cmd.c_str(), "r");
        if (!fp) return;
        char lbuf[1024] = {};
        if (fgets(lbuf, sizeof(lbuf), fp)) {
            size_t len = strlen(lbuf);
            while (len > 0 && (lbuf[len - 1] == '\n' || lbuf[len - 1] == '\r')) lbuf[--len] = '\0';
            s_cache.git_root = lbuf;
        }
        if (pclose(fp) != 0 || s_cache.git_root.empty()) { s_cache.git_root.clear(); return; }

        std::error_code ec;
        fs::path root_p = fs::weakly_canonical(fs::path(s_cache.git_root), ec);
        if (!ec) s_cache.git_root = root_p.string();

        /* 1. Parse git diff --unified=0 HEAD (staged + unstaged working tree changes vs HEAD) */
        std::string diff_cmd = "git -C " + sh_quote(s_cache.git_root) + " diff --unified=0 HEAD -- 2>/dev/null";
        fp = popen(diff_cmd.c_str(), "r");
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
                    const char *plus = strchr(lbuf + 3, '+');
                    if (plus) {
                        unsigned int ns = 0, nc = 1;
                        if (sscanf(plus + 1, "%u,%u", &ns, &nc) == 2) {
                            uint32_t ne = (nc == 0) ? ns : (ns + nc - 1);
                            s_cache.changed_hunks[cur_file].push_back({ns, ne});
                        } else if (sscanf(plus + 1, "%u", &ns) == 1) {
                            s_cache.changed_hunks[cur_file].push_back({ns, ns});
                        }
                    }
                }
            }
            pclose(fp);
        }

        /* 2. Also include untracked source files via git status --porcelain */
        std::string st_cmd = "git -C " + sh_quote(s_cache.git_root) + " status --porcelain 2>/dev/null";
        fp = popen(st_cmd.c_str(), "r");
        if (fp) {
            while (fgets(lbuf, sizeof(lbuf), fp)) {
                if (lbuf[0] == '?' && lbuf[1] == '?' && lbuf[2] == ' ') {
                    std::string rel = lbuf + 3;
                    while (!rel.empty() && (rel.back() == '\n' || rel.back() == '\r')) rel.pop_back();
                    s_cache.whole_file_changed[rel] = true;
                }
            }
            pclose(fp);
        }
    }

    if (s_cache.git_root.empty()) return;
    std::error_code ec;
    const std::string &git_root = s_cache.git_root;
    const auto &changed_hunks = s_cache.changed_hunks;
    const auto &whole_file_changed = s_cache.whole_file_changed;

    if (changed_hunks.empty() && whole_file_changed.empty()) return;

    /* 3. Map changed files & hunks onto indexed files */
    std::vector<const std::vector<Hunk>*> file_hunks(st.idx.file_count, nullptr);
    std::vector<bool> file_whole(st.idx.file_count, false);
    std::string prefix = git_root;
    if (!prefix.empty() && prefix.back() != '/') prefix.push_back('/');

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

        bool hit = false;
        auto it_w = whole_file_changed.find(rel);
        if (it_w != whole_file_changed.end()) {
            file_whole[fi] = true;
            hit = true;
        }
        auto it_h = changed_hunks.find(rel);
        if (it_h != changed_hunks.end() && !it_h->second.empty()) {
            file_hunks[fi] = &it_h->second;
            hit = true;
        }
        if (hit) {
            st.file_changed[fi] = 1;
            st.changed_file_count++;
        }
    }

    /* 4. Map changed hunks onto functions & structs */
    for (size_t ni = 0; ni < st.nodes.size(); ni++) {
        const GraphNode &n = st.nodes[ni];
        uint32_t fi = n.is_struct ? st.idx.structs[n.row_idx].file_idx : st.idx.funcs[n.row_idx].file_idx;
        if (fi >= st.idx.file_count || !st.file_changed[fi]) continue;

        if (file_whole[fi]) {
            st.node_changed[ni] = 1;
            st.changed_node_count++;
            continue;
        }
        if (!file_hunks[fi]) continue;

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
        if (s_ln == 0) continue;

        for (const auto &hk : *file_hunks[fi]) {
            if (hk.s <= e_ln && hk.e >= s_ln) {
                st.node_changed[ni] = 1;
                st.changed_node_count++;
                break;
            }
        }
    }

    /* 5. Compute 1-hop blast radius from changed nodes */
    for (size_t ni = 0; ni < st.nodes.size(); ni++) {
        if (!st.node_changed[ni]) continue;
        if (ni < st.node_adj_edges.size()) {
            for (int ei : st.node_adj_edges[ni]) {
                const AggEdge &ae = st.agg_edges[ei];
                if (ae.from_node >= 0 && ae.from_node < (int)st.node_blast_radius.size())
                    st.node_blast_radius[ae.from_node] = 1;
                if (ae.to_node >= 0 && ae.to_node < (int)st.node_blast_radius.size())
                    st.node_blast_radius[ae.to_node] = 1;
            }
        }
    }

    char sbuf[96];
    snprintf(sbuf, sizeof(sbuf), "%d file(s), %d symbol(s) changed vs HEAD",
             st.changed_file_count, st.changed_node_count);
    st.git_diff_summary = sbuf;
}
