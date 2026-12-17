#include "viewer_state.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

static std::string trim_ws(const std::string &s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

static std::string expand_make_vars(const std::string &in, const std::map<std::string, std::string> &vars) {
    std::string cur = in;
    for (int pass = 0; pass < 4; pass++) {
        std::string next;
        bool changed = false;
        for (size_t i = 0; i < cur.size(); ) {
            if (cur[i] == '$' && i + 1 < cur.size() && (cur[i + 1] == '(' || cur[i + 1] == '{')) {
                char close = (cur[i + 1] == '(') ? ')' : '}';
                size_t end = cur.find(close, i + 2);
                if (end != std::string::npos) {
                    std::string vname = cur.substr(i + 2, end - (i + 2));
                    auto it = vars.find(vname);
                    if (it != vars.end()) {
                        next += it->second;
                        changed = true;
                        i = end + 1;
                        continue;
                    }
                }
            }
            next.push_back(cur[i++]);
        }
        cur = std::move(next);
        if (!changed) break;
    }
    return cur;
}

static int match_file_token(const CodebaseIndex &idx, const std::string &tok, const std::string &root_dir) {
    if (tok.empty()) return -1;
    /* Strip quotes or leading ./ */
    std::string t = viewer_norm_slashes(tok);
    while (!t.empty() && (t.front() == '"' || t.front() == '\'')) t.erase(t.begin());
    while (!t.empty() && (t.back() == '"' || t.back() == '\'' || t.back() == ',' || t.back() == ';')) t.pop_back();
    if (t.rfind("./", 0) == 0) t = t.substr(2);
    if (t.size() < 3) return -1;

    /* Map .o object targets to matching .c/.cpp source by stem */
    bool is_obj = (t.size() > 2 && t.substr(t.size() - 2) == ".o");
    std::string obj_stem;
    if (is_obj) {
        size_t sl = t.rfind('/');
        std::string base = (sl != std::string::npos) ? t.substr(sl + 1) : t;
        obj_stem = base.substr(0, base.size() - 2);
    }

    std::string nr = viewer_norm_slashes(root_dir);
    for (uint32_t fi = 0; fi < idx.file_count; fi++) {
        std::string p = viewer_norm_slashes(idx.files[fi].path);
        if (!is_obj) {
            if (p == t) return (int)fi;
            if (p.size() > t.size() && p.compare(p.size() - t.size(), t.size(), t) == 0 &&
                p[p.size() - t.size() - 1] == '/')
                return (int)fi;
            if (!nr.empty() && p == (nr + "/" + t)) return (int)fi;
        } else {
            size_t sl = p.rfind('/');
            std::string base = (sl != std::string::npos) ? p.substr(sl + 1) : p;
            size_t dot = base.rfind('.');
            if (dot != std::string::npos && base.substr(0, dot) == obj_stem &&
                (base.substr(dot) == ".c" || base.substr(dot) == ".cpp" || base.substr(dot) == ".cc")) {
                return (int)fi;
            }
        }
    }
    return -1;
}

static void populate_target_reachability(ViewerState &st, BuildTarget &bt) {
    const CodebaseIndex &idx = st.idx;
    bt.node_included.assign(st.nodes.size(), false);

    /* 1. Propagate #include headers transitively from included source files */
    bool changed = true;
    for (int iter = 0; iter < 6 && changed; iter++) {
        changed = false;
        for (uint32_t fi = 0; fi < idx.file_count; fi++) {
            if (!bt.file_included[fi] || fi >= st.file_includes.size()) continue;
            for (const auto &inc : st.file_includes[fi]) {
                if (inc.size() < 3) continue;
                bool is_quoted = (inc.front() == '"');
                std::string hdr = viewer_norm_slashes(inc.substr(1, inc.size() - 2));
                bool matched_local = false;
                if (is_quoted) {
                    std::string fdir = viewer_norm_slashes(idx.files[fi].path);
                    size_t sl = fdir.rfind('/');
                    fdir = (sl != std::string::npos) ? fdir.substr(0, sl) : "";
                    std::string rel_cand = fdir.empty() ? hdr : (fdir + "/" + hdr);
                    for (uint32_t hi = 0; hi < idx.file_count; hi++) {
                        if (viewer_norm_slashes(idx.files[hi].path) == rel_cand) {
                            if (!bt.file_included[hi]) { bt.file_included[hi] = true; changed = true; }
                            matched_local = true;
                            break;
                        }
                    }
                }
                if (!matched_local) {
                    for (uint32_t hi = 0; hi < idx.file_count; hi++) {
                        if (bt.file_included[hi]) continue;
                        std::string hp = viewer_norm_slashes(idx.files[hi].path);
                        if (hp == hdr || (hp.size() > hdr.size() &&
                            hp.compare(hp.size() - hdr.size(), hdr.size(), hdr) == 0 &&
                            hp[hp.size() - hdr.size() - 1] == '/')) {
                            bt.file_included[hi] = true;
                            changed = true;
                        }
                    }
                }
            }
        }
    }

    /* 2. Mark all nodes defined in target source files as included */
    std::vector<int> q;
    for (size_t i = 0; i < st.nodes.size(); i++) {
        const GraphNode &n = st.nodes[i];
        uint32_t fidx = n.is_struct ? idx.structs[n.row_idx].file_idx : idx.funcs[n.row_idx].file_idx;
        if (fidx < idx.file_count && bt.file_included[fidx]) {
            /* Functions in .c/.cpp target TUs are definitely linked; header functions/structs get verified below */
            if (!idx.files[fidx].is_header) {
                bt.node_included[i] = true;
                q.push_back((int)i);
            }
        }
    }

    /* 3. Include structs & header functions directly touched by target TUs */
    for (size_t head = 0; head < q.size(); head++) {
        int u = q[head];
        for (int ei : st.node_adj_edges[u]) {
            const AggEdge &ae = st.agg_edges[ei];
            if (ae.from_node != u) continue;
            int v = ae.to_node;
            uint32_t vf = st.nodes[v].is_struct ? idx.structs[st.nodes[v].row_idx].file_idx
                                                : idx.funcs[st.nodes[v].row_idx].file_idx;
            if (vf < idx.file_count && bt.file_included[vf] && !bt.node_included[v]) {
                bt.node_included[v] = true;
                q.push_back(v);
            }
        }
    }

    /* Also include any structs defined in included headers that are field types of included structs */
    for (size_t i = 0; i < st.nodes.size(); i++) {
        if (!st.nodes[i].is_struct || bt.node_included[i]) continue;
        const StructRow &sr = idx.structs[st.nodes[i].row_idx];
        if (sr.file_idx >= idx.file_count || !bt.file_included[sr.file_idx]) continue;
        for (size_t j = 0; j < st.nodes.size(); j++) {
            if (!st.nodes[j].is_struct || !bt.node_included[j]) continue;
            const StructRow &owner = idx.structs[st.nodes[j].row_idx];
            for (uint32_t k = 0; k < owner.field_count; k++) {
                uint32_t fi = owner.field_start + k;
                if (fi < idx.field_count && strstr(idx.fields[fi].type_spelling, sr.name)) {
                    bt.node_included[i] = true;
                    break;
                }
            }
            if (bt.node_included[i]) break;
        }
    }
}

void viewer_discover_targets(ViewerState &st) {
    st.targets.clear();
    if (st.idx.file_count == 0) return;

    fs::path idx_dir = fs::path(st.index_path).parent_path();
    if (idx_dir.empty()) idx_dir = ".";
    std::error_code ec;
    fs::path cidx = fs::weakly_canonical(idx_dir, ec);
    std::string root_dir = viewer_norm_slashes(ec ? idx_dir.string() : cidx.string());

    /* 1. Try parsing Makefile */
    fs::path mk = idx_dir / "Makefile";
    if (fs::exists(mk, ec)) {
        McMappedFile mf;
        std::vector<std::string> raw_lines;
        if (mc_mmap_open(mk.string().c_str(), &mf)) {
            const char *cur = mf.data;
            const char *end = mf.data + mf.size;
            const char *lp = nullptr;
            uint32_t llen = 0;
            std::string acc;
            while (mc_next_line(&cur, end, &lp, &llen)) {
                if (llen > 0 && lp[llen - 1] == '\\') {
                    acc.append(lp, llen - 1);
                    acc.push_back(' ');
                } else {
                    acc.append(lp, llen);
                    raw_lines.push_back(std::move(acc));
                    acc.clear();
                }
            }
            if (!acc.empty()) raw_lines.push_back(std::move(acc));
            mc_mmap_close(&mf);
        }

        std::map<std::string, std::string> vars;
        for (const auto &l : raw_lines) {
            if (l.empty() || l[0] == '#' || l[0] == '\t') continue;
            size_t eq = l.find('=');
            size_t col = l.find(':');
            if (eq != std::string::npos && (col == std::string::npos || eq < col || (col + 1 == eq))) {
                size_t name_end = eq;
                if (name_end > 0 && (l[name_end - 1] == ':' || l[name_end - 1] == '?' || l[name_end - 1] == '+'))
                    name_end--;
                std::string k = trim_ws(l.substr(0, name_end));
                std::string v = trim_ws(l.substr(eq + 1));
                if (!k.empty()) vars[k] = v;
            }
        }

        /* Extract rules and their recipes */
        struct Rule { std::string name; std::string text; };
        std::vector<Rule> rules;
        for (const auto &l : raw_lines) {
            if (l.empty() || l[0] == '#') continue;
            if (l[0] == '\t') {
                if (!rules.empty()) rules.back().text += " " + expand_make_vars(l, vars);
            } else {
                size_t col = l.find(':');
                size_t eq = l.find('=');
                if (col != std::string::npos && (eq == std::string::npos || col < eq) &&
                    !(col + 1 < l.size() && l[col + 1] == '=')) {
                    std::string tname = trim_ws(expand_make_vars(l.substr(0, col), vars));
                    bool is_intermediate = (tname.size() > 2 &&
                        (tname.substr(tname.size() - 2) == ".o" ||
                         tname.substr(tname.size() - 2) == ".a" ||
                         tname.substr(tname.size() - 2) == ".d"));
                    if (tname.empty() || tname[0] == '.' || tname.find('%') != std::string::npos || is_intermediate) {
                        rules.push_back({"", ""});
                        continue;
                    }
                    std::string prereqs = expand_make_vars(l.substr(col + 1), vars);
                    rules.push_back({tname, prereqs});
                }
            }
        }

        for (const auto &r : rules) {
            if (r.name.empty() || r.name == "all" || r.name == "clean" || r.name == "distclean" || r.name == "test")
                continue;
            BuildTarget bt;
            bt.name = r.name;
            bt.file_included.assign(st.idx.file_count, false);
            std::istringstream iss(r.text);
            std::string tok;
            while (iss >> tok) {
                int fi = match_file_token(st.idx, tok, root_dir);
                if (fi >= 0 && !st.idx.files[fi].is_header) {
                    if (!bt.file_included[fi]) {
                        bt.file_included[fi] = true;
                        bt.source_file_count++;
                    }
                }
            }
            if (bt.source_file_count > 0) {
                populate_target_reachability(st, bt);
                st.targets.push_back(std::move(bt));
            }
        }
    }

    /* 2. Fallback: create targets from main() entry points if Makefile yielded none */
    if (st.targets.empty()) {
        for (size_t i = 0; i < st.nodes.size(); i++) {
            if (st.nodes[i].role != NodeRole::EntryPoint) continue;
            uint32_t fid = st.idx.funcs[st.nodes[i].row_idx].file_idx;
            if (fid >= st.idx.file_count) continue;
            BuildTarget bt;
            bt.name = std::string("entry: ") + viewer_node_file_base(st, (int)i);
            bt.file_included.assign(st.idx.file_count, false);
            bt.file_included[fid] = true;
            bt.source_file_count = 1;
            /* Add files reachable via call graph from this main() */
            std::vector<int> q = { (int)i };
            std::vector<bool> vis(st.nodes.size(), false);
            vis[i] = true;
            for (size_t h = 0; h < q.size(); h++) {
                int u = q[h];
                for (int ei : st.node_adj_edges[u]) {
                    const AggEdge &ae = st.agg_edges[ei];
                    if (ae.from_node != u) continue;
                    int v = ae.to_node;
                    if (!vis[v]) {
                        vis[v] = true;
                        q.push_back(v);
                        uint32_t vf = st.nodes[v].is_struct ? st.idx.structs[st.nodes[v].row_idx].file_idx
                                                            : st.idx.funcs[st.nodes[v].row_idx].file_idx;
                        if (vf < st.idx.file_count) bt.file_included[vf] = true;
                    }
                }
            }
            populate_target_reachability(st, bt);
            st.targets.push_back(std::move(bt));
        }
    }

    if (st.active_target >= (int)st.targets.size()) st.active_target = -1;
}

bool viewer_node_in_active_target(const ViewerState &st, int node_idx) {
    if (st.active_target < 0 || st.active_target >= (int)st.targets.size()) return true;
    const BuildTarget &bt = st.targets[st.active_target];
    if (node_idx < 0 || node_idx >= (int)bt.node_included.size()) return true;
    return bt.node_included[node_idx];
}

bool viewer_container_in_active_target(const ViewerState &st, const ContainerBox &c) {
    if (st.view_mode == ViewMode::Codepath) return true;
    if (st.active_target < 0 || st.active_target >= (int)st.targets.size()) return true;
    const BuildTarget &bt = st.targets[st.active_target];
    if (c.is_struct_container) {
        if (c.id < st.struct_to_node.size() && st.struct_to_node[c.id] >= 0)
            return viewer_node_in_active_target(st, st.struct_to_node[c.id]);
        return false;
    }
    if (c.id < bt.file_included.size()) return bt.file_included[c.id];
    return false;
}
