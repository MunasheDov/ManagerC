#include "viewer_state.h"
#include "mc_prof.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>

/* Zero-allocation open-addressed hash table (uint64_t -> int) for O(E) edge aggregation. */
struct FlatU64Map {
    static constexpr uint64_t EMPTY = ~0ull;
    std::vector<uint64_t> keys;
    std::vector<int> vals;
    size_t mask = 0;

    void init(size_t expected) {
        size_t cap = 64;
        while (cap < expected * 2) cap <<= 1;
        keys.assign(cap, EMPTY);
        vals.assign(cap, -1);
        mask = cap - 1;
    }

    static inline size_t mix(uint64_t k) {
        k ^= k >> 33;
        k *= 0xff51afd7ed558ccdull;
        k ^= k >> 33;
        return (size_t)k;
    }

    inline int find_or_insert(uint64_t k, int new_val, bool &inserted) {
        size_t slot = mix(k) & mask;
        while (true) {
            uint64_t cur = keys[slot];
            if (cur == EMPTY) {
                keys[slot] = k;
                vals[slot] = new_val;
                inserted = true;
                return new_val;
            }
            if (cur == k) {
                inserted = false;
                return vals[slot];
            }
            slot = (slot + 1) & mask;
        }
    }
};

static std::string basename_of(const char *path) {
    if (!path) return "";
    const char *s = strrchr(path, '/');
    return s ? std::string(s + 1) : std::string(path);
}

const char *viewer_lens_name(ColorLens lens) {
    switch (lens) {
        case ColorLens::Role:         return "Role (Default)";
        case ColorLens::DiffStatus:   return "Diff (+/-/~)";
        case ColorLens::ActivityHeat: return "Activity Heat";
        case ColorLens::AgeSediment:  return "Age / Sediment";
        case ColorLens::BlameAuthor:  return "Author (Blame)";
        case ColorLens::Language:     return "Language";
        default:                      return "Role";
    }
}

bool viewer_file_passes_filter(const ViewerState &st, uint32_t file_idx) {
    if (file_idx >= st.idx.file_count) return true;
    const FilterState &f = st.filters;
    if (st.active_lang != 0) {
        if ((int)viewer_file_lang(st.idx.files[file_idx].path) != st.active_lang) return false;
    }
    if (st.filter_changed_only) {
        if (file_idx >= st.file_changed.size() || !st.file_changed[file_idx]) return false;
    }
    if (st.git_history.ready && file_idx < st.git_history.file_stats.size()) {
        const FileHistoryStats &hs = st.git_history.file_stats[file_idx];
        if (f.fossils_only && !hs.is_fossil) return false;
        if (f.max_age_days > 0.0f && (hs.last_touch_ts == 0 || hs.age_days > f.max_age_days)) return false;
        if (f.min_age_days > 0.0f && hs.last_touch_ts > 0 && hs.age_days < f.min_age_days) return false;
        if (f.author_idx == -2) {
            if (hs.dominant_author < 0 || hs.dominant_author >= (int)st.git_history.authors.size() ||
                !st.git_history.authors[hs.dominant_author].is_agent) return false;
        } else if (f.author_idx >= 0) {
            if (hs.dominant_author != f.author_idx) return false;
        }
    } else if (f.fossils_only || f.author_idx != -1 || f.max_age_days > 0.0f || f.min_age_days > 0.0f) {
        return false;
    }
    return true;
}

bool viewer_node_passes_filter(const ViewerState &st, int node_idx) {
    if (node_idx < 0 || node_idx >= (int)st.nodes.size()) return true;
    const GraphNode &n = st.nodes[node_idx];
    const FilterState &f = st.filters;
    uint32_t fidx = n.is_struct ? st.idx.structs[n.row_idx].file_idx : st.idx.funcs[n.row_idx].file_idx;
    if (st.active_lang != 0 && (int)viewer_node_lang(st, node_idx) != st.active_lang) return false;
    if (st.filter_changed_only) {
        bool chg = (size_t)node_idx < st.node_changed.size() && st.node_changed[node_idx];
        bool bl  = (size_t)node_idx < st.node_blast_radius.size() && st.node_blast_radius[node_idx];
        if (!chg && !bl) return false;
    }
    if (f.unused_only && !n.is_unused) return false;
    if (f.mt_hazard_only && !n.mt_hazard) return false;
    if (f.has_doc_only && (!n.doc_loaded || n.doc_comment.empty())) return false;
    if (f.min_loc > 0 && !n.is_struct && n.loc < f.min_loc) return false;
    if (f.min_struct_bytes > 0 && n.is_struct && (int)st.idx.structs[n.row_idx].size_bytes < f.min_struct_bytes) return false;
    if (f.has_notes_only) {
        bool has_n = false;
        for (const auto &an : st.annotations) {
            if (n.is_struct && an.struct_idx == n.row_idx) { has_n = true; break; }
            if (!n.is_struct && an.fn_idx == n.row_idx) { has_n = true; break; }
        }
        if (!has_n) return false;
    }
    if (fidx < st.idx.file_count && (f.fossils_only || f.author_idx != -1 || f.max_age_days > 0.0f || f.min_age_days > 0.0f)) {
        if (!viewer_file_passes_filter(st, fidx)) return false;
    }
    return true;
}

bool viewer_container_passes_filter(const ViewerState &st, const ContainerBox &c) {
    if (!c.is_struct_container) {
        if (!viewer_file_passes_filter(st, c.id)) return false;
        if (st.filters.min_loc > 0 && c.total_loc < st.filters.min_loc) return false;
        if (st.filters.unused_only || st.filters.mt_hazard_only || st.filters.has_notes_only || st.filters.has_doc_only) {
            for (int ni : c.node_indices) {
                if (viewer_node_passes_filter(st, ni)) return true;
            }
            return c.node_indices.empty();
        }
        return true;
    } else {
        if (c.id < st.struct_to_node.size() && st.struct_to_node[c.id] >= 0) {
            return viewer_node_passes_filter(st, st.struct_to_node[c.id]);
        }
        return true;
    }
}

static std::string compute_common_root(const CodebaseIndex &idx) {
    if (idx.file_count == 0) return "";
    std::string prefix = idx.files[0].path;
    size_t slash = prefix.rfind('/');
    prefix = (slash != std::string::npos) ? prefix.substr(0, slash + 1) : "";
    for (uint32_t i = 1; i < idx.file_count && !prefix.empty(); i++) {
        const char *p = idx.files[i].path;
        size_t j = 0;
        while (j < prefix.size() && p[j] && prefix[j] == p[j]) j++;
        prefix.resize(j);
        size_t sl = prefix.rfind('/');
        prefix = (sl != std::string::npos) ? prefix.substr(0, sl + 1) : "";
    }
    return prefix;
}

static std::string rel_path_of(const std::string &root, const char *path) {
    if (!path) return "";
    if (!root.empty() && strncmp(path, root.c_str(), root.size()) == 0)
        return std::string(path + root.size());
    return basename_of(path);
}

static NodeRole classify_func_role(const FuncRow &fr) {
    if (!strcmp(fr.name, "main") || !strcmp(fr.name, "_start") ||
        !strcmp(fr.name, "entry") || !strcmp(fr.name, "efi_main"))
        return NodeRole::EntryPoint;
    if (!fr.is_static) return NodeRole::PublicFunc;
    return NodeRole::StaticFunc;
}

const char *viewer_node_name(const ViewerState &st, int node_idx) {
    if (node_idx < 0 || node_idx >= (int)st.nodes.size()) return "";
    const GraphNode &n = st.nodes[node_idx];
    return n.is_struct ? st.idx.structs[n.row_idx].name : st.idx.funcs[n.row_idx].name;
}

const char *viewer_node_display_name(const ViewerState &st, int node_idx) {
    if (node_idx < 0 || node_idx >= (int)st.nodes.size()) return "";
    const GraphNode &n = st.nodes[node_idx];
    if (n.is_struct) return st.idx.structs[n.row_idx].name;
    const char *full = st.idx.funcs[n.row_idx].name;
    if (!full || !full[0]) return "";
    /* In Codepath view there are no enclosing class/file containers, so keep class qualifier */
    if (st.view_mode == ViewMode::Codepath) return full;

    /* Determine the enclosing struct/class name (if grouped under a specific struct/class) */
    const char *owner = nullptr;
    if ((st.view_mode == ViewMode::Classes || st.view_mode == ViewMode::StructPrimacy) &&
        n.group_id < st.idx.struct_count) {
        owner = st.idx.structs[n.group_id].name;
    } else if (n.param_struct_idx < st.idx.struct_count) {
        owner = st.idx.structs[n.param_struct_idx].name;
    }

    /* Strip OOP class prefix (Owner.Method or Owner::Method) ONLY when the qualifier
       actually matches the enclosing owner class! Never strip Foo.Tick inside Bar
       (e.g. RetreatAction.Tick vs ForageAction.Tick grouped under CrawlerBrain). */
    const char *last_dot = strrchr(full, '.');
    const char *last_col = strrchr(full, ':');
    const char *sep = nullptr;
    size_t qlen = 0;
    if (last_dot && last_dot > full && last_dot[1]) {
        sep = last_dot + 1;
        qlen = (size_t)(last_dot - full);
    }
    if (last_col && last_col > full + 1 && last_col[-1] == ':' && last_col[1]) {
        if (!sep || last_col + 1 > sep) {
            sep = last_col + 1;
            qlen = (size_t)(last_col - 1 - full);
        }
    }
    if (sep && owner && owner[0]) {
        size_t olen = strlen(owner);
        /* Match exact owner ("Unit_Core" == "Unit_Core") or trailing nested suffix ("Outer.Inner" ends with "Inner") */
        if ((qlen == olen && strncmp(full, owner, olen) == 0) ||
            (qlen > olen && (full[qlen - olen - 1] == '.' || full[qlen - olen - 1] == ':') &&
             strncmp(full + qlen - olen, owner, olen) == 0)) {
            return sep;
        }
    }

    /* In Classes / StructPrimacy views, also strip C-style OOP prefix (e.g. packet_validate -> validate) */
    if ((st.view_mode == ViewMode::Classes || st.view_mode == ViewMode::StructPrimacy) && owner && owner[0]) {
        size_t slen = strlen(owner);
        if (slen >= 2 && strlen(full) > slen + 1 && full[slen] == '_') {
            bool match = true;
            for (size_t k = 0; k < slen; k++) {
                if (tolower((unsigned char)full[k]) != tolower((unsigned char)owner[k])) { match = false; break; }
            }
            if (match) return full + slen + 1;
        }
    }
    return full;
}

const char *viewer_node_file_base(const ViewerState &st, int node_idx) {
    if (node_idx < 0 || node_idx >= (int)st.nodes.size()) return "";
    const GraphNode &n = st.nodes[node_idx];
    uint32_t fidx = n.is_struct ? st.idx.structs[n.row_idx].file_idx : st.idx.funcs[n.row_idx].file_idx;
    if (fidx >= st.idx.file_count) return "";
    const char *p = st.idx.files[fidx].path;
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static bool has_ext_ci(const char *path, const char *ext) {
    if (!path || !ext) return false;
    size_t lp = strlen(path), le = strlen(ext);
    if (lp < le) return false;
    const char *p = path + lp - le;
    for (size_t i = 0; i < le; i++) {
        if (tolower((unsigned char)p[i]) != tolower((unsigned char)ext[i])) return false;
    }
    return true;
}

LangKind viewer_file_lang(const char *path) {
    if (!path || !path[0]) return LangKind::Unknown;
    if (has_ext_ci(path, ".asm") || has_ext_ci(path, ".inc") ||
        has_ext_ci(path, ".s")   || has_ext_ci(path, ".uasm")) return LangKind::Asm;
    if (has_ext_ci(path, ".py")) return LangKind::Python;
    if (has_ext_ci(path, ".cs")) return LangKind::CSharp;
    if (has_ext_ci(path, ".cpp") || has_ext_ci(path, ".cc") ||
        has_ext_ci(path, ".cxx") || has_ext_ci(path, ".hpp") || has_ext_ci(path, ".hh")) return LangKind::Cpp;
    if (has_ext_ci(path, ".c") || has_ext_ci(path, ".h")) return LangKind::C;
    return LangKind::Unknown;
}

const char *viewer_lang_name(LangKind lk) {
    switch (lk) {
        case LangKind::C:      return "C";
        case LangKind::Cpp:    return "C++";
        case LangKind::Asm:    return "ASM";
        case LangKind::Python: return "PY";
        case LangKind::CSharp: return "C#";
        default:               return "";
    }
}

LangKind viewer_node_lang(const ViewerState &st, int node_idx) {
    if (node_idx < 0 || node_idx >= (int)st.nodes.size()) return LangKind::Unknown;
    const GraphNode &n = st.nodes[node_idx];
    uint32_t fidx = n.is_struct ? st.idx.structs[n.row_idx].file_idx : st.idx.funcs[n.row_idx].file_idx;
    if (fidx >= st.idx.file_count) return LangKind::Unknown;
    return viewer_file_lang(st.idx.files[fidx].path);
}

LangKind viewer_container_lang(const ViewerState &st, const ContainerBox &c) {
    if (c.is_struct_container) {
        if (c.id < st.idx.struct_count) {
            uint32_t fi = st.idx.structs[c.id].file_idx;
            if (fi < st.idx.file_count) return viewer_file_lang(st.idx.files[fi].path);
        }
        return LangKind::Unknown;
    }
    if (c.id < st.idx.file_count) return viewer_file_lang(st.idx.files[c.id].path);
    return LangKind::Unknown;
}

static std::string clean_xml_doc_text(const std::string &in, std::vector<std::string> &out_refs) {
    std::string out;
    out.reserve(in.size());
    size_t i = 0, n = in.size();
    auto add_ref = [&](const std::string &raw_ref) {
        std::string r = raw_ref;
        if (r.size() > 2 && r[1] == ':' && (r[0] == 'T' || r[0] == 'M' || r[0] == 'P' || r[0] == 'F'))
            r = r.substr(2);
        size_t cut = r.find_first_of("(<{");
        if (cut != std::string::npos) r = r.substr(0, cut);
        if (r.empty()) return;
        for (const auto &ex : out_refs) if (ex == r) return;
        if (out_refs.size() < 12) out_refs.push_back(r);
    };
    while (i < n) {
        if (in[i] == '<') {
            size_t close = in.find('>', i + 1);
            if (close != std::string::npos && close - i < 160) {
                std::string tag = in.substr(i + 1, close - i - 1);
                auto extract_attr = [&](const char *attr) -> std::string {
                    std::string pat = std::string(attr) + "=\"";
                    size_t p = tag.find(pat);
                    if (p == std::string::npos) {
                        pat = std::string(attr) + "='";
                        p = tag.find(pat);
                    }
                    if (p == std::string::npos) return "";
                    char q = pat.back();
                    size_t s = p + pat.size();
                    size_t e = tag.find(q, s);
                    return (e != std::string::npos) ? tag.substr(s, e - s) : "";
                };
                if (tag.rfind("see", 0) == 0) {
                    std::string ref = extract_attr("cref");
                    if (!ref.empty()) {
                        add_ref(ref);
                        out += ref;
                    }
                } else if (tag.rfind("paramref", 0) == 0 || tag.rfind("typeparamref", 0) == 0) {
                    std::string nm = extract_attr("name");
                    if (!nm.empty()) out += nm;
                } else if (tag.rfind("param ", 0) == 0) {
                    std::string nm = extract_attr("name");
                    if (!nm.empty()) {
                        if (!out.empty() && out.back() != '\n') out += '\n';
                        out += nm + ": ";
                    }
                } else if (tag == "para" || tag == "/para" || tag == "br" || tag == "br/") {
                    if (!out.empty() && out.back() != '\n') out += '\n';
                }
                i = close + 1;
                continue;
            }
        }
        if (in[i] == '&') {
            if (in.compare(i, 4, "&lt;") == 0) { out += '<'; i += 4; continue; }
            if (in.compare(i, 4, "&gt;") == 0) { out += '>'; i += 4; continue; }
            if (in.compare(i, 5, "&amp;") == 0) { out += '&'; i += 5; continue; }
            if (in.compare(i, 6, "&quot;") == 0) { out += '"'; i += 6; continue; }
            if (in.compare(i, 6, "&apos;") == 0) { out += '\''; i += 6; continue; }
        }
        out += in[i++];
    }
    size_t a = out.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = out.find_last_not_of(" \t\r\n");
    out = out.substr(a, b - a + 1);
    if (out.size() > 420) out = out.substr(0, 417) + "...";
    return out;
}

int viewer_find_symbol_node(const ViewerState &st, const char *sym) {
    if (!sym || !sym[0]) return -1;
    size_t slen = strlen(sym);
    int best = -1;
    int best_score = 0;
    for (size_t i = 0; i < st.nodes.size(); i++) {
        const char *nm = viewer_node_name(st, (int)i);
        if (!nm || !nm[0]) continue;
        if (strcmp(nm, sym) == 0) return (int)i;
        size_t nlen = strlen(nm);
        if (nlen > slen + 1 && (nm[nlen - slen - 1] == '.' || nm[nlen - slen - 1] == ':') &&
            strcmp(nm + nlen - slen, sym) == 0) {
            int sc = st.nodes[i].is_struct ? 3 : 2;
            if (sc > best_score) { best_score = sc; best = (int)i; }
        }
    }
    if (best < 0) {
        const char *dot = strchr(sym, '.');
        if (dot && dot > sym) {
            std::string cls(sym, (size_t)(dot - sym));
            for (size_t i = 0; i < st.nodes.size(); i++) {
                if (st.nodes[i].is_struct && cls == viewer_node_name(st, (int)i)) return (int)i;
            }
        }
    }
    return best;
}

const std::string &viewer_node_doc_comment(ViewerState &st, int node_idx) {
    static const std::string k_empty;
    if (node_idx < 0 || node_idx >= (int)st.nodes.size()) return k_empty;
    GraphNode &n = st.nodes[node_idx];
    if (n.doc_loaded) return n.doc_comment;
    n.doc_loaded = true;
    n.doc_refs.clear();

    uint32_t fidx = n.is_struct ? st.idx.structs[n.row_idx].file_idx : st.idx.funcs[n.row_idx].file_idx;
    uint32_t decl_ln = n.is_struct ? st.idx.structs[n.row_idx].line : st.idx.funcs[n.row_idx].line;
    if (fidx >= st.idx.file_count || decl_ln <= 1) return n.doc_comment;

    McMappedLines ml;
    if (!mc_mmap_open_lines(st.idx.files[fidx].path, &ml)) return n.doc_comment;

    uint32_t win_start = (decl_ln > 32) ? (decl_ln - 32) : 1;
    uint32_t win_end = std::min(decl_ln - 1, ml.nlines);
    std::vector<std::string> lines;
    if (win_start <= win_end) {
        lines.reserve(win_end - win_start + 1);
        for (uint32_t ln = win_start; ln <= win_end; ln++) {
            McLineView lv = ml.lines[ln - 1];
            lines.emplace_back(lv.ptr, lv.len);
        }
    }
    mc_mmap_close_lines(&ml);
    if (lines.empty()) return n.doc_comment;

    auto trim = [](const std::string &s) -> std::string {
        size_t a = s.find_first_not_of(" \t");
        if (a == std::string::npos) return "";
        size_t b = s.find_last_not_of(" \t");
        return s.substr(a, b - a + 1);
    };

    /* Walk upward from line immediately above decl_ln, skipping C#/Unity [Attributes] */
    int i = (int)lines.size() - 1;
    while (i >= 0) {
        std::string t = trim(lines[i]);
        if (!t.empty() && t[0] == '[') { i--; continue; }
        break;
    }
    if (i < 0) return n.doc_comment;

    std::string last = trim(lines[i]);
    std::vector<std::string> raw;
    if (last.rfind("//", 0) == 0) {
        while (i >= 0) {
            std::string t = trim(lines[i]);
            if (t.rfind("//", 0) != 0) break;
            raw.push_back(t);
            i--;
        }
    } else if (!last.empty() && (last[0] == ';' || last[0] == '#')) {
        char ch = last[0];
        while (i >= 0) {
            std::string t = trim(lines[i]);
            if (t.empty() || t[0] != ch) break;
            raw.push_back(t);
            i--;
        }
    } else if (last.size() >= 2 && last.substr(last.size() - 2) == "*/") {
        while (i >= 0) {
            std::string t = trim(lines[i]);
            raw.push_back(t);
            if (t.find("/*") != std::string::npos) break;
            i--;
        }
        if (i < 0) raw.clear();
    }
    if (raw.empty()) return n.doc_comment;
    std::reverse(raw.begin(), raw.end());

    std::string out;
    for (std::string l : raw) {
        if (l.rfind("///", 0) == 0) l = l.substr(3);
        else if (l.rfind("//!", 0) == 0) l = l.substr(3);
        else if (l.rfind("//", 0) == 0) l = l.substr(2);
        else if (!l.empty() && (l[0] == ';' || l[0] == '#')) {
            while (!l.empty() && (l[0] == ';' || l[0] == '#')) l = l.substr(1);
        } else {
            if (l.rfind("/**", 0) == 0) l = l.substr(3);
            else if (l.rfind("/*", 0) == 0) l = l.substr(2);
            if (l.size() >= 2 && l.substr(l.size() - 2) == "*/") l = l.substr(0, l.size() - 2);
            l = trim(l);
            if (!l.empty() && l[0] == '*') l = l.substr(1);
        }
        l = trim(l);
        if (l.empty()) continue;
        /* Ignore pure separator lines like "----" or "====" */
        bool all_sep = true;
        for (char c : l) if (c != '-' && c != '=' && c != '*' && c != '_') { all_sep = false; break; }
        if (all_sep) continue;
        if (!out.empty()) out += ' ';
        out += l;
    }
    n.doc_comment = clean_xml_doc_text(out, n.doc_refs);
    return n.doc_comment;
}

bool viewer_is_pinned(const ViewerState &st, int node_idx) {
    return std::find(st.pinned_nodes.begin(), st.pinned_nodes.end(), node_idx) != st.pinned_nodes.end();
}

void viewer_toggle_pin(ViewerState &st, int node_idx) {
    if (node_idx < 0 || node_idx >= (int)st.nodes.size()) return;
    auto it = std::find(st.pinned_nodes.begin(), st.pinned_nodes.end(), node_idx);
    if (it != st.pinned_nodes.end()) st.pinned_nodes.erase(it);
    else st.pinned_nodes.push_back(node_idx);
}

void viewer_format_bytes(uint32_t bytes, char *out, size_t cap) {
    if (bytes >= 1024u) snprintf(out, cap, "%.1f KB", (double)bytes / 1024.0);
    else snprintf(out, cap, "%u B", bytes);
}

static NavSnapshot capture_nav_snapshot(const ViewerState &st) {
    NavSnapshot sn;
    sn.view_mode = st.view_mode;
    sn.pan_x = st.cam.pan_x;
    sn.pan_y = st.cam.pan_y;
    sn.zoom  = st.cam.zoom;
    sn.selected_sid = st.selected_sid;
    sn.codepath_root_fn = st.codepath_root_fn;
    return sn;
}

static bool nav_snapshots_similar(const NavSnapshot &a, const NavSnapshot &b) {
    return a.view_mode == b.view_mode &&
           a.selected_sid == b.selected_sid &&
           a.codepath_root_fn == b.codepath_root_fn &&
           std::fabs(a.zoom - b.zoom) < 0.01f &&
           std::fabs(a.pan_x - b.pan_x) < 12.0f &&
           std::fabs(a.pan_y - b.pan_y) < 12.0f;
}

static void push_nav_snapshot(ViewerState &st, const NavSnapshot &sn) {
    if (st.nav_pos >= 0 && st.nav_pos < (int)st.nav_history.size() &&
        nav_snapshots_similar(st.nav_history[st.nav_pos], sn)) {
        return;
    }
    if (st.nav_pos + 1 < (int)st.nav_history.size()) {
        st.nav_history.resize((size_t)(st.nav_pos + 1));
    }
    st.nav_history.push_back(sn);
    if (st.nav_history.size() > 64) {
        st.nav_history.erase(st.nav_history.begin());
    }
    st.nav_pos = (int)st.nav_history.size() - 1;
}

void viewer_nav_record_before_move(ViewerState &st) {
    push_nav_snapshot(st, capture_nav_snapshot(st));
}

void viewer_nav_record_after_move(ViewerState &st) {
    push_nav_snapshot(st, capture_nav_snapshot(st));
}

static void apply_nav_snapshot(ViewerState &st, const NavSnapshot &sn) {
    bool need_layout = (st.view_mode != sn.view_mode) ||
                       (sn.view_mode == ViewMode::Codepath && st.codepath_root_fn != sn.codepath_root_fn);
    st.view_mode = sn.view_mode;
    st.codepath_root_fn = sn.codepath_root_fn;
    st.selected_sid = sn.selected_sid;
    if (need_layout) {
        viewer_build_layout(st);
    } else {
        st.selected_node = -1;
        st.focused_node = -1;
        st.selected_edge = -1;
        if (!sn.selected_sid.empty()) {
            for (size_t i = 0; i < st.nodes.size(); i++) {
                const GraphNode &n = st.nodes[i];
                const char *nsid = n.is_struct ? st.idx.structs[n.row_idx].sid : st.idx.funcs[n.row_idx].sid;
                if (sn.selected_sid == nsid) {
                    st.selected_node = (int)i;
                    st.focused_node = (int)i;
                    break;
                }
            }
        }
    }
    st.cam.pan_x = sn.pan_x;
    st.cam.pan_y = sn.pan_y;
    st.cam.zoom = st.cam.target_zoom = sn.zoom;
    st.cam.easing = false;
}

void viewer_select_node(ViewerState &st, int node_idx, bool pan_to, bool record_history) {
    if (node_idx < 0 || node_idx >= (int)st.nodes.size()) return;
    if (record_history && pan_to) {
        viewer_nav_record_before_move(st);
    }
    st.selected_node = node_idx;
    st.focused_node = node_idx;
    st.selected_edge = -1;
    st.note_field_idx = INDEX_INVALID_IDX;
    const GraphNode &n = st.nodes[node_idx];
    st.selected_sid = n.is_struct ? st.idx.structs[n.row_idx].sid : st.idx.funcs[n.row_idx].sid;
    if (!st.selected_sid.empty()) {
        st.recent_sids.erase(std::remove(st.recent_sids.begin(), st.recent_sids.end(), st.selected_sid),
                             st.recent_sids.end());
        st.recent_sids.insert(st.recent_sids.begin(), st.selected_sid);
        if (st.recent_sids.size() > 32) st.recent_sids.resize(32);
    }
    if (st.breadcrumbs.empty() || st.breadcrumbs.back() != node_idx) {
        st.breadcrumbs.push_back(node_idx);
        if (st.breadcrumbs.size() > 14) st.breadcrumbs.erase(st.breadcrumbs.begin());
    }
    if (pan_to) {
        float fit_z = std::min((st.last_canvas_w * 0.80f) / std::max(1.0f, n.w),
                               (st.last_canvas_h * 0.80f) / std::max(1.0f, n.h));
        float desired_z = std::max(0.62f, std::min(1.0f, fit_z));
        if (st.cam.zoom < desired_z) {
            st.cam.zoom = st.cam.target_zoom = desired_z;
            st.cam.easing = false;
        }
        st.cam.pan_x = st.last_canvas_w * 0.5f - n.x * st.cam.zoom;
        st.cam.pan_y = st.last_canvas_h * 0.5f - n.y * st.cam.zoom;
        if (record_history) {
            viewer_nav_record_after_move(st);
        }
    }
}

bool viewer_nav_back(ViewerState &st) {
    if (st.nav_history.empty() || st.nav_pos <= 0) return false;
    /* If the user panned/zoomed manually after the last recorded stop, save current view so Forward returns here! */
    NavSnapshot cur = capture_nav_snapshot(st);
    if (st.nav_pos == (int)st.nav_history.size() - 1 && !nav_snapshots_similar(st.nav_history[st.nav_pos], cur)) {
        push_nav_snapshot(st, cur);
    }
    if (st.nav_pos <= 0) return false;
    st.nav_pos--;
    apply_nav_snapshot(st, st.nav_history[st.nav_pos]);
    return true;
}

bool viewer_nav_forward(ViewerState &st) {
    if (st.nav_pos + 1 >= (int)st.nav_history.size()) return false;
    st.nav_pos++;
    apply_nav_snapshot(st, st.nav_history[st.nav_pos]);
    return true;
}

static int edge_kind_priority(uint32_t kind) {
    switch (kind) {
        case EDGE_MUTATE:   return 5;
        case EDGE_INIT:
        case EDGE_DESTROY:  return 4;
        case EDGE_CALLBACK:
        case EDGE_INDIRECT: return 3;
        case EDGE_READ:     return 2;
        case EDGE_CALL:
        default:            return 1;
    }
}

bool viewer_edge_endpoints(const ViewerState &st, const EdgeRow &ed, int &from_n, int &to_n) {
    from_n = (ed.from_fn < st.func_to_node.size()) ? st.func_to_node[ed.from_fn] : -1;
    to_n = -1;
    if (ed.struct_idx != INDEX_INVALID_IDX && ed.struct_idx < st.struct_to_node.size()) {
        to_n = st.struct_to_node[ed.struct_idx];
    } else if (ed.to_fn != INDEX_INVALID_IDX && ed.to_fn < st.func_to_node.size()) {
        to_n = st.func_to_node[ed.to_fn];
    }
    return from_n >= 0 && to_n >= 0 && from_n != to_n;
}

/* Scan a source/header file for #include directives. */
static std::vector<std::string> scan_file_includes(const char *path) {
    std::vector<std::string> out;
    if (!path || !path[0]) return out;
    McMappedFile mf;
    if (!mc_mmap_open(path, &mf)) return out;
    const char *cur = mf.data;
    const char *end = mf.data + mf.size;
    const char *lp = nullptr;
    uint32_t llen = 0;
    int nlines = 0;
    while (nlines < 160 && mc_next_line(&cur, end, &lp, &llen)) {
        nlines++;
        const char *p = lp;
        const char *lend = lp + llen;
        while (p < lend && (*p == ' ' || *p == '\t')) p++;
        if ((size_t)(lend - p) >= 8 &&
            (memcmp(p, "#include", 8) == 0 || memcmp(p, "%include", 8) == 0 || memcmp(p, ".include", 8) == 0)) {
            p += 8;
            while (p < lend && (*p == ' ' || *p == '\t')) p++;
            if (p < lend && (*p == '"' || *p == '<')) {
                char close = (*p == '"') ? '"' : '>';
                const char *ce = (const char *)memchr(p + 1, close, (size_t)(lend - (p + 1)));
                if (ce) {
                    out.emplace_back(p, (size_t)(ce - p + 1));
                }
            }
        }
    }
    mc_mmap_close(&mf);
    return out;
}

/* O(len(sig)) hash lookup of struct names mentioned in a function's parameter list.
   Replaces O(N_funcs * N_structs) strstr scan (1,325ms -> ~4ms on 24,745 funcs x 2,645 structs). */
static uint32_t find_param_struct_fast(const std::unordered_map<std::string_view, uint32_t> &struct_name_map,
                                       const FuncRow &fr) {
    const char *lp = strchr(fr.signature, '(');
    if (!lp) return INDEX_INVALID_IDX;
    const char *p = lp + 1;
    while (*p) {
        if (isalpha((unsigned char)*p) || *p == '_') {
            const char *s = p;
            while (isalnum((unsigned char)*p) || *p == '_') p++;
            auto it = struct_name_map.find(std::string_view(s, (size_t)(p - s)));
            if (it != struct_name_map.end()) return it->second;
        } else {
            p++;
        }
    }
    return INDEX_INVALID_IDX;
}

static bool struct_layout_is_valid(const CodebaseIndex &idx, const StructRow &sr) {
    if (sr.is_opaque || sr.size_bytes == 0 || sr.field_count == 0) return false;
    for (uint32_t k = 0; k < sr.field_count; k++) {
        uint32_t fi = sr.field_start + k;
        if (fi >= idx.field_count) break;
        const FieldRow &fr = idx.fields[fi];
        if (fr.offset == INDEX_INVALID_IDX || fr.offset > sr.size_bytes) return false;
    }
    return true;
}

static uint32_t field_byte_end(const StructRow &sr, const FieldRow &fr) {
    uint32_t sz = fr.is_bitfield ? ((fr.bitfield_width + 7u) / 8u) : fr.size_bytes;
    if (fr.is_bitfield && sz == 0 && fr.bitfield_width > 0) sz = 1u;
    uint32_t end = fr.offset + sz;
    return (end > sr.size_bytes) ? sr.size_bytes : end;
}

static uint32_t count_struct_display_rows(const CodebaseIndex &idx, uint32_t si) {
    const StructRow &sr = idx.structs[si];
    bool valid = struct_layout_is_valid(idx, sr);
    uint32_t rows = 0, cur = 0;
    for (uint32_t k = 0; k < sr.field_count; k++) {
        uint32_t fi = sr.field_start + k;
        if (fi >= idx.field_count) break;
        const FieldRow &fr = idx.fields[fi];
        if (valid && fr.offset > cur) rows++; /* internal padding row */
        rows++;                               /* field row */
        if (valid) {
            uint32_t fend = field_byte_end(sr, fr);
            if (fend > cur) cur = fend;
        }
    }
    if (valid && sr.size_bytes > cur) rows++; /* tail padding row */
    return rows;
}

static void compute_struct_dims(const CodebaseIndex &idx, uint32_t si, uint32_t max_struct_bytes,
                                float &out_w, float &out_h, int &out_cols, int &out_rows) {
    uint32_t rows = count_struct_display_rows(idx, si);
    int cols = (rows <= 16) ? 1 : (rows <= 44) ? 2 : (rows <= 120) ? 3 : 4;
    int rows_per_col = (rows == 0) ? 0 : (int)((rows + (uint32_t)cols - 1) / (uint32_t)cols);
    out_cols = cols;
    out_rows = (int)rows;
    out_w = (cols == 1) ? 276.0f : (cols == 2) ? 536.0f : (cols == 3) ? 790.0f : 1040.0f;
    float by_fields = std::min(1400.0f, 78.0f + (float)rows_per_col * 18.0f);
    float ratio = (float)idx.structs[si].size_bytes / (float)std::max(1u, max_struct_bytes);
    float by_bytes = 60.0f + std::sqrt(ratio) * 120.0f;
    out_h = std::max(by_bytes, by_fields);
}

struct LayoutSnapshot {
    bool valid = false;
    std::string index_path;
    uint64_t gen_ts = 0;
    uint32_t cp_root = INDEX_INVALID_IDX;
    int cp_depth = 0;

    std::vector<GraphNode> nodes;
    std::vector<int> struct_to_node;
    std::vector<int> func_to_node;
    std::vector<AggEdge> agg_edges;
    std::vector<std::vector<int>> node_adj_edges;
    std::vector<ContainerBox> containers;
    std::vector<int> orphan_nodes;
    std::vector<FileAggEdge> file_agg_edges;
    std::vector<ClusterHull> cluster_hulls;
    std::vector<ClusterAggEdge> cluster_edges;
    std::vector<TierBand> tier_bands;
    int max_fn_loc = 1;
    int cached_unused_count = 0;
    std::vector<int> cached_entry_points;
    std::vector<int> cached_top_structs;
    std::vector<uint8_t> file_changed;
    std::vector<uint8_t> node_changed;
    std::vector<uint8_t> node_blast_radius;
    int changed_file_count = 0;
    int changed_node_count = 0;
    std::string git_diff_summary;
};

static LayoutSnapshot s_layout_cache[5]; /* indexed by (int)ViewMode (1..4) */
static std::mutex     s_layout_cache_mu;
static std::thread    s_prewarm_thread;
static std::atomic<bool> s_prewarm_cancel{false};

void viewer_cancel_prewarm() {
    s_prewarm_cancel.store(true);
}

void viewer_stop_prewarm() {
    s_prewarm_cancel.store(true);
    if (s_prewarm_thread.joinable()) s_prewarm_thread.join();
    s_prewarm_cancel.store(false);
}

static void save_layout_snapshot(const ViewerState &st, LayoutSnapshot &sn) {
    sn.valid = true;
    sn.index_path = st.index_path;
    sn.gen_ts = st.idx.generated_at;
    sn.cp_root = st.codepath_root_fn;
    sn.cp_depth = st.codepath_max_depth;
    sn.nodes = st.nodes;
    sn.struct_to_node = st.struct_to_node;
    sn.func_to_node = st.func_to_node;
    sn.agg_edges = st.agg_edges;
    sn.node_adj_edges = st.node_adj_edges;
    sn.containers = st.containers;
    sn.orphan_nodes = st.orphan_nodes;
    sn.file_agg_edges = st.file_agg_edges;
    sn.cluster_hulls = st.cluster_hulls;
    sn.cluster_edges = st.cluster_edges;
    sn.tier_bands = st.tier_bands;
    sn.max_fn_loc = st.max_fn_loc;
    sn.cached_unused_count = st.cached_unused_count;
    sn.cached_entry_points = st.cached_entry_points;
    sn.cached_top_structs = st.cached_top_structs;
    sn.file_changed = st.file_changed;
    sn.node_changed = st.node_changed;
    sn.node_blast_radius = st.node_blast_radius;
    sn.changed_file_count = st.changed_file_count;
    sn.changed_node_count = st.changed_node_count;
    sn.git_diff_summary = st.git_diff_summary;
}

static bool restore_layout_snapshot(ViewerState &st, const LayoutSnapshot &sn) {
    if (!sn.valid || sn.index_path != st.index_path || sn.gen_ts != st.idx.generated_at) return false;
    if (st.view_mode == ViewMode::Codepath &&
        (sn.cp_root != st.codepath_root_fn || sn.cp_depth != st.codepath_max_depth))
        return false;
    st.nodes = sn.nodes;
    st.struct_to_node = sn.struct_to_node;
    st.func_to_node = sn.func_to_node;
    st.agg_edges = sn.agg_edges;
    st.node_adj_edges = sn.node_adj_edges;
    st.containers = sn.containers;
    st.orphan_nodes = sn.orphan_nodes;
    st.file_agg_edges = sn.file_agg_edges;
    st.cluster_hulls = sn.cluster_hulls;
    st.cluster_edges = sn.cluster_edges;
    st.tier_bands = sn.tier_bands;
    st.max_fn_loc = sn.max_fn_loc;
    st.cached_unused_count = sn.cached_unused_count;
    st.cached_entry_points = sn.cached_entry_points;
    st.cached_top_structs = sn.cached_top_structs;
    st.file_changed = sn.file_changed;
    st.node_changed = sn.node_changed;
    st.node_blast_radius = sn.node_blast_radius;
    st.changed_file_count = sn.changed_file_count;
    st.changed_node_count = sn.changed_node_count;
    st.git_diff_summary = sn.git_diff_summary;

    /* Re-apply selection by SID across view switches */
    st.selected_node = -1;
    st.focused_node = -1;
    st.selected_edge = -1;
    st.breadcrumbs.clear();
    if (!st.selected_sid.empty()) {
        for (size_t i = 0; i < st.nodes.size(); i++) {
            const GraphNode &n = st.nodes[i];
            const char *sid = n.is_struct ? st.idx.structs[n.row_idx].sid : st.idx.funcs[n.row_idx].sid;
            if (st.selected_sid == sid) {
                viewer_select_node(st, (int)i, false);
                break;
            }
        }
    }
    return true;
}

void viewer_build_layout(ViewerState &st) {
    static const char *kModeNames[] = { "Codepath", "FileTU", "StructPrimacy", "Classes", "Activity" };
    int vm_slot = (int)st.view_mode;
    const char *mname = (vm_slot >= 0 && vm_slot <= 4) ? kModeNames[vm_slot] : "Unknown";
    MC_PROF_SCOPE_ARGS("layout_build_total", mname);
    if (vm_slot >= 1 && vm_slot <= 4) {
        MC_PROF_SCOPE("layout_cache_lookup");
        std::lock_guard<std::mutex> lk(s_layout_cache_mu);
        if (restore_layout_snapshot(st, s_layout_cache[vm_slot])) {
            return;
        }
    }
    const CodebaseIndex &idx = st.idx;
    st.nodes.clear();
    st.containers.clear();
    st.file_agg_edges.clear();
    st.cluster_hulls.clear();
    st.cluster_edges.clear();
    st.tier_bands.clear();
    st.agg_edges.clear();
    st.node_adj_edges.clear();
    st.orphan_nodes.clear();
    st.cached_unused_count = 0;
    st.cached_entry_points.clear();
    st.cached_top_structs.clear();
    st.struct_to_node.assign(idx.struct_count, -1);
    st.func_to_node.assign(idx.function_count, -1);
    for (int l = 0; l < 6; l++) st.lang_counts[l] = 0;
    for (uint32_t fi = 0; fi < idx.file_count; fi++) {
        LangKind lk = viewer_file_lang(idx.files[fi].path);
        if ((int)lk >= 0 && (int)lk < 6) st.lang_counts[(int)lk]++;
    }

    /* Cache #include lists once per index load */
    if (st.file_includes.size() != idx.file_count) {
        st.file_includes.resize(idx.file_count);
        for (uint32_t i = 0; i < idx.file_count; i++) {
            st.file_includes[i] = scan_file_includes(idx.files[i].path);
        }
    }

    /* Precompute function metrics: LOC, callsite count, indirect targets, primary struct */
    std::vector<int> fn_loc(idx.function_count, 1);
    std::vector<int> fn_calls(idx.function_count, 0);
    std::vector<bool> fn_indirect(idx.function_count, false);
    std::vector<uint32_t> fn_struct(idx.function_count, INDEX_INVALID_IDX);
    std::vector<bool> fn_mutates_struct(idx.function_count, false);

    st.max_fn_loc = 1;
    uint32_t max_struct_bytes = 1;
    {
        MC_PROF_SCOPE("layout_precompute");
        std::unordered_map<std::string_view, uint32_t> struct_name_map;
        struct_name_map.reserve(idx.struct_count * 2 + 16);
        for (uint32_t si = 0; si < idx.struct_count; si++) {
            max_struct_bytes = std::max(max_struct_bytes, idx.structs[si].size_bytes);
            const char *sn = idx.structs[si].name;
            if (sn[0] && strncmp(sn, "anon_", 5) != 0) {
                struct_name_map.emplace(std::string_view(sn), si);
            }
        }
        for (uint32_t fi = 0; fi < idx.function_count; fi++) {
            const FuncRow &fr = idx.funcs[fi];
            int loc = (fr.end_line >= fr.line && fr.line > 0) ? (int)(fr.end_line - fr.line + 1) : 1;
            fn_loc[fi] = loc;
            st.max_fn_loc = std::max(st.max_fn_loc, loc);
            fn_struct[fi] = find_param_struct_fast(struct_name_map, fr);
        }

        for (uint32_t e = 0; e < idx.edge_count; e++) {
            const EdgeRow &ed = idx.edges[e];
            if (ed.kind == EDGE_CALL && ed.to_fn < idx.function_count) {
                fn_calls[ed.to_fn]++;
            }
            if ((ed.kind == EDGE_INDIRECT || ed.kind == EDGE_CALLBACK) && ed.to_fn < idx.function_count) {
                fn_indirect[ed.to_fn] = true;
            }
            if (ed.from_fn < idx.function_count && ed.struct_idx < idx.struct_count) {
                if (fn_struct[ed.from_fn] == INDEX_INVALID_IDX) {
                    fn_struct[ed.from_fn] = ed.struct_idx;
                }
                if (ed.struct_idx == fn_struct[ed.from_fn] &&
                    (ed.kind == EDGE_MUTATE || ed.kind == EDGE_INIT || ed.kind == EDGE_DESTROY)) {
                    fn_mutates_struct[ed.from_fn] = true;
                }
            }
        }
    }

    auto fn_card_h = [&](int loc) -> float {
        float ratio = (float)loc / (float)std::max(1, st.max_fn_loc);
        return 36.0f + std::pow(ratio, 0.85f) * 204.0f;
    };

    auto make_fn_node = [&](uint32_t fi, uint32_t group_id, float w) -> GraphNode {
        GraphNode n;
        n.is_struct = false;
        n.role = classify_func_role(idx.funcs[fi]);
        n.row_idx = fi;
        n.group_id = group_id;
        n.loc = fn_loc[fi];
        float ratio = (float)n.loc / (float)std::max(1, st.max_fn_loc);
        n.rel_loc = std::pow(ratio, 0.85f);
        n.callsite_count = fn_calls[fi];
        /* Only static functions can be reliably flagged unused (public functions may be exported API) */
        n.is_unused = (n.role == NodeRole::StaticFunc && n.callsite_count == 0 && !fn_indirect[fi]);
        n.param_struct_idx = fn_struct[fi];
        n.mutates_primary = fn_mutates_struct[fi];
        n.w = w;
        /* Proportional height by LOC (steep near-linear scale: 36px .. 240px, always fits label) */
        n.h = fn_card_h(n.loc);
        return n;
    };

    const float STRUCT_W = 276.0f;
    const float FN_W = 240.0f;
    const float GAP_X = 16.0f;
    const float GAP_Y = 10.0f;
    const float PAD = 22.0f;

    /* Semantic sort key for functions inside a struct/file group:
       Entry -> Public Mutators -> Public Readers -> Static Helpers, then LOC desc. */
    auto fn_sort_key = [&](uint32_t fi) -> int {
        NodeRole r = classify_func_role(idx.funcs[fi]);
        if (r == NodeRole::EntryPoint) return 0;
        if (r == NodeRole::PublicFunc) return fn_mutates_struct[fi] ? 1 : 2;
        return fn_mutates_struct[fi] ? 3 : 4;
    };

    /* Aspect-balanced multi-column masonry packer for any function list (eliminates
       degenerate vertical towers when a god-struct has 30-150+ associated functions). */
    auto pack_fn_grid = [&](std::vector<uint32_t> &fv, uint32_t group_id, float min_w,
                            int max_cols, std::vector<GraphNode> &out_fns,
                            float &out_w, float &out_h) {
        out_fns.clear();
        out_w = 0.0f;
        out_h = 0.0f;
        if (fv.empty()) return;

        std::sort(fv.begin(), fv.end(), [&](uint32_t a, uint32_t b) {
            int ka = fn_sort_key(a), kb = fn_sort_key(b);
            if (ka != kb) return ka < kb;
            return fn_loc[a] > fn_loc[b];
        });

        float total_h = 0.0f;
        std::vector<GraphNode> tmp;
        tmp.reserve(fv.size());
        for (uint32_t fi : fv) {
            GraphNode gn = make_fn_node(fi, group_id, FN_W);
            total_h += gn.h + GAP_Y;
            tmp.push_back(std::move(gn));
        }

        /* Target ~1.5:1 landscape aspect ratio for the function grid */
        int min_cols = std::max(1, (int)std::floor((min_w + GAP_X) / (FN_W + GAP_X)));
        int ideal_cols = (int)std::ceil(std::sqrt((double)total_h * 1.50 / (double)(FN_W + GAP_X)));
        int fcols = std::max(min_cols, std::min(max_cols, ideal_cols));
        fcols = std::max(1, std::min(fcols, (int)fv.size()));

        std::vector<float> col_y(fcols, 0.0f);
        for (GraphNode &gn : tmp) {
            int c = (int)(std::min_element(col_y.begin(), col_y.end()) - col_y.begin());
            gn.x = c * (FN_W + GAP_X) + FN_W * 0.5f;
            gn.y = col_y[c] + gn.h * 0.5f;
            col_y[c] += gn.h + GAP_Y;
            out_fns.push_back(std::move(gn));
        }
        out_w = fcols * FN_W + (fcols - 1) * GAP_X;
        out_h = *std::max_element(col_y.begin(), col_y.end()) - GAP_Y;
    };

    std::string common_root = compute_common_root(idx);

    /* ================================================================== */
    /* VIEW MODE A: LAYERED ARCHITECTURE + COUPLING CLUSTERS (File / TU)  */
    /*              & VIEW MODE E: BUOYANCY / SEDIMENTATION (Git History) */
    /* ================================================================== */
    if (st.view_mode == ViewMode::FileTU || st.view_mode == ViewMode::Buoyancy) {
        MC_PROF_SCOPE(st.view_mode == ViewMode::Buoyancy ? "layout_mode_buoyancy" : "layout_mode_filetu");
        struct FileCard {
            uint32_t fid = 0;
            uint32_t cluster_id = 0;
            int tier = 1;
            bool is_header = false;
            bool has_entry = false;
            float box_w = 540.0f, box_h = 160.0f, header_h = 34.0f, free_y0 = 0.0f;
            int struct_count = 0, func_count = 0, total_loc = 0;
            std::vector<std::string> incs;
            struct ColBlock { uint32_t si; float w, h, rx, ry; std::vector<GraphNode> fns; };
            std::vector<ColBlock> blocks;
            std::vector<GraphNode> free_nodes;
        };

        std::vector<FileCard> cards;
        std::vector<int> fid_to_card(idx.file_count, -1);
        double total_area = 0.0;

        for (uint32_t fid = 0; fid < idx.file_count; fid++) {
            std::vector<uint32_t> f_structs, f_free_funcs;
            std::map<uint32_t, std::vector<uint32_t>> s_funcs;
            bool has_entry = false;
            for (uint32_t si = 0; si < idx.struct_count; si++) {
                if (idx.structs[si].file_idx == fid) f_structs.push_back(si);
            }
            for (uint32_t fi = 0; fi < idx.function_count; fi++) {
                if (idx.funcs[fi].file_idx != fid) continue;
                if (classify_func_role(idx.funcs[fi]) == NodeRole::EntryPoint) has_entry = true;
                uint32_t ps = fn_struct[fi];
                if (ps < idx.struct_count && idx.structs[ps].file_idx == fid)
                    s_funcs[ps].push_back(fi);
                else
                    f_free_funcs.push_back(fi);
            }
            if (f_structs.empty() && f_free_funcs.empty()) continue;

            std::sort(f_structs.begin(), f_structs.end(), [&](uint32_t a, uint32_t b) {
                if (s_funcs[a].size() != s_funcs[b].size()) return s_funcs[a].size() > s_funcs[b].size();
                return strcmp(idx.structs[a].name, idx.structs[b].name) < 0;
            });
            std::sort(f_free_funcs.begin(), f_free_funcs.end(), [&](uint32_t a, uint32_t b) {
                return fn_loc[a] > fn_loc[b];
            });

            FileCard fc;
            fc.fid = fid;
            fc.cluster_id = idx.files[fid].cluster;
            fc.is_header = (idx.files[fid].is_header != 0);
            fc.has_entry = has_entry;
            fc.incs = st.file_includes[fid];
            fc.struct_count = (int)f_structs.size();
            fc.func_count = (int)f_free_funcs.size();
            for (uint32_t fi : f_free_funcs) fc.total_loc += fn_loc[fi];
            for (uint32_t si : f_structs) {
                fc.func_count += (int)s_funcs[si].size();
                for (uint32_t fi : s_funcs[si]) fc.total_loc += fn_loc[fi];
            }
            float inc_h = fc.incs.empty() ? 0.0f : 24.0f;
            fc.header_h = 34.0f + inc_h;

            /* Multi-column structs (or structs with many associated functions) go on a clean
               top shelf with aspect-balanced function grids underneath; small 1-col structs +
               free functions pack via shortest-column masonry below. */
            float wide_x = 0.0f, wide_y = 0.0f, wide_row_h = 0.0f, wide_max_w = 0.0f;
            std::vector<uint32_t> narrow_structs;
            for (uint32_t si : f_structs) {
                float sw, sh; int scols, srows;
                compute_struct_dims(idx, si, max_struct_bytes, sw, sh, scols, srows);
                auto &fv = s_funcs[si];
                if (scols > 1 || fv.size() >= 6) {
                    FileCard::ColBlock cb;
                    cb.si = si;
                    float fw = 0.0f, fh = 0.0f;
                    pack_fn_grid(fv, fid, sw, 8, cb.fns, fw, fh);
                    cb.w = std::max(sw, fw);
                    cb.h = sh + (cb.fns.empty() ? 0.0f : (GAP_Y + fh));
                    if (wide_x + cb.w > std::max(1850.0f, cb.w) && wide_x > 0.0f) {
                        wide_x = 0.0f; wide_y += wide_row_h + 20.0f; wide_row_h = 0.0f;
                    }
                    cb.rx = wide_x; cb.ry = wide_y;
                    wide_x += cb.w + 22.0f;
                    wide_max_w = std::max(wide_max_w, wide_x - 22.0f);
                    wide_row_h = std::max(wide_row_h, cb.h);
                    fc.blocks.push_back(std::move(cb));
                } else {
                    narrow_structs.push_back(si);
                }
            }
            float masonry_y0 = (wide_row_h > 0.0f) ? (wide_y + wide_row_h + 20.0f) : 0.0f;

            int total_items = (int)narrow_structs.size() + (int)f_free_funcs.size();
            int ncols = (total_items <= 1) ? 1 : std::max(2, std::min(10, (int)std::ceil(std::sqrt((double)total_items * 1.45))));
            if (!narrow_structs.empty()) ncols = std::max(ncols, std::min(4, (int)narrow_structs.size()));
            float col_w = !narrow_structs.empty() ? STRUCT_W : FN_W;
            std::vector<float> col_y(ncols, masonry_y0);

            for (uint32_t si : narrow_structs) {
                auto &fv = s_funcs[si];
                float sw, sh; int scols, srows;
                compute_struct_dims(idx, si, max_struct_bytes, sw, sh, scols, srows);
                int c = (int)(std::min_element(col_y.begin(), col_y.end()) - col_y.begin());
                FileCard::ColBlock cb;
                cb.si = si;
                float fw = 0.0f, fh = 0.0f;
                pack_fn_grid(fv, fid, col_w, 1, cb.fns, fw, fh);
                cb.w = col_w;
                cb.h = sh + (cb.fns.empty() ? 0.0f : (GAP_Y + fh));
                cb.rx = c * (col_w + GAP_X);
                cb.ry = col_y[c];
                col_y[c] += cb.h + 16.0f;
                fc.blocks.push_back(std::move(cb));
            }

            for (uint32_t fi : f_free_funcs) {
                int c = (int)(std::min_element(col_y.begin(), col_y.end()) - col_y.begin());
                GraphNode gn = make_fn_node(fi, fid, col_w);
                gn.x = c * (col_w + GAP_X) + col_w * 0.5f;
                gn.y = col_y[c] + gn.h * 0.5f;
                col_y[c] += gn.h + GAP_Y;
                fc.free_nodes.push_back(gn);
            }
            fc.free_y0 = 0.0f;

            int used_cols = 0;
            float inner_h = masonry_y0;
            for (int c = 0; c < ncols; c++) {
                if (col_y[c] > masonry_y0) { used_cols = c + 1; inner_h = std::max(inner_h, col_y[c] - GAP_Y); }
            }
            float masonry_w = (used_cols > 0) ? (used_cols * col_w + (used_cols - 1) * GAP_X) : 0.0f;
            float inner_w = std::max(wide_max_w, masonry_w);

            /* Landscape minimum width so small files stay legible at macro Fit View */
            fc.box_w = PAD * 2 + std::max(inner_w, 580.0f);
            fc.box_h = PAD * 2 + fc.header_h + std::max(inner_h, 130.0f);
            total_area += (double)(fc.box_w + 34.0f) * (double)(fc.box_h + 64.0f);
            fid_to_card[fid] = (int)cards.size();
            cards.push_back(std::move(fc));
        }

        /* Build directed File->File coupling weights from idx.edges */
        struct FEdgeAcc { int calls = 0, reads = 0, muts = 0, weight = 0; };
        std::map<std::pair<int, int>, FEdgeAcc> fedge_map;
        std::vector<int> out_tu_deg(cards.size(), 0), in_deg(cards.size(), 0);
        for (uint32_t e = 0; e < idx.edge_count; e++) {
            const EdgeRow &ed = idx.edges[e];
            if (ed.from_fn >= idx.function_count) continue;
            uint32_t f_from = idx.funcs[ed.from_fn].file_idx;
            uint32_t f_to = INDEX_INVALID_IDX;
            if (ed.struct_idx < idx.struct_count) f_to = idx.structs[ed.struct_idx].file_idx;
            else if (ed.to_fn < idx.function_count) f_to = idx.funcs[ed.to_fn].file_idx;
            if (f_from >= idx.file_count || f_to >= idx.file_count || f_from == f_to) continue;
            int ca = fid_to_card[f_from], cb = fid_to_card[f_to];
            if (ca < 0 || cb < 0 || ca == cb) continue;
            auto &acc = fedge_map[{ca, cb}];
            if (ed.kind == EDGE_MUTATE || ed.kind == EDGE_INIT || ed.kind == EDGE_DESTROY) {
                acc.muts++; acc.weight += 3;
            } else if (ed.kind == EDGE_READ) {
                acc.reads++; acc.weight += 1;
            } else {
                acc.calls++; acc.weight += 1;
            }
        }
        for (const auto &kv : fedge_map) {
            int ca = kv.first.first, cb = kv.first.second;
            in_deg[cb] += kv.second.weight;
            if (!cards[cb].is_header) out_tu_deg[ca] += kv.second.weight;
        }

        if (st.view_mode == ViewMode::Buoyancy) {
            /* Horizontal Sedimentation Strata: hottest/most-recent floats to top, bedrock/fossils sink to bottom. */
            const int NSTRATA = 5;
            static const char *rec_labels[NSTRATA] = {
                "SURFACE  (< 24h)",
                "ACTIVE  (< 7d)",
                "RECENT  (< 30d)",
                "SETTLED  (< 6mo)",
                "BEDROCK / FOSSILS  (> 6mo)"
            };
            static const char *heat_labels[NSTRATA] = {
                "BOILING  (Top Churn / Thrash)",
                "HOT  (High Activity)",
                "WARM  (Moderate Activity)",
                "COOL  (Low Activity)",
                "COLD / UNTOUCHED"
            };
            const char **s_labels = st.buoyancy_by_heat ? heat_labels : rec_labels;
            std::vector<int> strata[NSTRATA];
            auto card_score = [&](int ci) -> float {
                uint32_t fid = cards[ci].fid;
                if (st.git_history.ready && fid < st.git_history.file_stats.size()) {
                    const auto &hs = st.git_history.file_stats[fid];
                    return st.buoyancy_by_heat ? hs.heat_score : hs.recency_score;
                }
                return 0.0f;
            };
            for (size_t ci = 0; ci < cards.size(); ci++) {
                uint32_t fid = cards[ci].fid;
                int s = 4;
                if (st.git_history.ready && fid < st.git_history.file_stats.size()) {
                    const auto &hs = st.git_history.file_stats[fid];
                    if (st.buoyancy_by_heat) {
                        if      (hs.heat_score >= 0.72f) s = 0;
                        else if (hs.heat_score >= 0.42f) s = 1;
                        else if (hs.heat_score >= 0.18f) s = 2;
                        else if (hs.heat_score >  0.02f) s = 3;
                        else                             s = 4;
                    } else if (hs.last_touch_ts > 0) {
                        if      (hs.age_days <= 1.0f)   s = 0;
                        else if (hs.age_days <= 7.0f)   s = 1;
                        else if (hs.age_days <= 30.0f)  s = 2;
                        else if (hs.age_days <= 180.0f) s = 3;
                        else                            s = 4;
                    }
                } else {
                    s = 2;
                }
                strata[s].push_back((int)ci);
            }

            float max_band_w = 0.0f;
            for (int s = 0; s < NSTRATA; s++) {
                double area = 0.0;
                float mfw = 0.0f;
                for (int ci : strata[s]) {
                    area += (double)(cards[ci].box_w + 56.0f) * (double)(cards[ci].box_h + 56.0f);
                    mfw = std::max(mfw, cards[ci].box_w + 56.0f);
                }
                max_band_w = std::max(max_band_w, std::max(mfw, (float)std::sqrt(area * 2.8)));
            }
            float band_w = std::max(1400.0f, max_band_w);
            const float FILE_GAP = 56.0f;
            const float BAND_GAP_Y = 140.0f;
            float cur_y = 80.0f;
            std::vector<int> card_to_container(cards.size(), -1);

            for (int s = 0; s < NSTRATA; s++) {
                if (strata[s].empty()) continue;
                std::sort(strata[s].begin(), strata[s].end(), [&](int a, int b) {
                    if (cards[a].cluster_id != cards[b].cluster_id) return cards[a].cluster_id < cards[b].cluster_id;
                    float sa = card_score(a), sb = card_score(b);
                    if (std::fabs(sa - sb) > 1e-4f) return sa > sb;
                    return cards[a].total_loc > cards[b].total_loc;
                });

                float band_y0 = cur_y;
                float rx = 80.0f, ry = cur_y + 42.0f, row_h = 0.0f, max_x = 80.0f;
                for (int ci : strata[s]) {
                    const FileCard &fc = cards[ci];
                    if (rx > 80.0f && rx + fc.box_w > 80.0f + band_w) {
                        rx = 80.0f;
                        ry += row_h + FILE_GAP;
                        row_h = 0.0f;
                    }
                    float px = rx, py = ry;
                    rx += fc.box_w + FILE_GAP;
                    row_h = std::max(row_h, fc.box_h);
                    max_x = std::max(max_x, px + fc.box_w);

                    ContainerBox cbox;
                    cbox.id = fc.fid;
                    cbox.title = rel_path_of(common_root, idx.files[fc.fid].path);
                    cbox.includes = fc.incs;
                    cbox.is_header = fc.is_header;
                    cbox.has_entry = fc.has_entry;
                    cbox.tier = s;
                    cbox.cluster_id = fc.cluster_id;
                    cbox.struct_count = fc.struct_count;
                    cbox.func_count = fc.func_count;
                    cbox.total_loc = fc.total_loc;
                    cbox.x0 = px; cbox.y0 = py;
                    cbox.x1 = px + fc.box_w; cbox.y1 = py + fc.box_h;
                    card_to_container[ci] = (int)st.containers.size();
                    st.containers.push_back(cbox);

                    float ox = px + PAD;
                    float oy = py + PAD + fc.header_h;
                    for (const auto &cb : fc.blocks) {
                        float sw, sh; int scols, srows;
                        compute_struct_dims(idx, cb.si, max_struct_bytes, sw, sh, scols, srows);
                        GraphNode sn;
                        sn.is_struct = true;
                        sn.role = NodeRole::Struct;
                        sn.row_idx = cb.si;
                        sn.group_id = fc.fid;
                        sn.w = sw; sn.h = sh;
                        sn.struct_field_cols = scols;
                        sn.struct_display_rows = srows;
                        sn.x = ox + cb.rx + cb.w * 0.5f;
                        sn.y = oy + cb.ry + sh * 0.5f;
                        st.struct_to_node[cb.si] = (int)st.nodes.size();
                        st.nodes.push_back(sn);

                        float fx0 = ox + cb.rx;
                        float fy0 = oy + cb.ry + sh + GAP_Y;
                        for (GraphNode gn : cb.fns) {
                            gn.x += fx0;
                            gn.y += fy0;
                            st.func_to_node[gn.row_idx] = (int)st.nodes.size();
                            st.nodes.push_back(gn);
                        }
                    }
                    for (GraphNode gn : fc.free_nodes) {
                        gn.x += ox;
                        gn.y += oy + fc.free_y0;
                        st.func_to_node[gn.row_idx] = (int)st.nodes.size();
                        st.nodes.push_back(gn);
                    }
                }
                float band_y1 = ry + row_h + 24.0f;
                TierBand tb;
                tb.tier = s;
                tb.label = std::string(s_labels[s]) + "  [" + std::to_string(strata[s].size()) + "]";
                tb.x0 = 56.0f;
                tb.x1 = max_x + 24.0f;
                tb.y0 = band_y0;
                tb.y1 = band_y1;
                tb.is_column = false;
                st.tier_bands.push_back(tb);
                cur_y = band_y1 + BAND_GAP_Y;
            }

            for (const auto &kv : fedge_map) {
                int ca = card_to_container[kv.first.first];
                int cb = card_to_container[kv.first.second];
                if (ca < 0 || cb < 0 || ca == cb) continue;
                FileAggEdge fe;
                fe.from_container = ca;
                fe.to_container = cb;
                fe.call_count = kv.second.calls;
                fe.read_count = kv.second.reads;
                fe.mutate_count = kv.second.muts;
                fe.total_weight = kv.second.weight;
                fe.is_backedge = false;
                st.file_agg_edges.push_back(fe);
            }
            int max_c_loc = 1;
            for (const auto &c : st.containers) max_c_loc = std::max(max_c_loc, c.total_loc);
            for (auto &c : st.containers)
                c.rel_loc = std::sqrt((float)c.total_loc / (float)std::max(1, max_c_loc));
        } else {

        /* Stratify into architectural tiers:
           Tier 0: ENTRY (files with main(), or highest out-degree source files if library)
           Tier 1: CORE (source files directly invoked by Tier 0 or calling other source files)
           Tier 2: PLATFORM / LEAF (downstream / leaf source files)
           Tier 3: DATA CONTRACTS (.h headers) */
        std::vector<int> tier_of(cards.size(), 2);
        bool any_entry = false;
        for (size_t i = 0; i < cards.size(); i++) {
            if (cards[i].is_header) { tier_of[i] = 3; continue; }
            if (cards[i].has_entry) { tier_of[i] = 0; any_entry = true; }
        }
        if (!any_entry) {
            /* Library project: put non-header files with outgoing TU calls & lowest fan-in at Tier 0 */
            for (size_t i = 0; i < cards.size(); i++) {
                if (!cards[i].is_header && out_tu_deg[i] > 0 && in_deg[i] == 0) tier_of[i] = 0;
            }
        }
        /* BFS 1-hop from Tier 0 along non-header edges -> Tier 1 (CORE) */
        for (const auto &kv : fedge_map) {
            int ca = kv.first.first, cb = kv.first.second;
            if (tier_of[ca] == 0 && !cards[cb].is_header && tier_of[cb] > 1) {
                tier_of[cb] = 1;
            }
        }
        /* Any remaining non-header file that calls other non-header files also goes to CORE (Tier 1) */
        for (size_t i = 0; i < cards.size(); i++) {
            if (!cards[i].is_header && tier_of[i] == 2 && out_tu_deg[i] > 0) tier_of[i] = 1;
        }
        for (size_t i = 0; i < cards.size(); i++) cards[i].tier = tier_of[i];

        /* ================================================================== */
        /* LAYERED SUBSYSTEM FLOW MAP (Louvain Communities + Sugiyama L->R)   */
        /* ================================================================== */
        std::vector<int> card_to_container(cards.size(), -1);

        /* 1. Form cohesive Subsystems from Louvain clusters; merge tiny/isolated clusters by directory */
        std::map<uint32_t, std::vector<int>> raw_clusters;
        for (size_t i = 0; i < cards.size(); i++) raw_clusters[cards[i].cluster_id].push_back((int)i);

        auto top_dir_of = [&](int ci) -> std::string {
            std::string r = rel_path_of(common_root, idx.files[cards[ci].fid].path);
            size_t sl = r.rfind('/');
            return (sl != std::string::npos) ? r.substr(0, sl) : "";
        };

        std::map<std::string, std::vector<int>> sub_groups;
        bool merge_small = (raw_clusters.size() > 10 || cards.size() >= 24);
        for (auto &kv : raw_clusters) {
            bool keep_louvain = (!merge_small) || (kv.second.size() >= 3);
            if (keep_louvain) {
                std::string key = "L:" + std::to_string(kv.first);
                for (int ci : kv.second) sub_groups[key].push_back(ci);
            } else {
                for (int ci : kv.second) {
                    std::string d = top_dir_of(ci);
                    std::string key = d.empty() ? "D:root" : ("D:" + d);
                    sub_groups[key].push_back(ci);
                }
            }
        }

        struct SubSys {
            std::string label;
            std::vector<int> members;
            bool has_entry = false;
            bool all_headers = true;
            int total_loc = 0;
            int layer = 0;
            bool isolated = false;
            float w = 0.0f, h = 0.0f;
            float x0 = 0.0f, y0 = 0.0f;
            std::vector<float> rel_x, rel_y;
        };
        std::vector<SubSys> subs;
        std::vector<int> card_to_sub(cards.size(), 0);
        for (auto &kv : sub_groups) {
            SubSys ss;
            ss.members = kv.second;
            std::map<std::string, int> dir_cnt;
            int best_ci = ss.members[0];
            for (int ci : ss.members) {
                card_to_sub[ci] = (int)subs.size();
                if (cards[ci].has_entry) ss.has_entry = true;
                if (!cards[ci].is_header) ss.all_headers = false;
                ss.total_loc += cards[ci].total_loc;
                std::string d = top_dir_of(ci);
                dir_cnt[d.empty() ? "root" : d]++;
                if (cards[ci].total_loc + in_deg[ci] * 10 > cards[best_ci].total_loc + in_deg[best_ci] * 10)
                    best_ci = ci;
            }
            std::string dom_dir; int dom_cnt = 0;
            for (const auto &dk : dir_cnt) {
                if (dk.second > dom_cnt) { dom_cnt = dk.second; dom_dir = dk.first; }
            }
            std::string top_stem = basename_of(idx.files[cards[best_ci].fid].path);
            size_t dot = top_stem.rfind('.');
            if (dot != std::string::npos) top_stem = top_stem.substr(0, dot);
            if (ss.members.size() == 1) {
                ss.label = top_stem;
            } else if (!dom_dir.empty() && dom_dir != "root") {
                size_t sl = dom_dir.rfind('/');
                std::string short_dir = (sl != std::string::npos) ? dom_dir.substr(sl + 1) : dom_dir;
                if (short_dir == top_stem) ss.label = short_dir;
                else ss.label = short_dir + " / " + top_stem;
            } else {
                ss.label = top_stem + " (+" + std::to_string(ss.members.size() - 1) + ")";
            }
            subs.push_back(std::move(ss));
        }

        /* 2. Build Subsystem->Subsystem dependency graph */
        std::map<std::pair<int, int>, FEdgeAcc> sedge_map;
        for (const auto &kv : fedge_map) {
            int sa = card_to_sub[kv.first.first], sb = card_to_sub[kv.first.second];
            if (sa == sb) continue;
            auto &acc = sedge_map[{sa, sb}];
            acc.calls += kv.second.calls;
            acc.reads += kv.second.reads;
            acc.muts  += kv.second.muts;
            acc.weight += kv.second.weight;
        }

        std::vector<int> sub_in(subs.size(), 0), sub_out(subs.size(), 0);
        std::vector<std::vector<int>> fwd_adj(subs.size());
        for (const auto &kv : sedge_map) {
            int sa = kv.first.first, sb = kv.first.second;
            sub_out[sa] += kv.second.weight;
            sub_in[sb]  += kv.second.weight;
            auto rev = sedge_map.find({sb, sa});
            bool is_fwd = (rev == sedge_map.end()) || (kv.second.weight > rev->second.weight) ||
                          (kv.second.weight == rev->second.weight && sa < sb);
            if (is_fwd) fwd_adj[sa].push_back(sb);
        }

        const int MAX_LAYERS = 4;
        for (size_t s = 0; s < subs.size(); s++) {
            if (sub_in[s] == 0 && sub_out[s] == 0) {
                subs[s].isolated = true;
                subs[s].layer = 0;
            } else if (subs[s].has_entry) {
                subs[s].layer = 0;
            } else if (subs[s].all_headers) {
                subs[s].layer = MAX_LAYERS - 1;
            } else {
                subs[s].layer = (sub_in[s] == 0) ? 0 : 1;
            }
        }
        for (int iter = 0; iter < 6; iter++) {
            bool changed = false;
            for (size_t u = 0; u < subs.size(); u++) {
                if (subs[u].isolated) continue;
                for (int v : fwd_adj[u]) {
                    if (subs[v].isolated || subs[v].has_entry) continue;
                    int want = std::min(MAX_LAYERS - 1, subs[u].layer + 1);
                    if (want > subs[v].layer) {
                        subs[v].layer = want;
                        changed = true;
                    }
                }
            }
            if (!changed) break;
        }
        /* If cyclic OOP coupling pushed >70% of subsystems into one layer, stratify cleanly by net flow ratio */
        int active_sub_cnt = 0;
        int l_counts[MAX_LAYERS] = {0};
        for (const auto &ss : subs) if (!ss.isolated) { active_sub_cnt++; l_counts[ss.layer]++; }
        int max_l_cnt = 0;
        for (int l = 0; l < MAX_LAYERS; l++) max_l_cnt = std::max(max_l_cnt, l_counts[l]);
        bool used_ratio_fallback = false;
        if (active_sub_cnt >= 6 && max_l_cnt * 10 > active_sub_cnt * 7) {
            used_ratio_fallback = true;
            std::vector<int> act;
            for (size_t s = 0; s < subs.size(); s++) if (!subs[s].isolated) act.push_back((int)s);
            std::sort(act.begin(), act.end(), [&](int a, int b) {
                double fa = (double)(sub_out[a] - sub_in[a]) / (double)std::max(1, sub_out[a] + sub_in[a]);
                double fb = (double)(sub_out[b] - sub_in[b]) / (double)std::max(1, sub_out[b] + sub_in[b]);
                if (std::fabs(fa - fb) > 1e-4) return fa > fb;
                return subs[a].total_loc > subs[b].total_loc;
            });
            for (size_t k = 0; k < act.size(); k++) {
                subs[act[k]].layer = (int)((k * MAX_LAYERS) / act.size());
            }
        }
        std::set<int> used_layers;
        for (const auto &ss : subs) if (!ss.isolated) used_layers.insert(ss.layer);
        std::map<int, int> layer_remap;
        int num_layers = 0;
        for (int l : used_layers) layer_remap[l] = num_layers++;
        for (auto &ss : subs) if (!ss.isolated) ss.layer = layer_remap[ss.layer];

        /* 3. Compact 2D Skyline Pack files INSIDE each Subsystem Box */
        const float SUB_PAD = 52.0f;
        const float SUB_HDR_H = 195.0f;
        const float FILE_GAP = 64.0f;
        for (auto &ss : subs) {
            std::sort(ss.members.begin(), ss.members.end(), [&](int a, int b) {
                if (cards[a].has_entry != cards[b].has_entry) return cards[a].has_entry > cards[b].has_entry;
                if (cards[a].is_header != cards[b].is_header) return cards[a].is_header < cards[b].is_header;
                if (out_tu_deg[a] != out_tu_deg[b]) return out_tu_deg[a] > out_tu_deg[b];
                return cards[a].total_loc > cards[b].total_loc;
            });
            double s_area = 0.0;
            float max_fw = 0.0f;
            for (int ci : ss.members) {
                s_area += (double)(cards[ci].box_w + FILE_GAP) * (double)(cards[ci].box_h + FILE_GAP);
                max_fw = std::max(max_fw, cards[ci].box_w + FILE_GAP);
            }
            float target_w = std::max(max_fw, (float)std::sqrt(s_area * 1.35));
            struct SkySeg { float x0, x1, y; };
            std::vector<SkySeg> sky = { { 0.0f, target_w, 0.0f } };
            ss.rel_x.resize(ss.members.size(), 0.0f);
            ss.rel_y.resize(ss.members.size(), 0.0f);
            float max_x = 0.0f, max_y = 0.0f;

            for (size_t k = 0; k < ss.members.size(); k++) {
                int ci = ss.members[k];
                float w = cards[ci].box_w + FILE_GAP;
                float h = cards[ci].box_h + FILE_GAP;
                float best_y = 1e30f, best_x = 0.0f;
                for (size_t i = 0; i < sky.size(); i++) {
                    float cx = sky[i].x0;
                    if (cx + w > target_w + 0.5f) continue;
                    float cy = sky[i].y;
                    for (size_t j = i; j < sky.size() && sky[j].x0 < cx + w - 0.5f; j++)
                        if (sky[j].y > cy) cy = sky[j].y;
                    if (cy < best_y - 0.5f || (std::fabs(cy - best_y) <= 0.5f && cx < best_x)) {
                        best_y = cy; best_x = cx;
                    }
                }
                ss.rel_x[k] = best_x;
                ss.rel_y[k] = best_y;
                max_x = std::max(max_x, best_x + cards[ci].box_w);
                max_y = std::max(max_y, best_y + cards[ci].box_h);
                float nx0 = best_x, nx1 = best_x + w, ny = best_y + h;
                std::vector<SkySeg> next;
                bool inserted = false;
                for (const auto &seg : sky) {
                    if (seg.x1 <= nx0 + 0.1f) next.push_back(seg);
                    else if (seg.x0 >= nx1 - 0.1f) {
                        if (!inserted) { next.push_back({nx0, nx1, ny}); inserted = true; }
                        next.push_back(seg);
                    } else {
                        if (seg.x0 < nx0 - 0.1f) next.push_back({seg.x0, nx0, seg.y});
                        if (!inserted) { next.push_back({nx0, nx1, ny}); inserted = true; }
                        if (seg.x1 > nx1 + 0.1f) next.push_back({nx1, seg.x1, seg.y});
                    }
                }
                if (!inserted) next.push_back({nx0, nx1, ny});
                sky.clear();
                for (const auto &seg : next) {
                    if (!sky.empty() && std::fabs(sky.back().y - seg.y) < 0.5f && std::fabs(sky.back().x1 - seg.x0) < 0.5f)
                        sky.back().x1 = seg.x1;
                    else sky.push_back(seg);
                }
            }
            ss.w = SUB_PAD * 2 + max_x;
            ss.h = SUB_PAD * 2 + SUB_HDR_H + max_y;
        }

        /* 4. Sugiyama Barycenter Ordering within each L->R Flow Column */
        std::vector<std::vector<int>> cols(std::max(1, num_layers));
        std::vector<int> iso_subs;
        for (size_t s = 0; s < subs.size(); s++) {
            if (subs[s].isolated) iso_subs.push_back((int)s);
            else cols[subs[s].layer].push_back((int)s);
        }
        std::vector<float> sub_order_y(subs.size(), 0.0f);
        for (int l = 0; l < num_layers; l++) {
            std::sort(cols[l].begin(), cols[l].end(), [&](int a, int b) {
                return subs[a].total_loc > subs[b].total_loc;
            });
            for (size_t k = 0; k < cols[l].size(); k++) sub_order_y[cols[l][k]] = (float)k;
        }
        /* O(E) precomputed barycenter ordering (never scan sedge_map inside std::sort!) */
        for (int pass = 0; pass < 2; pass++) {
            for (int l = 1; l < num_layers; l++) {
                std::vector<double> bsum(subs.size(), 0.0), bw(subs.size(), 0.0);
                for (const auto &kv : sedge_map) {
                    int sa = kv.first.first, sb = kv.first.second;
                    if (subs[sb].layer == l && subs[sa].layer < l) {
                        bsum[sb] += sub_order_y[sa] * kv.second.weight;
                        bw[sb]   += kv.second.weight;
                    }
                }
                std::vector<double> bary(subs.size(), 1e9);
                for (int s : cols[l]) if (bw[s] > 0.0) bary[s] = bsum[s] / bw[s];
                std::sort(cols[l].begin(), cols[l].end(), [&](int a, int b) {
                    if (std::fabs(bary[a] - bary[b]) > 1e-3) return bary[a] < bary[b];
                    return subs[a].total_loc > subs[b].total_loc;
                });
                for (size_t k = 0; k < cols[l].size(); k++) sub_order_y[cols[l][k]] = (float)k;
            }
        }

        /* 5. Position Subsystem Columns Left-to-Right with Routing Channels */
        const float COL_GAP_X = 520.0f;
        /* Scale vertical gap between subsystems so perched folder-tabs NEVER collide at fit zoom */
        float est_h = 0.0f;
        for (int l = 0; l < num_layers; l++) {
            float ch = 0.0f;
            for (int s : cols[l]) ch += subs[s].h;
            est_h = std::max(est_h, ch);
        }
        const float ROW_GAP_Y = std::max(280.0f, std::min(750.0f, est_h * 0.024f));
        std::vector<float> col_w(num_layers, 0.0f), col_h(num_layers, 0.0f);
        float max_col_h = 0.0f;
        for (int l = 0; l < num_layers; l++) {
            for (size_t k = 0; k < cols[l].size(); k++) {
                int s = cols[l][k];
                col_w[l] = std::max(col_w[l], subs[s].w);
                col_h[l] += subs[s].h + (k > 0 ? ROW_GAP_Y : 0.0f);
            }
            max_col_h = std::max(max_col_h, col_h[l]);
        }

        float cur_x = 80.0f;
        float flow_y0 = 100.0f;
        float flow_y1 = flow_y0 + max_col_h;
        static const char *col_labels_flow[4]  = { "TOP-LEVEL (CALLERS)", "CALLERS / MID", "SHARED", "FOUNDATION / DATA" };
        static const char *col_labels_ratio[4] = { "HIGH OUTFLOW (CALLERS)", "OUTFLOW / MIXED", "INFLOW / MIXED", "HIGH INFLOW (FOUNDATION)" };
        const char **col_labels = used_ratio_fallback ? col_labels_ratio : col_labels_flow;
        for (int l = 0; l < num_layers; l++) {
            float cy = flow_y0 + std::max(0.0f, (max_col_h - col_h[l]) * 0.5f);
            for (int s : cols[l]) {
                subs[s].x0 = cur_x + (col_w[l] - subs[s].w) * 0.5f;
                subs[s].y0 = cy;
                cy += subs[s].h + ROW_GAP_Y;
            }
            const char *lbl = (num_layers == 1) ? "SUBSYSTEMS"
                            : (l == 0) ? col_labels[0]
                            : (l == num_layers - 1) ? col_labels[3]
                            : (num_layers == 3 ? "MID-LAYER" : (l == 1 ? col_labels[1] : col_labels[2]));
            TierBand tb;
            tb.tier = l;
            tb.label = lbl;
            tb.x0 = cur_x - 28.0f;
            tb.x1 = cur_x + col_w[l] + 28.0f;
            tb.y0 = flow_y0 - 185.0f;
            tb.y1 = flow_y1 + 28.0f;
            tb.is_column = true;
            st.tier_bands.push_back(tb);
            cur_x += col_w[l] + COL_GAP_X;
        }

        if (!iso_subs.empty()) {
            float iso_gap = std::max(240.0f, max_col_h * 0.026f);
            float iso_y = flow_y1 + iso_gap;
            float iso_x = 80.0f;
            float max_iso_w = std::max(2800.0f, cur_x - COL_GAP_X - 80.0f);
            float row_h = 0.0f, iso_y1 = iso_y;
            for (int s : iso_subs) {
                if (iso_x > 80.0f && iso_x + subs[s].w > 80.0f + max_iso_w) {
                    iso_x = 80.0f;
                    iso_y += row_h + ROW_GAP_Y;
                    row_h = 0.0f;
                }
                subs[s].x0 = iso_x;
                subs[s].y0 = iso_y;
                iso_x += subs[s].w + 96.0f;
                row_h = std::max(row_h, subs[s].h);
                iso_y1 = std::max(iso_y1, iso_y + subs[s].h);
            }
            TierBand tb;
            tb.tier = num_layers;
            tb.label = "STANDALONE / UNCOUPLED";
            tb.x0 = 56.0f;
            tb.x1 = std::max(cur_x - COL_GAP_X + 24.0f, iso_x);
            tb.y0 = flow_y1 + iso_gap * 0.55f;
            tb.y1 = iso_y1 + 24.0f;
            tb.is_column = false;
            st.tier_bands.push_back(tb);
        }

        /* 6. Emit ClusterHulls, File ContainerBoxes, and Nodes */
        std::vector<int> sub_to_hull(subs.size(), -1);
        for (size_t s = 0; s < subs.size(); s++) {
            const SubSys &ss = subs[s];
            ClusterHull ch;
            ch.cluster_id = (uint32_t)s;
            ch.tier = ss.layer;
            ch.file_count = (int)ss.members.size();
            ch.total_loc = ss.total_loc;
            ch.label = ss.label;
            ch.x0 = ss.x0; ch.y0 = ss.y0;
            ch.x1 = ss.x0 + ss.w; ch.y1 = ss.y0 + ss.h;
            sub_to_hull[s] = (int)st.cluster_hulls.size();
            st.cluster_hulls.push_back(ch);

            for (size_t k = 0; k < ss.members.size(); k++) {
                int ci = ss.members[k];
                const FileCard &fc = cards[ci];
                float px = ss.x0 + SUB_PAD + ss.rel_x[k];
                float py = ss.y0 + SUB_PAD + SUB_HDR_H + ss.rel_y[k];

                ContainerBox cbox;
                cbox.id = fc.fid;
                cbox.title = rel_path_of(common_root, idx.files[fc.fid].path);
                cbox.subtitle = "";
                cbox.includes = fc.incs;
                cbox.is_header = fc.is_header;
                cbox.has_entry = fc.has_entry;
                cbox.tier = ss.layer;
                cbox.cluster_id = (uint32_t)s;
                cbox.struct_count = fc.struct_count;
                cbox.func_count = fc.func_count;
                cbox.total_loc = fc.total_loc;
                cbox.x0 = px; cbox.y0 = py;
                cbox.x1 = px + fc.box_w; cbox.y1 = py + fc.box_h;
                card_to_container[ci] = (int)st.containers.size();
                st.containers.push_back(cbox);

                float ox = px + PAD;
                float oy = py + PAD + fc.header_h;
                for (const auto &cb : fc.blocks) {
                    float sw, sh; int scols, srows;
                    compute_struct_dims(idx, cb.si, max_struct_bytes, sw, sh, scols, srows);
                    GraphNode sn;
                    sn.is_struct = true;
                    sn.role = NodeRole::Struct;
                    sn.row_idx = cb.si;
                    sn.group_id = fc.fid;
                    sn.w = sw; sn.h = sh;
                    sn.struct_field_cols = scols;
                    sn.struct_display_rows = srows;
                    sn.x = ox + cb.rx + cb.w * 0.5f;
                    sn.y = oy + cb.ry + sh * 0.5f;
                    st.struct_to_node[cb.si] = (int)st.nodes.size();
                    st.nodes.push_back(sn);

                    float fx0 = ox + cb.rx;
                    float fy0 = oy + cb.ry + sh + GAP_Y;
                    for (GraphNode gn : cb.fns) {
                        gn.x += fx0;
                        gn.y += fy0;
                        st.func_to_node[gn.row_idx] = (int)st.nodes.size();
                        st.nodes.push_back(gn);
                    }
                }
                for (GraphNode gn : fc.free_nodes) {
                    gn.x += ox;
                    gn.y += oy + fc.free_y0;
                    st.func_to_node[gn.row_idx] = (int)st.nodes.size();
                    st.nodes.push_back(gn);
                }
            }
        }

        /* 7. Emit Bundled Subsystem->Subsystem Highway Edges & File->File Edges */
        for (const auto &kv : sedge_map) {
            int ha = sub_to_hull[kv.first.first];
            int hb = sub_to_hull[kv.first.second];
            if (ha < 0 || hb < 0 || ha == hb) continue;
            ClusterAggEdge ce;
            ce.from_hull = ha;
            ce.to_hull = hb;
            ce.call_count = kv.second.calls;
            ce.read_count = kv.second.reads;
            ce.mutate_count = kv.second.muts;
            ce.total_weight = kv.second.weight;
            ce.is_backedge = (subs[kv.first.first].layer > subs[kv.first.second].layer);
            st.cluster_edges.push_back(ce);
        }
        std::sort(st.cluster_edges.begin(), st.cluster_edges.end(),
                  [](const ClusterAggEdge &a, const ClusterAggEdge &b) { return a.total_weight > b.total_weight; });
        for (const auto &kv : fedge_map) {
            int ca = card_to_container[kv.first.first];
            int cb = card_to_container[kv.first.second];
            if (ca < 0 || cb < 0 || ca == cb) continue;
            FileAggEdge fe;
            fe.from_container = ca;
            fe.to_container = cb;
            fe.call_count = kv.second.calls;
            fe.read_count = kv.second.reads;
            fe.mutate_count = kv.second.muts;
            fe.total_weight = kv.second.weight;
            fe.is_backedge = (st.containers[ca].tier > st.containers[cb].tier && !st.containers[cb].is_header);
            st.file_agg_edges.push_back(fe);
        }








        int max_c_loc = 1;
        for (const auto &c : st.containers) max_c_loc = std::max(max_c_loc, c.total_loc);
        for (auto &c : st.containers)
            c.rel_loc = std::sqrt((float)c.total_loc / (float)std::max(1, max_c_loc));
        } /* end FileTU vs Buoyancy */
    }
    /* ================================================================== */
    /* VIEW MODE C: CODEPATH / EXECUTION FLOW DAG (Call-Site Line Order)  */
    /* ================================================================== */
    else if (st.view_mode == ViewMode::Codepath) {
        MC_PROF_SCOPE("layout_mode_codepath");
        /* Choose default root: first main(), else highest out-degree function */
        if (st.codepath_root_fn >= idx.function_count) {
            uint32_t best = INDEX_INVALID_IDX;
            for (uint32_t fi = 0; fi < idx.function_count; fi++) {
                if (classify_func_role(idx.funcs[fi]) == NodeRole::EntryPoint) { best = fi; break; }
            }
            if (best == INDEX_INVALID_IDX && idx.function_count > 0) {
                std::vector<int> outc(idx.function_count, 0);
                for (uint32_t e = 0; e < idx.edge_count; e++) {
                    if (idx.edges[e].kind == EDGE_CALL && idx.edges[e].from_fn < idx.function_count)
                        outc[idx.edges[e].from_fn]++;
                }
                best = 0;
                for (uint32_t fi = 1; fi < idx.function_count; fi++) {
                    if (outc[fi] > outc[best]) best = fi;
                }
            }
            st.codepath_root_fn = best;
        }

        if (st.codepath_root_fn < idx.function_count) {
            /* Precompute outgoing calls sorted by source line number + struct READ/MUTATE summaries */
            struct CallTarget { uint32_t to_fn; uint32_t line; };
            std::vector<std::vector<CallTarget>> callees(idx.function_count);
            std::vector<std::set<std::string>> fn_reads(idx.function_count), fn_muts(idx.function_count);

            for (uint32_t e = 0; e < idx.edge_count; e++) {
                const EdgeRow &ed = idx.edges[e];
                if (ed.from_fn >= idx.function_count) continue;
                if ((ed.kind == EDGE_CALL || ed.kind == EDGE_CALLBACK || ed.kind == EDGE_INDIRECT) &&
                    ed.to_fn < idx.function_count && ed.to_fn != ed.from_fn) {
                    callees[ed.from_fn].push_back({ed.to_fn, ed.line});
                }
                if (ed.struct_idx < idx.struct_count) {
                    const char *sname = idx.structs[ed.struct_idx].name;
                    if (sname[0] && strncmp(sname, "anon_", 5) != 0) {
                        if (ed.kind == EDGE_MUTATE || ed.kind == EDGE_INIT || ed.kind == EDGE_DESTROY)
                            fn_muts[ed.from_fn].insert(sname);
                        else if (ed.kind == EDGE_READ)
                            fn_reads[ed.from_fn].insert(sname);
                    }
                }
            }
            for (auto &cv : callees) {
                std::sort(cv.begin(), cv.end(), [](const CallTarget &a, const CallTarget &b) {
                    return a.line < b.line;
                });
            }

            /* BFS up to st.codepath_max_depth preserving call-site execution order */
            int max_d = std::max(1, std::min(8, st.codepath_max_depth));
            std::vector<int> depth_of(idx.function_count, -1);
            std::vector<std::vector<uint32_t>> cols(max_d + 1);
            depth_of[st.codepath_root_fn] = 0;
            cols[0].push_back(st.codepath_root_fn);

            for (int d = 0; d < max_d; d++) {
                for (uint32_t u : cols[d]) {
                    std::set<uint32_t> seen_child;
                    for (const auto &ct : callees[u]) {
                        uint32_t v = ct.to_fn;
                        if (seen_child.count(v)) continue;
                        seen_child.insert(v);
                        if (!st.codepath_show_static && classify_func_role(idx.funcs[v]) == NodeRole::StaticFunc)
                            continue;
                        if (depth_of[v] == -1) {
                            depth_of[v] = d + 1;
                            cols[d + 1].push_back(v);
                        }
                    }
                }
            }

            const float CP_W = 286.0f;
            const float CP_GAP_X = 24.0f;
            const float CP_GAP_Y = 16.0f;
            const float CP_BAND_GAP = 86.0f;
            float max_col_h = 0.0f;
            std::vector<int> subcols_of(max_d + 1, 1);
            std::vector<float> col_widths(max_d + 1, CP_W);
            std::vector<float> col_heights(max_d + 1, 0.0f);

            for (int d = 0; d <= max_d; d++) {
                if (cols[d].empty()) continue;
                int sc = (cols[d].size() > 24) ? 3 : (cols[d].size() > 11) ? 2 : 1;
                subcols_of[d] = sc;
                col_widths[d] = sc * CP_W + (sc - 1) * CP_GAP_X;
                int per_sc = (int)((cols[d].size() + (size_t)sc - 1) / (size_t)sc);
                float max_sc_h = 0.0f;
                for (int s = 0; s < sc; s++) {
                    float y = 0.0f;
                    for (int r = 0; r < per_sc; r++) {
                        size_t idx_f = (size_t)(s * per_sc + r);
                        if (idx_f >= cols[d].size()) break;
                        uint32_t fi = cols[d][idx_f];
                        bool has_pills = !fn_reads[fi].empty() || !fn_muts[fi].empty();
                        y += (has_pills ? 86.0f : 62.0f) + CP_GAP_Y;
                    }
                    if (y > 0.0f) max_sc_h = std::max(max_sc_h, y - CP_GAP_Y);
                }
                col_heights[d] = max_sc_h;
                max_col_h = std::max(max_col_h, col_heights[d]);
            }

            float cur_cx = 60.0f;
            for (int d = 0; d <= max_d; d++) {
                if (cols[d].empty()) continue;
                int sc = subcols_of[d];
                int per_sc = (int)((cols[d].size() + (size_t)sc - 1) / (size_t)sc);
                float start_y = 70.0f + std::max(0.0f, (max_col_h - col_heights[d]) * 0.5f);

                ContainerBox cbox;
                cbox.id = (uint32_t)d;
                char clbl[64];
                if (d == 0) snprintf(clbl, sizeof(clbl), "Entry");
                else snprintf(clbl, sizeof(clbl), "Depth %d (%zu calls)", d, cols[d].size());
                cbox.title = clbl;
                cbox.func_count = (int)cols[d].size();
                cbox.x0 = cur_cx - 18.0f;
                cbox.y0 = start_y - 38.0f;
                cbox.x1 = cur_cx + col_widths[d] + 18.0f;
                cbox.y1 = start_y + col_heights[d] + 18.0f;
                st.containers.push_back(cbox);

                for (int s = 0; s < sc; s++) {
                    float cy = start_y;
                    float sx = cur_cx + s * (CP_W + CP_GAP_X);
                    for (int r = 0; r < per_sc; r++) {
                        size_t idx_f = (size_t)(s * per_sc + r);
                        if (idx_f >= cols[d].size()) break;
                        uint32_t fi = cols[d][idx_f];
                        GraphNode gn = make_fn_node(fi, idx.funcs[fi].file_idx, CP_W);
                        gn.codepath_depth = d;
                        for (const auto &sn : fn_muts[fi]) {
                            if (gn.mutates_structs.size() < 3) gn.mutates_structs.push_back(sn);
                        }
                        for (const auto &sn : fn_reads[fi]) {
                            if (fn_muts[fi].count(sn)) continue;
                            if (gn.reads_structs.size() < 3) gn.reads_structs.push_back(sn);
                        }
                        bool has_pills = !gn.reads_structs.empty() || !gn.mutates_structs.empty();
                        gn.h = has_pills ? 86.0f : 62.0f;
                        gn.x = sx + CP_W * 0.5f;
                        gn.y = cy + gn.h * 0.5f;
                        cy += gn.h + CP_GAP_Y;
                        st.func_to_node[fi] = (int)st.nodes.size();
                        st.nodes.push_back(gn);
                    }
                }
                cur_cx += col_widths[d] + CP_BAND_GAP;
            }
        }
    }
    /* ================================================================== */
    /* VIEW MODE D: CLASSES / OOP VIEW (C#, C++, Python, & C-style OOP)   */
    /* Groups each class/struct with its owned methods (Class.Method,     */
    /* Class::Method, or C first-arg self / prefix_ functions) as UML     */
    /* class cards stratified L->R by inter-class dependency flow.        */
    /* ================================================================== */
    else if (st.view_mode == ViewMode::Classes) {
        MC_PROF_SCOPE("layout_mode_classes");
        std::unordered_map<std::string_view, uint32_t> cls_name_map;
        std::unordered_map<std::string, uint32_t> cls_lower_map;
        cls_name_map.reserve(idx.struct_count * 2 + 16);
        cls_lower_map.reserve(idx.struct_count * 2 + 16);
        for (uint32_t si = 0; si < idx.struct_count; si++) {
            const char *sn = idx.structs[si].name;
            if (!sn[0] || strncmp(sn, "anon_", 5) == 0) continue;
            cls_name_map.emplace(std::string_view(sn), si);
            std::string lo(sn);
            for (char &c : lo) c = (char)tolower((unsigned char)c);
            cls_lower_map.emplace(std::move(lo), si);
        }

        /* Resolve owning class for every function:
           1. Explicit OOP qualifier (ClassName.Method or ClassName::Method)
           2. C-style OOP: first parameter mentions a struct type (self ptr)
           3. C-style OOP: function name starts with lower(struct_name) + "_" and touches that struct */
        std::vector<uint32_t> fn_owner(idx.function_count, INDEX_INVALID_IDX);
        std::vector<std::vector<uint32_t>> cls_methods(idx.struct_count);
        std::vector<uint32_t> free_funcs;

        for (uint32_t fi = 0; fi < idx.function_count; fi++) {
            const FuncRow &fr = idx.funcs[fi];
            const char *fn = fr.name;
            uint32_t owner = INDEX_INVALID_IDX;

            /* 1. Explicit OOP qualifier (C# / Python '.' or C++ '::') */
            const char *dot = strrchr(fn, '.');
            const char *col = strrchr(fn, ':');
            if (dot && dot > fn) {
                auto it = cls_name_map.find(std::string_view(fn, (size_t)(dot - fn)));
                if (it != cls_name_map.end()) owner = it->second;
            }
            if (owner == INDEX_INVALID_IDX && col && col > fn + 1 && col[-1] == ':') {
                auto it = cls_name_map.find(std::string_view(fn, (size_t)(col - 1 - fn)));
                if (it != cls_name_map.end()) owner = it->second;
            }

            /* 2. C-style OOP: first parameter takes Struct* / const Struct* self */
            if (owner == INDEX_INVALID_IDX) {
                const char *lp = strchr(fr.signature, '(');
                if (lp) {
                    const char *p = lp + 1;
                    while (*p && *p != ',' && *p != ')') {
                        if (isalpha((unsigned char)*p) || *p == '_') {
                            const char *s = p;
                            while (isalnum((unsigned char)*p) || *p == '_') p++;
                            auto it = cls_name_map.find(std::string_view(s, (size_t)(p - s)));
                            if (it != cls_name_map.end()) { owner = it->second; break; }
                        } else p++;
                    }
                }
            }

            /* 3. C-style OOP: prefix_fn matching lower(struct_name) + "_" */
            if (owner == INDEX_INVALID_IDX) {
                const char *us = strchr(fn, '_');
                if (us && us > fn + 1) {
                    std::string pre(fn, (size_t)(us - fn));
                    for (char &c : pre) c = (char)tolower((unsigned char)c);
                    auto it = cls_lower_map.find(pre);
                    if (it != cls_lower_map.end()) owner = it->second;
                }
            }

            fn_owner[fi] = owner;
            if (owner < idx.struct_count) {
                cls_methods[owner].push_back(fi);
            } else {
                free_funcs.push_back(fi);
            }
        }

        /* Build inter-class dependency graph (calls + struct reads/mutations between classes) */
        struct CEdgeAcc { int calls = 0, reads = 0, muts = 0, weight = 0; };
        std::map<std::pair<uint32_t, uint32_t>, CEdgeAcc> cflow_map;
        std::vector<int> c_in(idx.struct_count, 0), c_out(idx.struct_count, 0);
        for (uint32_t e = 0; e < idx.edge_count; e++) {
            const EdgeRow &ed = idx.edges[e];
            if (ed.from_fn >= idx.function_count) continue;
            uint32_t ca = fn_owner[ed.from_fn];
            if (ca >= idx.struct_count) continue;
            uint32_t cb = INDEX_INVALID_IDX;
            if (ed.struct_idx < idx.struct_count) cb = ed.struct_idx;
            else if (ed.to_fn < idx.function_count) cb = fn_owner[ed.to_fn];
            if (cb >= idx.struct_count || ca == cb) continue;
            auto &acc = cflow_map[{ca, cb}];
            if (ed.kind == EDGE_MUTATE || ed.kind == EDGE_INIT || ed.kind == EDGE_DESTROY) {
                acc.muts++; acc.weight += 3;
            } else if (ed.kind == EDGE_READ) {
                acc.reads++; acc.weight += 2;
            } else {
                acc.calls++; acc.weight += 2;
            }
        }
        for (const auto &kv : cflow_map) {
            c_out[kv.first.first] += kv.second.weight;
            c_in[kv.first.second] += kv.second.weight;
        }

        /* Pack each Class Card: top State/Fields block + bottom owned Methods grid */
        struct ClassCard {
            float sw = 0, sh = 0;
            int scols = 1, srows = 0;
            std::vector<GraphNode> m_nodes;
            float mw = 0, mh = 0;
            float box_w = 0, box_h = 0;
            int layer = 0;
            bool is_active = false;
        };
        std::vector<ClassCard> ccards(idx.struct_count);
        const float CLS_HDR_H = 54.0f;
        const float CLS_SEC_GAP = 20.0f;
        std::vector<uint32_t> active_classes, data_classes;

        for (uint32_t si = 0; si < idx.struct_count; si++) {
            ClassCard &cc = ccards[si];
            compute_struct_dims(idx, si, max_struct_bytes, cc.sw, cc.sh, cc.scols, cc.srows);
            auto &mv = cls_methods[si];
            if (!mv.empty()) {
                int mc = std::max(1, std::min(5, (int)std::ceil(std::sqrt((double)mv.size() * 0.85))));
                pack_fn_grid(mv, si, std::max(cc.sw, (float)mc * FN_W + (float)(mc - 1) * GAP_X),
                             mc, cc.m_nodes, cc.mw, cc.mh);
                for (auto &gn : cc.m_nodes) gn.param_struct_idx = si;
                cc.box_w = PAD * 2 + std::max(cc.sw, cc.mw);
                cc.box_h = PAD * 2 + CLS_HDR_H + cc.sh + CLS_SEC_GAP + cc.mh;
                cc.is_active = true;
                active_classes.push_back(si);
            } else {
                cc.box_w = cc.sw;
                cc.box_h = cc.sh;
                cc.is_active = false;
                if (c_in[si] > 0 || c_out[si] > 0) active_classes.push_back(si);
                else data_classes.push_back(si);
            }
        }

        /* Stratify active classes into 4 L->R architectural columns by net dependency flow */
        const int MAX_CL = 4;
        if (!active_classes.empty()) {
            std::sort(active_classes.begin(), active_classes.end(), [&](uint32_t a, uint32_t b) {
                double fa = (double)(c_out[a] - c_in[a]) / (double)std::max(1, c_out[a] + c_in[a]);
                double fb = (double)(c_out[b] - c_in[b]) / (double)std::max(1, c_out[b] + c_in[b]);
                if (std::fabs(fa - fb) > 1e-4) return fa > fb;
                if (cls_methods[a].size() != cls_methods[b].size()) return cls_methods[a].size() > cls_methods[b].size();
                return idx.structs[a].size_bytes > idx.structs[b].size_bytes;
            });
            for (size_t k = 0; k < active_classes.size(); k++) {
                ccards[active_classes[k]].layer = (int)((k * MAX_CL) / active_classes.size());
            }
        }

        std::vector<std::vector<uint32_t>> ccols(MAX_CL);
        for (uint32_t si : active_classes) ccols[ccards[si].layer].push_back(si);

        /* O(E) precomputed barycenter ordering within each column */
        std::vector<float> c_order_y(idx.struct_count, 0.0f);
        for (int l = 0; l < MAX_CL; l++) {
            std::sort(ccols[l].begin(), ccols[l].end(), [&](uint32_t a, uint32_t b) {
                int da = (int)cls_methods[a].size() + c_in[a] + c_out[a];
                int db = (int)cls_methods[b].size() + c_in[b] + c_out[b];
                if (da != db) return da > db;
                return idx.structs[a].size_bytes > idx.structs[b].size_bytes;
            });
            for (size_t k = 0; k < ccols[l].size(); k++) c_order_y[ccols[l][k]] = (float)k;
        }
        for (int l = 1; l < MAX_CL; l++) {
            std::vector<double> bsum(idx.struct_count, 0.0), bw(idx.struct_count, 0.0);
            for (const auto &kv : cflow_map) {
                uint32_t ca = kv.first.first, cb = kv.first.second;
                if (ccards[cb].layer == l && ccards[ca].layer < l) {
                    bsum[cb] += c_order_y[ca] * kv.second.weight;
                    bw[cb]   += kv.second.weight;
                }
            }
            std::vector<double> bary(idx.struct_count, 1e9);
            for (uint32_t s : ccols[l]) if (bw[s] > 0.0) bary[s] = bsum[s] / bw[s];
            std::sort(ccols[l].begin(), ccols[l].end(), [&](uint32_t a, uint32_t b) {
                if (std::fabs(bary[a] - bary[b]) > 1e-3) return bary[a] < bary[b];
                return cls_methods[a].size() > cls_methods[b].size();
            });
            for (size_t k = 0; k < ccols[l].size(); k++) c_order_y[ccols[l][k]] = (float)k;
        }

        const float CCOL_GAP_X = 480.0f;
        const float CROW_GAP_Y = 110.0f;
        float cur_x = 80.0f, flow_y0 = 100.0f, flow_y1 = flow_y0;
        static const char *cl_labels[4] = { "CONTROLLERS / ENTRY", "CORE CLASSES", "COMPONENTS", "DATA / MODELS" };
        std::vector<int> cls_to_container(idx.struct_count, -1);

        auto emit_class_card = [&](uint32_t si, float x0, float y0, int tier) {
            const ClassCard &cc = ccards[si];
            bool has_m = !cc.m_nodes.empty();
            ContainerBox cbox;
            cbox.id = si;
            cbox.title = idx.structs[si].name;
            cbox.subtitle = basename_of(idx.structs[si].file_idx < idx.file_count ? idx.files[idx.structs[si].file_idx].path : "");
            cbox.is_struct_container = true;
            cbox.is_class_container = true;
            cbox.solo_struct = !has_m;
            cbox.tier = tier;
            cbox.struct_count = (int)idx.structs[si].field_count;
            cbox.func_count = (int)cc.m_nodes.size();
            cbox.total_loc = (int)idx.structs[si].size_bytes;
            cbox.rel_loc = std::sqrt((float)idx.structs[si].size_bytes / (float)std::max(1u, max_struct_bytes));
            cbox.x0 = x0; cbox.y0 = y0; cbox.x1 = x0 + cc.box_w; cbox.y1 = y0 + cc.box_h;
            cls_to_container[si] = (int)st.containers.size();
            st.containers.push_back(cbox);

            GraphNode sn;
            sn.is_struct = true;
            sn.role = NodeRole::Struct;
            sn.row_idx = si;
            sn.group_id = si;
            sn.w = cc.sw; sn.h = cc.sh;
            sn.struct_field_cols = cc.scols;
            sn.struct_display_rows = cc.srows;
            sn.x = x0 + cc.box_w * 0.5f;
            sn.y = has_m ? (y0 + PAD + CLS_HDR_H + cc.sh * 0.5f) : (y0 + cc.box_h * 0.5f);
            st.struct_to_node[si] = (int)st.nodes.size();
            st.nodes.push_back(sn);

            if (has_m) {
                float mx0 = x0 + (cc.box_w - cc.mw) * 0.5f;
                float my0 = y0 + PAD + CLS_HDR_H + cc.sh + CLS_SEC_GAP;
                for (GraphNode gn : cc.m_nodes) {
                    gn.x += mx0; gn.y += my0;
                    st.func_to_node[gn.row_idx] = (int)st.nodes.size();
                    st.nodes.push_back(gn);
                }
            }
        };

        for (int l = 0; l < MAX_CL; l++) {
            if (ccols[l].empty()) continue;
            float tot_h = 0.0f;
            for (uint32_t si : ccols[l]) tot_h += ccards[si].box_h + CROW_GAP_Y;
            int subc = 1;
            if (ccols[l].size() >= 5 && tot_h > 1800.0f) {
                subc = std::max(2, std::min(10, (int)std::ceil(std::sqrt((double)tot_h / 2200.0))));
                subc = std::min(subc, (int)ccols[l].size());
            }
            std::vector<float> sub_y(subc, flow_y0), sub_w(subc, 0.0f);
            std::vector<std::vector<uint32_t>> sub_items(subc);
            for (uint32_t si : ccols[l]) {
                int best = 0;
                for (int c = 1; c < subc; c++) if (sub_y[c] < sub_y[best]) best = c;
                sub_items[best].push_back(si);
                sub_y[best] += ccards[si].box_h + CROW_GAP_Y;
                sub_w[best] = std::max(sub_w[best], ccards[si].box_w);
            }
            float col_start_x = cur_x, sx = cur_x;
            for (int c = 0; c < subc; c++) {
                float cy = flow_y0;
                for (uint32_t si : sub_items[c]) {
                    emit_class_card(si, sx + (sub_w[c] - ccards[si].box_w) * 0.5f, cy, l);
                    cy += ccards[si].box_h + CROW_GAP_Y;
                    flow_y1 = std::max(flow_y1, cy - CROW_GAP_Y);
                }
                sx += sub_w[c] + (c + 1 < subc ? 96.0f : 0.0f);
            }
            if (sx < col_start_x + 560.0f) sx = col_start_x + 560.0f;
            TierBand tb;
            tb.tier = l;
            tb.label = cl_labels[l];
            tb.x0 = col_start_x - 24.0f; tb.x1 = sx + 24.0f;
            tb.y0 = flow_y0 - 240.0f; tb.y1 = flow_y1 + 24.0f;
            tb.is_column = true;
            st.tier_bands.push_back(tb);
            cur_x = sx + CCOL_GAP_X;
        }
        for (auto &tb : st.tier_bands) if (tb.is_column) tb.y1 = flow_y1 + 24.0f;

        /* Inter-class dependency edges sorted by weight desc */
        for (const auto &kv : cflow_map) {
            int ca = cls_to_container[kv.first.first];
            int cb = cls_to_container[kv.first.second];
            if (ca < 0 || cb < 0 || ca == cb) continue;
            FileAggEdge fe;
            fe.from_container = ca; fe.to_container = cb;
            fe.call_count = kv.second.calls; fe.read_count = kv.second.reads;
            fe.mutate_count = kv.second.muts; fe.total_weight = kv.second.weight;
            fe.is_backedge = (st.containers[ca].tier > st.containers[cb].tier);
            st.file_agg_edges.push_back(fe);
        }
        std::sort(st.file_agg_edges.begin(), st.file_agg_edges.end(),
                  [](const FileAggEdge &a, const FileAggEdge &b) { return a.total_weight > b.total_weight; });

        /* Bottom shelves: Data-only POD structs & Free/Utility functions */
        float flow_h = std::max(1.0f, flow_y1 - flow_y0);
        float shelf_sep = std::max(340.0f, std::min(1600.0f, flow_h * 0.045f));
        float shelf_hdr = std::max(110.0f, std::min(550.0f, flow_h * 0.018f));
        float shelf_gap = 72.0f;
        float shelf_y = (flow_y1 > flow_y0) ? (flow_y1 + shelf_sep) : 100.0f;
        float shelf_max_w = std::max(2600.0f, cur_x - CCOL_GAP_X - 80.0f);

        if (!data_classes.empty()) {
            std::sort(data_classes.begin(), data_classes.end(), [&](uint32_t a, uint32_t b) {
                return idx.structs[a].size_bytes > idx.structs[b].size_bytes;
            });
            float ax = 80.0f, ay = shelf_y, row_h = 0.0f, ay1 = shelf_y;
            for (uint32_t si : data_classes) {
                if (ax > 80.0f && ax + ccards[si].box_w > 80.0f + shelf_max_w) {
                    ax = 80.0f; ay += row_h + shelf_gap; row_h = 0.0f;
                }
                emit_class_card(si, ax, ay, MAX_CL);
                ax += ccards[si].box_w + shelf_gap;
                row_h = std::max(row_h, ccards[si].box_h);
                ay1 = std::max(ay1, ay + ccards[si].box_h);
            }
            TierBand tb;
            tb.tier = MAX_CL; tb.label = "DATA TYPES / POD STRUCTS";
            tb.x0 = 60.0f; tb.x1 = std::max(80.0f + shelf_max_w, ax);
            tb.y0 = shelf_y - shelf_hdr; tb.y1 = ay1 + 24.0f; tb.is_column = false;
            st.tier_bands.push_back(tb);
            shelf_y = ay1 + shelf_sep;
        }

        if (!free_funcs.empty()) {
            std::map<uint32_t, std::vector<uint32_t>> free_by_file;
            for (uint32_t fi : free_funcs) free_by_file[idx.funcs[fi].file_idx].push_back(fi);
            float fx = 80.0f, fy = shelf_y, row_h = 0.0f, fy1 = shelf_y;
            for (auto &kv : free_by_file) {
                uint32_t fid = kv.first;
                std::vector<GraphNode> fns;
                float fw = 0.0f, fh = 0.0f;
                int max_c = std::max(1, std::min(5, (int)std::ceil(std::sqrt((double)kv.second.size()))));
                pack_fn_grid(kv.second, fid, max_c * FN_W + (max_c - 1) * GAP_X, max_c, fns, fw, fh);
                float bw = PAD * 2 + std::max(fw, 460.0f);
                float bh = PAD * 2 + 34.0f + std::max(fh, 70.0f);
                if (fx > 80.0f && fx + bw > 80.0f + shelf_max_w) {
                    fx = 80.0f; fy += row_h + shelf_gap; row_h = 0.0f;
                }
                int uloc = 0;
                for (uint32_t fi : kv.second) uloc += fn_loc[fi];
                ContainerBox cbox;
                cbox.id = fid;
                cbox.title = (fid < idx.file_count) ? rel_path_of(common_root, idx.files[fid].path) : "Other";
                cbox.func_count = (int)kv.second.size();
                cbox.total_loc = uloc;
                cbox.tier = MAX_CL + 1;
                cbox.x0 = fx; cbox.y0 = fy; cbox.x1 = fx + bw; cbox.y1 = fy + bh;
                st.containers.push_back(cbox);

                float ox = fx + (bw - fw) * 0.5f, oy = fy + PAD + 34.0f;
                for (GraphNode gn : fns) {
                    gn.x += ox; gn.y += oy;
                    st.func_to_node[gn.row_idx] = (int)st.nodes.size();
                    st.nodes.push_back(gn);
                }
                fx += bw + shelf_gap;
                row_h = std::max(row_h, bh);
                fy1 = std::max(fy1, fy + bh);
            }
            TierBand tb;
            tb.tier = MAX_CL + 1; tb.label = "FREE / UTILITY FUNCTIONS";
            tb.x0 = 60.0f; tb.x1 = std::max(80.0f + shelf_max_w, fx);
            tb.y0 = shelf_y - shelf_hdr; tb.y1 = fy1 + 24.0f; tb.is_column = false;
            st.tier_bands.push_back(tb);
        }
    }
    /* ================================================================== */
    /* VIEW MODE B: PRODUCER -> STATE -> CONSUMER DATAFLOW LAYOUT         */
    /* ================================================================== */
    else {
        MC_PROF_SCOPE("layout_mode_structs");
        /* 1. Partition functions into Writers (MUTATE) vs Readers (READ-only) per primary struct */
        std::vector<std::vector<uint32_t>> s_writers(idx.struct_count), s_readers(idx.struct_count);
        std::vector<uint32_t> free_funcs;
        for (uint32_t fi = 0; fi < idx.function_count; fi++) {
            uint32_t si = fn_struct[fi];
            if (si < idx.struct_count) {
                if (fn_mutates_struct[fi]) s_writers[si].push_back(fi);
                else s_readers[si].push_back(fi);
            } else {
                free_funcs.push_back(fi);
            }
        }

        /* 2. Build Struct -> Struct Dataflow Graph:
              - Direct bridge: fn reads Struct A and mutates Struct B => dataflow A -> B
              - Cross-struct call: fn owned by Struct A calls fn owned by Struct B => coupling A -> B */
        struct SFEdgeAcc { int calls = 0, reads = 0, muts = 0, weight = 0; };
        std::map<std::pair<uint32_t, uint32_t>, SFEdgeAcc> sflow_map;
        std::vector<std::set<uint32_t>> fn_r_structs(idx.function_count), fn_w_structs(idx.function_count);
        for (uint32_t e = 0; e < idx.edge_count; e++) {
            const EdgeRow &ed = idx.edges[e];
            if (ed.from_fn >= idx.function_count) continue;
            if (ed.struct_idx < idx.struct_count) {
                if (ed.kind == EDGE_MUTATE || ed.kind == EDGE_INIT || ed.kind == EDGE_DESTROY)
                    fn_w_structs[ed.from_fn].insert(ed.struct_idx);
                else if (ed.kind == EDGE_READ)
                    fn_r_structs[ed.from_fn].insert(ed.struct_idx);
            } else if ((ed.kind == EDGE_CALL || ed.kind == EDGE_INDIRECT) && ed.to_fn < idx.function_count) {
                uint32_t sa = fn_struct[ed.from_fn], sb = fn_struct[ed.to_fn];
                if (sa < idx.struct_count && sb < idx.struct_count && sa != sb) {
                    auto &acc = sflow_map[{sa, sb}];
                    acc.calls++; acc.weight += 1;
                }
            }
        }
        for (uint32_t fi = 0; fi < idx.function_count; fi++) {
            for (uint32_t sa : fn_r_structs[fi]) {
                for (uint32_t sb : fn_w_structs[fi]) {
                    if (sa == sb) continue;
                    auto &acc = sflow_map[{sa, sb}];
                    acc.muts++; acc.reads++; acc.weight += 3;
                }
            }
        }

        /* 3. Build Producer -> State -> Consumer Card Geometry for each Struct */
        struct PSCBlock {
            uint32_t si = 0;
            bool active = false;
            int layer = 0;
            float sw = 0.0f, sh = 0.0f;
            int scols = 1, srows = 0;
            std::vector<GraphNode> w_nodes, r_nodes;
            float ww = 0.0f, wh = 0.0f;
            float rw = 0.0f, rh = 0.0f;
            float box_w = 0.0f, box_h = 0.0f;
            float x0 = 0.0f, y0 = 0.0f;
        };
        std::vector<PSCBlock> blocks(idx.struct_count);
        const float LANE_GAP = 28.0f;
        const float LANE_HDR = 42.0f;

        auto pack_lane = [&](std::vector<uint32_t> &fv, uint32_t si, float target_h,
                             std::vector<GraphNode> &out_nodes, float &out_w, float &out_h) {
            out_nodes.clear(); out_w = 0.0f; out_h = 0.0f;
            if (fv.empty()) return;
            float tot_h = 0.0f;
            for (uint32_t fi : fv) tot_h += fn_card_h(fn_loc[fi]) + GAP_Y;
            int ncols = std::max(1, std::min(3, (int)std::ceil(tot_h / std::max(220.0f, target_h * 1.15f))));
            ncols = std::min(ncols, (int)fv.size());
            pack_fn_grid(fv, si, ncols * FN_W + (ncols - 1) * GAP_X, ncols, out_nodes, out_w, out_h);
        };

        std::vector<int> s_in(idx.struct_count, 0), s_out(idx.struct_count, 0);
        std::vector<std::vector<uint32_t>> s_fwd(idx.struct_count);
        for (const auto &kv : sflow_map) {
            uint32_t a = kv.first.first, b = kv.first.second;
            s_out[a] += kv.second.weight;
            s_in[b]  += kv.second.weight;
            auto rev = sflow_map.find({b, a});
            bool is_fwd = (rev == sflow_map.end()) || (kv.second.weight > rev->second.weight) ||
                          (kv.second.weight == rev->second.weight && a < b);
            if (is_fwd) s_fwd[a].push_back(b);
        }

        std::vector<uint32_t> active_structs, aux_structs;
        for (uint32_t si = 0; si < idx.struct_count; si++) {
            PSCBlock &b = blocks[si];
            b.si = si;
            compute_struct_dims(idx, si, max_struct_bytes, b.sw, b.sh, b.scols, b.srows);
            pack_lane(s_writers[si], si, b.sh, b.w_nodes, b.ww, b.wh);
            pack_lane(s_readers[si], si, b.sh, b.r_nodes, b.rw, b.rh);
            bool has_fns = !b.w_nodes.empty() || !b.r_nodes.empty();
            b.active = has_fns || s_in[si] > 0 || s_out[si] > 0;
            if (!has_fns) {
                b.box_w = std::max(b.sw, 440.0f);
                b.box_h = std::max(b.sh, 150.0f);
            } else {
                float w_span = b.w_nodes.empty() ? 0.0f : (b.ww + LANE_GAP);
                float r_span = b.r_nodes.empty() ? 0.0f : (LANE_GAP + b.rw);
                float lane_max_h = std::max(b.w_nodes.empty() ? 0.0f : (LANE_HDR + b.wh),
                                            b.r_nodes.empty() ? 0.0f : (LANE_HDR + b.rh));
                b.box_w = std::max(440.0f, PAD * 2 + w_span + b.sw + r_span);
                b.box_h = PAD * 2 + std::max(b.sh, lane_max_h);
            }
            if (b.active) active_structs.push_back(si);
            else aux_structs.push_back(si);
        }

        /* 4. Sugiyama L->R Dataflow Layers for Active Structs */
        const int MAX_SLAYERS = 4;
        for (uint32_t si : active_structs) {
            if (s_writers[si].empty() && !s_readers[si].empty()) blocks[si].layer = 0; /* read-only / rodata / config */
            else if (s_in[si] == 0 && s_out[si] > 0) blocks[si].layer = 0;
            else blocks[si].layer = (s_in[si] == 0) ? 0 : 1;
        }
        for (int iter = 0; iter < 6; iter++) {
            bool changed = false;
            for (uint32_t u : active_structs) {
                for (uint32_t v : s_fwd[u]) {
                    if (!blocks[v].active) continue;
                    int want = std::min(MAX_SLAYERS - 1, blocks[u].layer + 1);
                    if (want > blocks[v].layer) { blocks[v].layer = want; changed = true; }
                }
            }
            if (!changed) break;
        }
        /* If cyclic OOP dataflow pushed >70% of structs into one layer, stratify cleanly by net flow ratio */
        int sl_counts[MAX_SLAYERS] = {0};
        for (uint32_t si : active_structs) sl_counts[blocks[si].layer]++;
        int max_sl_cnt = 0;
        for (int l = 0; l < MAX_SLAYERS; l++) max_sl_cnt = std::max(max_sl_cnt, sl_counts[l]);
        if (active_structs.size() >= 12 && max_sl_cnt * 10 > (int)active_structs.size() * 7) {
            std::vector<uint32_t> act = active_structs;
            std::sort(act.begin(), act.end(), [&](uint32_t a, uint32_t b) {
                double fa = (double)(s_out[a] - s_in[a]) / (double)std::max(1, s_out[a] + s_in[a]);
                double fb = (double)(s_out[b] - s_in[b]) / (double)std::max(1, s_out[b] + s_in[b]);
                if (std::fabs(fa - fb) > 1e-4) return fa > fb;
                return idx.structs[a].size_bytes > idx.structs[b].size_bytes;
            });
            for (size_t k = 0; k < act.size(); k++) {
                blocks[act[k]].layer = (int)((k * MAX_SLAYERS) / act.size());
            }
        }
        std::set<int> used_sl;
        for (uint32_t si : active_structs) used_sl.insert(blocks[si].layer);
        std::map<int, int> sl_remap;
        int num_sl = 0;
        for (int l : used_sl) sl_remap[l] = num_sl++;
        for (uint32_t si : active_structs) blocks[si].layer = sl_remap[blocks[si].layer];

        std::vector<std::vector<uint32_t>> scols_v(std::max(1, num_sl));
        for (uint32_t si : active_structs) scols_v[blocks[si].layer].push_back(si);
        std::vector<float> s_order_y(idx.struct_count, 0.0f);
        for (int l = 0; l < num_sl; l++) {
            std::sort(scols_v[l].begin(), scols_v[l].end(), [&](uint32_t a, uint32_t b) {
                int da = (int)(s_writers[a].size() + s_readers[a].size()) + s_in[a] + s_out[a];
                int db = (int)(s_writers[b].size() + s_readers[b].size()) + s_in[b] + s_out[b];
                if (da != db) return da > db;
                return idx.structs[a].size_bytes > idx.structs[b].size_bytes;
            });
            for (size_t k = 0; k < scols_v[l].size(); k++) s_order_y[scols_v[l][k]] = (float)k;
        }
        /* O(E) precomputed barycenter ordering (avoids O(N log N * E) freeze on 2,600+ structs!) */
        for (int pass = 0; pass < 2; pass++) {
            for (int l = 1; l < num_sl; l++) {
                std::vector<double> bsum(idx.struct_count, 0.0), bw(idx.struct_count, 0.0);
                for (const auto &kv : sflow_map) {
                    uint32_t sa = kv.first.first, sb = kv.first.second;
                    if (blocks[sb].layer == l && blocks[sa].layer < l) {
                        bsum[sb] += s_order_y[sa] * kv.second.weight;
                        bw[sb]   += kv.second.weight;
                    }
                }
                std::vector<double> bary(idx.struct_count, 1e9);
                for (uint32_t s : scols_v[l]) if (bw[s] > 0.0) bary[s] = bsum[s] / bw[s];
                std::sort(scols_v[l].begin(), scols_v[l].end(), [&](uint32_t a, uint32_t b) {
                    if (std::fabs(bary[a] - bary[b]) > 1e-3) return bary[a] < bary[b];
                    return idx.structs[a].size_bytes > idx.structs[b].size_bytes;
                });
                for (size_t k = 0; k < scols_v[l].size(); k++) s_order_y[scols_v[l][k]] = (float)k;
            }
        }

        /* 5. Position Active Struct Columns Left-to-Right (with multi-subcolumn wrapping if a column is huge) */
        const float SCOL_GAP_X = 480.0f;
        const float SROW_GAP_Y = 110.0f;
        float cur_x = 80.0f;
        float flow_y0 = 100.0f;
        float flow_y1 = flow_y0;
        static const char *sl_labels[4] = { "SOURCES", "STATE", "TRANSFORM", "SINKS" };
        std::vector<int> struct_to_container(idx.struct_count, -1);

        auto emit_struct_block = [&](uint32_t si, float x0, float y0, int tier) {
            const PSCBlock &b = blocks[si];
            bool has_fns = !b.w_nodes.empty() || !b.r_nodes.empty();
            float w_span = b.w_nodes.empty() ? 0.0f : (b.ww + LANE_GAP);
            float sx0 = has_fns ? (x0 + PAD + w_span) : x0;

            ContainerBox cbox;
            cbox.id = si;
            cbox.title = idx.structs[si].name;
            cbox.subtitle = basename_of(idx.structs[si].file_idx < idx.file_count ? idx.files[idx.structs[si].file_idx].path : "");
            cbox.is_struct_container = true;
            cbox.solo_struct = !has_fns;
            cbox.tier = tier;
            cbox.struct_count = (int)idx.structs[si].field_count;
            cbox.func_count = (int)(b.w_nodes.size() + b.r_nodes.size());
            cbox.writer_count = (int)b.w_nodes.size();
            cbox.reader_count = (int)b.r_nodes.size();
            cbox.struct_x0 = sx0;
            cbox.struct_x1 = sx0 + b.sw;
            cbox.total_loc = (int)idx.structs[si].size_bytes;
            cbox.rel_loc = std::sqrt((float)idx.structs[si].size_bytes / (float)std::max(1u, max_struct_bytes));
            cbox.x0 = x0; cbox.y0 = y0; cbox.x1 = x0 + b.box_w; cbox.y1 = y0 + b.box_h;
            struct_to_container[si] = (int)st.containers.size();
            st.containers.push_back(cbox);

            /* Center STATE struct card */
            GraphNode sn;
            sn.is_struct = true;
            sn.role = NodeRole::Struct;
            sn.row_idx = si;
            sn.group_id = si;
            sn.w = b.sw; sn.h = b.sh;
            sn.struct_field_cols = b.scols;
            sn.struct_display_rows = b.srows;
            sn.x = has_fns ? (sx0 + b.sw * 0.5f) : (x0 + b.box_w * 0.5f);
            sn.y = y0 + b.box_h * 0.5f;
            st.struct_to_node[si] = (int)st.nodes.size();
            st.nodes.push_back(sn);

            /* Left lane: WRITERS (MUTATE) */
            if (!b.w_nodes.empty()) {
                float wx0 = x0 + PAD;
                float wy0 = y0 + PAD + LANE_HDR + std::max(0.0f, (b.box_h - PAD * 2 - LANE_HDR - b.wh) * 0.5f);
                for (GraphNode gn : b.w_nodes) {
                    gn.x += wx0; gn.y += wy0;
                    st.func_to_node[gn.row_idx] = (int)st.nodes.size();
                    st.nodes.push_back(gn);
                }
            }
            /* Right lane: READERS (READ-only) */
            if (!b.r_nodes.empty()) {
                float rx0 = sx0 + b.sw + LANE_GAP;
                float ry0 = y0 + PAD + LANE_HDR + std::max(0.0f, (b.box_h - PAD * 2 - LANE_HDR - b.rh) * 0.5f);
                for (GraphNode gn : b.r_nodes) {
                    gn.x += rx0; gn.y += ry0;
                    st.func_to_node[gn.row_idx] = (int)st.nodes.size();
                    st.nodes.push_back(gn);
                }
            }
        };

        for (int l = 0; l < num_sl; l++) {
            if (scols_v[l].empty()) continue;
            /* Balance tall columns into 2..10 subcolumns so Fit View stays landscape even at 2,600+ structs */
            float tot_h = 0.0f;
            for (uint32_t si : scols_v[l]) tot_h += blocks[si].box_h + SROW_GAP_Y;
            int subc = 1;
            if (scols_v[l].size() >= 5 && tot_h > 1800.0f) {
                subc = std::max(2, std::min(10, (int)std::ceil(std::sqrt((double)tot_h / 2200.0))));
                subc = std::min(subc, (int)scols_v[l].size());
            }
            std::vector<float> sub_y(subc, flow_y0), sub_w(subc, 0.0f);
            std::vector<std::vector<uint32_t>> sub_items(subc);
            for (uint32_t si : scols_v[l]) {
                int best = 0;
                for (int c = 1; c < subc; c++) if (sub_y[c] < sub_y[best]) best = c;
                sub_items[best].push_back(si);
                sub_y[best] += blocks[si].box_h + SROW_GAP_Y;
                sub_w[best] = std::max(sub_w[best], blocks[si].box_w);
            }
            float col_start_x = cur_x;
            float sx = cur_x;
            for (int c = 0; c < subc; c++) {
                float cy = flow_y0;
                for (uint32_t si : sub_items[c]) {
                    emit_struct_block(si, sx + (sub_w[c] - blocks[si].box_w) * 0.5f, cy, l);
                    cy += blocks[si].box_h + SROW_GAP_Y;
                    flow_y1 = std::max(flow_y1, cy - SROW_GAP_Y);
                }
                sx += sub_w[c] + (c + 1 < subc ? 96.0f : 0.0f);
            }
            /* Enforce minimum column width so column headers never truncate to 2 letters */
            float min_col_end = col_start_x + 560.0f;
            if (sx < min_col_end) sx = min_col_end;
            const char *lbl = (num_sl == 1) ? "DATAFLOW STATE"
                            : (l == 0) ? sl_labels[0]
                            : (l == num_sl - 1) ? sl_labels[3]
                            : (l == 1 ? sl_labels[1] : sl_labels[2]);
            TierBand tb;
            tb.tier = l;
            tb.label = lbl;
            tb.x0 = col_start_x - 24.0f;
            tb.x1 = sx + 24.0f;
            tb.y0 = flow_y0 - 240.0f;
            tb.y1 = flow_y1 + 24.0f;
            tb.is_column = true;
            st.tier_bands.push_back(tb);
            cur_x = sx + SCOL_GAP_X;
        }
        /* Equalize column vertical band bottoms */
        for (auto &tb : st.tier_bands) if (tb.is_column) tb.y1 = flow_y1 + 24.0f;

        /* 6. Emit Struct -> Struct Dataflow Edges into st.file_agg_edges (sorted by weight desc for fast idle cap) */
        for (const auto &kv : sflow_map) {
            int ca = struct_to_container[kv.first.first];
            int cb = struct_to_container[kv.first.second];
            if (ca < 0 || cb < 0 || ca == cb) continue;
            FileAggEdge fe;
            fe.from_container = ca;
            fe.to_container = cb;
            fe.call_count = kv.second.calls;
            fe.read_count = kv.second.reads;
            fe.mutate_count = kv.second.muts;
            fe.total_weight = kv.second.weight;
            fe.is_backedge = (st.containers[ca].tier > st.containers[cb].tier);
            st.file_agg_edges.push_back(fe);
        }
        std::sort(st.file_agg_edges.begin(), st.file_agg_edges.end(),
                  [](const FileAggEdge &a, const FileAggEdge &b) { return a.total_weight > b.total_weight; });

        /* 7. Auxiliary / Standalone Structs (0 accessing functions) in a compact band below */
        float flow_h = std::max(1.0f, flow_y1 - flow_y0);
        float shelf_sep = std::max(340.0f, std::min(1600.0f, flow_h * 0.045f));
        float shelf_hdr = std::max(110.0f, std::min(550.0f, flow_h * 0.018f));
        float shelf_card_gap = 72.0f;
        float shelf_y = (flow_y1 > flow_y0) ? (flow_y1 + shelf_sep) : 100.0f;
        float shelf_max_w = std::max(2600.0f, cur_x - SCOL_GAP_X - 80.0f);
        if (!aux_structs.empty()) {
            std::sort(aux_structs.begin(), aux_structs.end(), [&](uint32_t a, uint32_t b) {
                return idx.structs[a].size_bytes > idx.structs[b].size_bytes;
            });
            float ax = 80.0f, ay = shelf_y, row_h = 0.0f, ay1 = shelf_y;
            for (uint32_t si : aux_structs) {
                if (ax > 80.0f && ax + blocks[si].box_w > 80.0f + shelf_max_w) {
                    ax = 80.0f; ay += row_h + shelf_card_gap; row_h = 0.0f;
                }
                emit_struct_block(si, ax, ay, num_sl);
                ax += blocks[si].box_w + shelf_card_gap;
                row_h = std::max(row_h, blocks[si].box_h);
                ay1 = std::max(ay1, ay + blocks[si].box_h);
            }
            TierBand tb;
            tb.tier = num_sl;
            tb.label = "AUXILIARY / DATA-ONLY STRUCTS";
            tb.x0 = 60.0f; tb.x1 = std::max(80.0f + shelf_max_w, ax);
            tb.y0 = shelf_y - shelf_hdr; tb.y1 = ay1 + 24.0f;
            tb.is_column = false;
            st.tier_bands.push_back(tb);
            shelf_y = ay1 + shelf_sep;
        }

        /* 8. Stateless / Utility Functions (no struct access), grouped by file */
        if (!free_funcs.empty()) {
            std::map<uint32_t, std::vector<uint32_t>> free_by_file;
            for (uint32_t fi : free_funcs) free_by_file[idx.funcs[fi].file_idx].push_back(fi);
            float fx = 80.0f, fy = shelf_y, row_h = 0.0f, fy1 = shelf_y;
            for (auto &kv : free_by_file) {
                uint32_t fid = kv.first;
                std::vector<GraphNode> fns;
                float fw = 0.0f, fh = 0.0f;
                int max_c = std::max(1, std::min(5, (int)std::ceil(std::sqrt((double)kv.second.size()))));
                pack_fn_grid(kv.second, fid, max_c * FN_W + (max_c - 1) * GAP_X, max_c, fns, fw, fh);
                float bw = PAD * 2 + std::max(fw, 460.0f);
                float bh = PAD * 2 + 34.0f + std::max(fh, 70.0f);
                if (fx > 80.0f && fx + bw > 80.0f + shelf_max_w) {
                    fx = 80.0f; fy += row_h + shelf_card_gap; row_h = 0.0f;
                }
                int uloc = 0;
                for (uint32_t fi : kv.second) uloc += fn_loc[fi];
                ContainerBox cbox;
                cbox.id = fid;
                cbox.title = (fid < idx.file_count) ? rel_path_of(common_root, idx.files[fid].path) : "Other";
                cbox.func_count = (int)kv.second.size();
                cbox.total_loc = uloc;
                cbox.tier = num_sl + 1;
                cbox.x0 = fx; cbox.y0 = fy; cbox.x1 = fx + bw; cbox.y1 = fy + bh;
                st.containers.push_back(cbox);

                float ox = fx + (bw - fw) * 0.5f;
                float oy = fy + PAD + 34.0f;
                for (GraphNode gn : fns) {
                    gn.x += ox; gn.y += oy;
                    st.func_to_node[gn.row_idx] = (int)st.nodes.size();
                    st.nodes.push_back(gn);
                }
                fx += bw + shelf_card_gap;
                row_h = std::max(row_h, bh);
                fy1 = std::max(fy1, fy + bh);
            }
            TierBand tb;
            tb.tier = num_sl + 1;
            tb.label = "STATELESS / UTILITY FUNCTIONS";
            tb.x0 = 60.0f; tb.x1 = std::max(80.0f + shelf_max_w, fx);
            tb.y0 = shelf_y - shelf_hdr; tb.y1 = fy1 + 24.0f;
            tb.is_column = false;
            st.tier_bands.push_back(tb);
        }
    }



    /* Deduplicate and aggregate edges per (from_node, to_node) pair — flat open-addressed hash table (zero node allocs!) */
    {
    MC_PROF_SCOPE("layout_agg_edges");
    FlatU64Map agg_map;
    agg_map.init(idx.edge_count / 2 + 64);
    struct SmallFields {
        const char *names[3] = { nullptr, nullptr, nullptr };
        uint16_t count = 0;
        void add(const char *s) {
            if (!s || !s[0]) return;
            for (int k = 0; k < 3 && names[k]; k++) {
                if (names[k] == s || strcmp(names[k], s) == 0) return;
            }
            if (count < 3) names[count] = s;
            count++;
        }
    };
    std::vector<SmallFields> agg_fields;
    agg_fields.reserve(idx.edge_count / 2 + 64);
    st.agg_edges.reserve(idx.edge_count / 2 + 64);
    st.node_adj_edges.assign(st.nodes.size(), {});

    for (uint32_t e = 0; e < idx.edge_count; e++) {
        int a = -1, b = -1;
        if (!viewer_edge_endpoints(st, idx.edges[e], a, b)) continue;

        uint64_t key = ((uint64_t)(uint32_t)a << 32) | (uint64_t)(uint32_t)b;
        bool inserted = false;
        int idx_agg = agg_map.find_or_insert(key, (int)st.agg_edges.size(), inserted);
        if (inserted) {
            uint32_t fa = st.nodes[a].is_struct ? idx.structs[st.nodes[a].row_idx].file_idx : idx.funcs[st.nodes[a].row_idx].file_idx;
            uint32_t fb = st.nodes[b].is_struct ? idx.structs[st.nodes[b].row_idx].file_idx : idx.funcs[st.nodes[b].row_idx].file_idx;
            AggEdge ae;
            ae.from_node = a;
            ae.to_node = b;
            ae.kind = idx.edges[e].kind;
            ae.first_edge_idx = e;
            ae.count = 1;
            ae.cross_file = (fa != fb);
            ae.is_backedge = (st.view_mode == ViewMode::Codepath) &&
                             (st.nodes[a].codepath_depth >= st.nodes[b].codepath_depth);
            st.agg_edges.push_back(std::move(ae));
            agg_fields.emplace_back();
            st.node_adj_edges[a].push_back(idx_agg);
            st.node_adj_edges[b].push_back(idx_agg);
            st.nodes[a].degree++;
            st.nodes[b].degree++;
        } else {
            AggEdge &ae = st.agg_edges[idx_agg];
            ae.count++;
            if (edge_kind_priority(idx.edges[e].kind) > edge_kind_priority(ae.kind)) {
                ae.kind = idx.edges[e].kind;
                ae.first_edge_idx = e;
            }
        }
        if (idx.edges[e].field_idx != INDEX_INVALID_IDX && idx.edges[e].field_idx < idx.field_count) {
            agg_fields[idx_agg].add(idx.fields[idx.edges[e].field_idx].name);
        }
    }
    char lbuf[160];
    for (size_t i = 0; i < st.agg_edges.size(); i++) {
        AggEdge &ae = st.agg_edges[i];
        const char *ek = edge_kind_name(ae.kind);
        const SmallFields &sf = agg_fields[i];
        if (sf.count > 2 && sf.names[1]) {
            snprintf(lbuf, sizeof(lbuf), "%s .%s, .%s, .+%u", ek, sf.names[0], sf.names[1], (unsigned)(sf.count - 2));
            ae.label.assign(lbuf);
        } else if (sf.count == 2 && sf.names[1]) {
            snprintf(lbuf, sizeof(lbuf), "%s .%s, .%s", ek, sf.names[0], sf.names[1]);
            ae.label.assign(lbuf);
        } else if (sf.count == 1) {
            snprintf(lbuf, sizeof(lbuf), "%s .%s", ek, sf.names[0]);
            ae.label.assign(lbuf);
        } else if (ae.count > 1) {
            snprintf(lbuf, sizeof(lbuf), "%s x%d", ek, ae.count);
            ae.label.assign(lbuf);
        } else {
            ae.label.assign(ek);
        }
    }
    }

    /* Start with nothing selected on launch; restore selection by SID across view switches */
    st.selected_node = -1;
    st.focused_node = -1;
    st.selected_edge = -1;
    st.breadcrumbs.clear();
    if (!st.selected_sid.empty()) {
        for (size_t i = 0; i < st.nodes.size(); i++) {
            const GraphNode &n = st.nodes[i];
            const char *sid = n.is_struct ? idx.structs[n.row_idx].sid : idx.funcs[n.row_idx].sid;
            if (st.selected_sid == sid) {
                viewer_select_node(st, (int)i, false);
                break;
            }
        }
    }

    /* Flag unused structs (0 incident edges & not referenced as a field type) + single-use static structs.
       O(F + S) hash set of field type identifiers (replaces O(S * F) strstr scan: 275ms -> ~3ms). */
    {
    MC_PROF_SCOPE("layout_unused_structs");
    std::unordered_set<std::string_view> field_type_idents;
    field_type_idents.reserve(idx.field_count + 64);
    for (uint32_t fi = 0; fi < idx.field_count; fi++) {
        const char *p = idx.fields[fi].type_spelling;
        while (*p) {
            if (isalpha((unsigned char)*p) || *p == '_') {
                const char *s = p;
                while (isalnum((unsigned char)*p) || *p == '_') p++;
                field_type_idents.emplace(s, (size_t)(p - s));
            } else {
                p++;
            }
        }
    }
    for (size_t i = 0; i < st.nodes.size(); i++) {
        GraphNode &n = st.nodes[i];
        if (!n.is_struct) continue;
        const StructRow &sr = idx.structs[n.row_idx];
        bool in_header = (sr.file_idx < idx.file_count && idx.files[sr.file_idx].is_header != 0);

        int distinct_funcs = 0;
        bool any_public = false;
        for (int ei : st.node_adj_edges[i]) {
            const AggEdge &ae = st.agg_edges[ei];
            int other = (ae.from_node == (int)i) ? ae.to_node : ae.from_node;
            if (!st.nodes[other].is_struct) {
                distinct_funcs++;
                if (st.nodes[other].role != NodeRole::StaticFunc) any_public = true;
            }
        }
        bool used_as_field = (distinct_funcs == 0 && sr.name[0] &&
                              field_type_idents.count(std::string_view(sr.name)) > 0);
        if (distinct_funcs == 0 && !used_as_field) {
            n.is_unused = true;
        } else if (!in_header && distinct_funcs <= 1 && !any_public) {
            n.is_single_static_struct = true;
        }
    }
    }

    { MC_PROF_SCOPE("layout_boundaries"); viewer_analyze_boundaries(st); }
    { MC_PROF_SCOPE("layout_targets");    viewer_discover_targets(st); }
    { MC_PROF_SCOPE("layout_git_diff");   viewer_refresh_git_diff(st); }

    if (vm_slot >= 1 && vm_slot <= 4) {
        std::lock_guard<std::mutex> lk(s_layout_cache_mu);
        save_layout_snapshot(st, s_layout_cache[vm_slot]);
    }
}

void viewer_start_prewarm(const ViewerState &st) {
    viewer_stop_prewarm();
    if (st.idx.file_count == 0) return;

    /* Snapshot read-only inputs for background worker (idx pointer stays valid until viewer_stop_prewarm!) */
    CodebaseIndex idx_copy = st.idx;
    std::string index_path = st.index_path;
    std::string project_dir = st.project_dir;
    auto file_includes = st.file_includes;
    ViewMode cur_mode = st.view_mode;

    s_prewarm_thread = std::thread([idx_copy, index_path, project_dir, file_includes, cur_mode]() {
        mc_prof_thread_name("Prewarm");
        MC_PROF_SCOPE("prewarm_total");
        const ViewMode order[3] = { ViewMode::StructPrimacy, ViewMode::Classes, ViewMode::FileTU };
        for (ViewMode vm : order) {
            if (s_prewarm_cancel.load()) break;
            if (vm == cur_mode) continue;
            {
                std::lock_guard<std::mutex> lk(s_layout_cache_mu);
                const auto &sn = s_layout_cache[(int)vm];
                if (sn.valid && sn.index_path == index_path && sn.gen_ts == idx_copy.generated_at)
                    continue;
            }
            ViewerState tmp;
            tmp.idx = idx_copy;
            tmp.index_path = index_path;
            tmp.project_dir = project_dir;
            tmp.file_includes = file_includes;
            tmp.view_mode = vm;
            viewer_build_layout(tmp);
        }
    });
}

static bool is_io_sink_name(const char *name) {
    if (!name || !name[0]) return false;
    static const char *sinks[] = {
        "fopen", "fread", "fwrite", "fclose", "fdopen", "open", "read", "write",
        "send", "recv", "sendto", "recvfrom", "socket", "connect", "accept",
        "pipe", "popen", "system", "mkstemp", "shm_open", "mmap",
        "marshal_handle_read_file", "marshal_handle_write_to_file", nullptr
    };
    for (int i = 0; sinks[i]; i++)
        if (!strcmp(name, sinks[i])) return true;
    return false;
}

static bool is_thread_spawn_name(const char *name) {
    if (!name || !name[0]) return false;
    static const char *spawns[] = {
        "pthread_create", "thrd_create", "CreateThread", "SDL_CreateThread", "_beginthreadex", nullptr
    };
    for (int i = 0; spawns[i]; i++)
        if (!strcmp(name, spawns[i])) return true;
    return false;
}

static bool is_lock_or_sync_name(const char *name) {
    if (!name || !name[0]) return false;
    return strstr(name, "mutex") != nullptr || strstr(name, "lock_guard") != nullptr ||
           strstr(name, "unique_lock") != nullptr || strstr(name, "scoped_lock") != nullptr ||
           strstr(name, "rwlock") != nullptr || strstr(name, "spin_lock") != nullptr ||
           strstr(name, "LockMutex") != nullptr || strstr(name, "atomic_") != nullptr;
}

void viewer_analyze_boundaries(ViewerState &st) {
    for (auto &n : st.nodes) {
        n.is_io_gateway = false;
        n.thread_mask = 0;
        n.mt_hazard = false;
        n.mt_threads.clear();
    }
    std::vector<std::string> thread_names(32);
    thread_names[0] = "main";
    uint32_t next_thread_bit = 1u;

    std::vector<bool> fn_has_lock(st.nodes.size(), false);
    std::vector<std::vector<uint32_t>> spawn_lines(st.nodes.size());

    for (size_t i = 0; i < st.nodes.size(); i++) {
        if (st.nodes[i].role == NodeRole::EntryPoint) st.nodes[i].thread_mask |= 1u;
    }
    for (uint32_t e = 0; e < st.idx.edge_count; e++) {
        const EdgeRow &ed = st.idx.edges[e];
        if (ed.kind != EDGE_CALL && ed.kind != EDGE_INDIRECT && ed.kind != EDGE_CALLBACK) continue;
        if (ed.from_fn >= st.func_to_node.size()) continue;
        int fn_node = st.func_to_node[ed.from_fn];
        if (fn_node < 0) continue;
        if (is_io_sink_name(ed.target_name))
            st.nodes[fn_node].is_io_gateway = true;
        if (is_lock_or_sync_name(ed.target_name))
            fn_has_lock[fn_node] = true;
        if (ed.kind == EDGE_CALL && is_thread_spawn_name(ed.target_name))
            spawn_lines[fn_node].push_back(ed.line);
    }

    /* Assign distinct thread bits ONLY to actual thread entry callbacks passed
       at the pthread_create / thread-spawn callsite (within 2 lines of the spawn
       call), so unrelated callbacks like decl_visitor in main() are never mistaken
       for threads! */
    for (uint32_t e = 0; e < st.idx.edge_count; e++) {
        const EdgeRow &ed = st.idx.edges[e];
        if (ed.kind != EDGE_CALLBACK && ed.kind != EDGE_INDIRECT) continue;
        if (ed.from_fn >= st.func_to_node.size() || ed.to_fn >= st.func_to_node.size()) continue;
        int from_n = st.func_to_node[ed.from_fn];
        int to_n = st.func_to_node[ed.to_fn];
        if (from_n < 0 || to_n < 0 || spawn_lines[from_n].empty()) continue;
        bool near_spawn = false;
        for (uint32_t sl : spawn_lines[from_n]) {
            uint32_t diff = (ed.line >= sl) ? (ed.line - sl) : (sl - ed.line);
            if (diff <= 2u) { near_spawn = true; break; }
        }
        if (near_spawn && next_thread_bit < 31u && (st.nodes[to_n].thread_mask & ~1u) == 0) {
            st.nodes[to_n].thread_mask |= (1u << next_thread_bit);
            thread_names[next_thread_bit] = viewer_node_name(st, to_n);
            next_thread_bit++;
        }
    }

    /* Propagate thread bits ONLY when at least one worker thread spawn exists (skips 16x121k scan otherwise!) */
    if (next_thread_bit > 1u) {
        std::vector<int> call_edges;
        call_edges.reserve(st.agg_edges.size() / 3 + 16);
        for (size_t ei = 0; ei < st.agg_edges.size(); ei++) {
            const auto &ae = st.agg_edges[ei];
            if (ae.kind == EDGE_CALL || ae.kind == EDGE_CALLBACK || ae.kind == EDGE_INDIRECT)
                call_edges.push_back((int)ei);
        }
        bool changed = true;
        for (int iter = 0; iter < 16 && changed; iter++) {
            changed = false;
            for (int ei : call_edges) {
                const auto &ae = st.agg_edges[ei];
                if (st.nodes[ae.from_node].is_sync_channel || st.nodes[ae.to_node].is_sync_channel) continue;
                if (!spawn_lines[ae.from_node].empty() && (st.nodes[ae.to_node].thread_mask & ~1u) != 0) continue;
                uint32_t src_mask = st.nodes[ae.from_node].thread_mask;
                if ((st.nodes[ae.to_node].thread_mask | src_mask) != st.nodes[ae.to_node].thread_mask) {
                    st.nodes[ae.to_node].thread_mask |= src_mask;
                    changed = true;
                }
            }
        }

        /* Flag a struct ONLY if it has unlocked mutation from a worker thread (bit >= 1) */
        std::vector<uint32_t> unlocked_worker_mut(st.nodes.size(), 0);
        std::vector<uint32_t> unlocked_access_mask(st.nodes.size(), 0);
        for (const auto &ae : st.agg_edges) {
            if (!st.nodes[ae.to_node].is_struct || st.nodes[ae.to_node].is_sync_channel) continue;
            uint32_t fm = st.nodes[ae.from_node].thread_mask;
            if (fm == 0) continue;
            if (!fn_has_lock[ae.from_node]) {
                unlocked_access_mask[ae.to_node] |= fm;
                if (ae.kind == EDGE_MUTATE && (fm & ~1u) != 0) {
                    unlocked_worker_mut[ae.to_node] |= fm;
                }
            }
        }
        for (size_t i = 0; i < st.nodes.size(); i++) {
            if (!st.nodes[i].is_struct || unlocked_worker_mut[i] == 0) continue;
            uint32_t m = unlocked_access_mask[i];
            if (m && (m & (m - 1u)) != 0) {
                st.nodes[i].mt_hazard = true;
                for (uint32_t b = 0; b < 32; b++) {
                    if ((m & (1u << b)) && !thread_names[b].empty()) {
                        st.nodes[i].mt_threads.push_back(thread_names[b]);
                    }
                }
            }
        }
    }

    /* Populate per-container node_indices for O(visible) detail frustum culling & hit-testing */
    if (st.containers.empty()) {
        st.orphan_nodes.reserve(st.nodes.size());
        for (size_t i = 0; i < st.nodes.size(); i++) st.orphan_nodes.push_back((int)i);
    } else {
        std::unordered_map<uint64_t, int> struct_c, file_c;
        struct_c.reserve(st.containers.size());
        file_c.reserve(st.containers.size());
        for (size_t ci = 0; ci < st.containers.size(); ci++) {
            const auto &c = st.containers[ci];
            if (c.is_struct_container) struct_c[c.id] = (int)ci;
            else file_c[c.id] = (int)ci;
        }
        for (size_t i = 0; i < st.nodes.size(); i++) {
            const GraphNode &n = st.nodes[i];
            int ci = -1;
            if (st.view_mode == ViewMode::StructPrimacy || st.view_mode == ViewMode::Classes) {
                auto it = struct_c.find(n.group_id);
                if (it != struct_c.end()) {
                    const auto &c = st.containers[it->second];
                    if (n.x >= c.x0 - 2.0f && n.x <= c.x1 + 2.0f && n.y >= c.y0 - 2.0f && n.y <= c.y1 + 2.0f)
                        ci = it->second;
                }
                if (ci < 0) {
                    auto it2 = file_c.find(n.group_id);
                    if (it2 != file_c.end()) ci = it2->second;
                }
            } else {
                auto it = file_c.find(n.group_id);
                if (it != file_c.end()) ci = it->second;
            }
            if (ci >= 0) st.containers[ci].node_indices.push_back((int)i);
            else st.orphan_nodes.push_back((int)i);
        }
    }

    /* Precompute cached inspector summary once (zero per-frame 27k-node scan or struct sort!) */
    std::vector<int> all_structs;
    all_structs.reserve(st.idx.struct_count);
    for (size_t i = 0; i < st.nodes.size(); i++) {
        if (st.nodes[i].is_unused) st.cached_unused_count++;
        if (st.nodes[i].role == NodeRole::EntryPoint) st.cached_entry_points.push_back((int)i);
        if (st.nodes[i].is_struct) all_structs.push_back((int)i);
    }
    size_t top_k = std::min<size_t>(all_structs.size(), 16);
    if (top_k > 0) {
        std::partial_sort(all_structs.begin(), all_structs.begin() + (ptrdiff_t)top_k, all_structs.end(),
                          [&](int a, int b) {
                              return st.idx.structs[st.nodes[a].row_idx].size_bytes >
                                     st.idx.structs[st.nodes[b].row_idx].size_bytes;
                          });
        st.cached_top_structs.assign(all_structs.begin(), all_structs.begin() + (ptrdiff_t)top_k);
    }
}

void viewer_select_shortest_path(ViewerState &st, int from_node, int to_node) {
    st.highlight_path.clear();
    if (from_node < 0 || to_node < 0 || from_node >= (int)st.nodes.size() || to_node >= (int)st.nodes.size()) return;
    if (from_node == to_node) { st.highlight_path.push_back(from_node); return; }
    std::vector<int> prev(st.nodes.size(), -1);
    std::vector<int> q;
    q.push_back(from_node);
    prev[from_node] = from_node;
    for (size_t head = 0; head < q.size(); head++) {
        int u = q[head];
        if (u == to_node) break;
        for (int ei : st.node_adj_edges[u]) {
            const AggEdge &ae = st.agg_edges[ei];
            int v = (ae.from_node == u) ? ae.to_node : ae.from_node;
            if (prev[v] == -1) { prev[v] = u; q.push_back(v); }
        }
    }
    if (prev[to_node] == -1) return;
    for (int cur = to_node; cur != from_node; cur = prev[cur]) st.highlight_path.push_back(cur);
    st.highlight_path.push_back(from_node);
    std::reverse(st.highlight_path.begin(), st.highlight_path.end());
}

void viewer_fit_view(ViewerState &st, float canvas_w, float canvas_h) {
    if (st.nodes.empty() || canvas_w <= 10.0f || canvas_h <= 10.0f) return;
    float min_x = 1e30f, min_y = 1e30f, max_x = -1e30f, max_y = -1e30f;
    for (const auto &c : st.containers) {
        min_x = std::min(min_x, c.x0); min_y = std::min(min_y, c.y0);
        max_x = std::max(max_x, c.x1); max_y = std::max(max_y, c.y1);
    }
    for (const auto &n : st.nodes) {
        min_x = std::min(min_x, n.x - n.w * 0.5f); min_y = std::min(min_y, n.y - n.h * 0.5f);
        max_x = std::max(max_x, n.x + n.w * 0.5f); max_y = std::max(max_y, n.y + n.h * 0.5f);
    }
    float gw = std::max(1.0f, max_x - min_x);
    float gh = std::max(1.0f, max_y - min_y);
    float pad = 48.0f;
    float z = std::min((canvas_w - pad * 2) / gw, (canvas_h - pad * 2) / gh);
    z = std::max(0.015f, std::min(1.4f, z));
    st.cam.zoom = st.cam.target_zoom = z;
    st.cam.easing = false;
    st.cam.pan_x = canvas_w * 0.5f - (min_x + max_x) * 0.5f * z;
    st.cam.pan_y = canvas_h * 0.5f - (min_y + max_y) * 0.5f * z;
}

void viewer_rebuild_prompt(ViewerState &st) {
    if (st.annotations.empty()) {
        st.packed_prompt.clear();
        st.prompt_tokens = 0;
        return;
    }
    std::vector<char> buf(131072, '\0');
    long n = core_pack_prompt(&st.idx, st.annotations.data(), (int)st.annotations.size(),
                              buf.data(), buf.size());
    if (n > 0) {
        st.packed_prompt.assign(buf.data(), (size_t)n);
        st.prompt_tokens = core_estimate_tokens(st.packed_prompt.c_str());
    } else {
        st.packed_prompt.clear();
        st.prompt_tokens = 0;
    }
}
