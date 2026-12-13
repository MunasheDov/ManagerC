#include "viewer_state.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

static std::string basename_of(const char *path) {
    if (!path) return "";
    const char *s = strrchr(path, '/');
    return s ? std::string(s + 1) : std::string(path);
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
    if (!strcmp(fr.name, "main")) return NodeRole::EntryPoint;
    if (!fr.is_static) return NodeRole::PublicFunc;
    return NodeRole::StaticFunc;
}

const char *viewer_node_name(const ViewerState &st, int node_idx) {
    if (node_idx < 0 || node_idx >= (int)st.nodes.size()) return "";
    const GraphNode &n = st.nodes[node_idx];
    return n.is_struct ? st.idx.structs[n.row_idx].name : st.idx.funcs[n.row_idx].name;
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

void viewer_select_node(ViewerState &st, int node_idx, bool pan_to) {
    if (node_idx < 0 || node_idx >= (int)st.nodes.size()) return;
    st.selected_node = node_idx;
    st.focused_node = node_idx;
    st.selected_edge = -1;
    st.note_field_idx = INDEX_INVALID_IDX;
    const GraphNode &n = st.nodes[node_idx];
    st.selected_sid = n.is_struct ? st.idx.structs[n.row_idx].sid : st.idx.funcs[n.row_idx].sid;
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
    }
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
    FILE *f = fopen(path, "r");
    if (!f) return out;
    char line[512];
    int nlines = 0;
    while (fgets(line, sizeof(line), f) && nlines < 160) {
        nlines++;
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, "#include", 8) == 0) {
            p += 8;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '"' || *p == '<') {
                char close = (*p == '"') ? '"' : '>';
                char *end = strchr(p + 1, close);
                if (end) {
                    std::string inc(p, (size_t)(end - p + 1));
                    out.push_back(inc);
                }
            }
        }
    }
    fclose(f);
    return out;
}

/* Check if a function signature mentions a struct name in its parameter list. */
static uint32_t find_param_struct(const CodebaseIndex &idx, const FuncRow &fr) {
    const char *lp = strchr(fr.signature, '(');
    if (!lp) return INDEX_INVALID_IDX;
    /* Prefer structs explicitly named in the parameter list */
    for (uint32_t si = 0; si < idx.struct_count; si++) {
        const char *sn = idx.structs[si].name;
        if (!sn[0] || strncmp(sn, "anon_", 5) == 0) continue;
        const char *hit = strstr(lp, sn);
        if (hit) {
            /* Word boundary check */
            char before = (hit > lp) ? hit[-1] : ' ';
            char after = hit[strlen(sn)];
            bool ok_b = !(isalnum((unsigned char)before) || before == '_');
            bool ok_a = !(isalnum((unsigned char)after) || after == '_');
            if (ok_b && ok_a) return si;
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
    int cols = (rows <= 16) ? 1 : (rows <= 44) ? 2 : 3;
    int rows_per_col = (rows == 0) ? 0 : (int)((rows + (uint32_t)cols - 1) / (uint32_t)cols);
    out_cols = cols;
    out_rows = (int)rows;
    out_w = (cols == 1) ? 276.0f : (cols == 2) ? 536.0f : 790.0f;
    float by_fields = 78.0f + (float)rows_per_col * 18.0f;
    float ratio = (float)idx.structs[si].size_bytes / (float)std::max(1u, max_struct_bytes);
    float by_bytes = 60.0f + std::sqrt(ratio) * 120.0f;
    out_h = std::max(by_bytes, by_fields);
}

void viewer_build_layout(ViewerState &st) {
    const CodebaseIndex &idx = st.idx;
    st.nodes.clear();
    st.containers.clear();
    st.agg_edges.clear();
    st.node_adj_edges.clear();
    st.struct_to_node.assign(idx.struct_count, -1);
    st.func_to_node.assign(idx.function_count, -1);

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
    for (uint32_t si = 0; si < idx.struct_count; si++) {
        max_struct_bytes = std::max(max_struct_bytes, idx.structs[si].size_bytes);
    }
    for (uint32_t fi = 0; fi < idx.function_count; fi++) {
        const FuncRow &fr = idx.funcs[fi];
        int loc = (fr.end_line >= fr.line && fr.line > 0) ? (int)(fr.end_line - fr.line + 1) : 1;
        fn_loc[fi] = loc;
        st.max_fn_loc = std::max(st.max_fn_loc, loc);
        fn_struct[fi] = find_param_struct(idx, fr);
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

    auto make_fn_node = [&](uint32_t fi, uint32_t group_id, float w) -> GraphNode {
        GraphNode n;
        n.is_struct = false;
        n.role = classify_func_role(idx.funcs[fi]);
        n.row_idx = fi;
        n.group_id = group_id;
        n.loc = fn_loc[fi];
        float ratio = (float)n.loc / (float)std::max(1, st.max_fn_loc);
        n.rel_loc = std::sqrt(ratio);
        n.callsite_count = fn_calls[fi];
        /* Only static functions can be reliably flagged unused (public functions may be exported API) */
        n.is_unused = (n.role == NodeRole::StaticFunc && n.callsite_count == 0 && !fn_indirect[fi]);
        n.param_struct_idx = fn_struct[fi];
        n.mutates_primary = fn_mutates_struct[fi];
        n.w = w;
        /* Proportional height by LOC (sqrt scale: 30px .. 140px) */
        n.h = 30.0f + n.rel_loc * 110.0f;
        return n;
    };

    const float STRUCT_W = 276.0f;
    const float FN_W = 240.0f;
    const float GAP_X = 18.0f;
    const float GAP_Y = 12.0f;
    const float PAD = 28.0f;

    std::string common_root = compute_common_root(idx);

    /* ================================================================== */
    /* VIEW MODE A: FILE / TU VIEW (Nested: File -> #includes -> Structs+Funcs) */
    /* ================================================================== */
    if (st.view_mode == ViewMode::FileTU) {
        std::vector<uint32_t> headers, tus;
        for (uint32_t f = 0; f < idx.file_count; f++) {
            if (idx.files[f].is_header) headers.push_back(f);
            else tus.push_back(f);
        }

        auto layout_file_row = [&](const std::vector<uint32_t> &fids, float start_y) -> float {
            /* Build file blocks first so we can compute a balanced 16:10 widescreen target width */
            struct FileCard {
                uint32_t fid;
                float box_w, box_h, header_h, free_y0;
                int struct_count = 0, func_count = 0, total_loc = 0;
                std::vector<std::string> incs;
                struct ColBlock { uint32_t si; float w, h, rx, ry; std::vector<GraphNode> fns; };
                std::vector<ColBlock> blocks;
                std::vector<GraphNode> free_nodes;
            };
            std::vector<FileCard> cards;
            double total_area = 0.0;

            for (uint32_t fid : fids) {
                std::vector<uint32_t> f_structs, f_free_funcs;
                std::map<uint32_t, std::vector<uint32_t>> s_funcs;
                for (uint32_t si = 0; si < idx.struct_count; si++) {
                    if (idx.structs[si].file_idx == fid) f_structs.push_back(si);
                }
                for (uint32_t fi = 0; fi < idx.function_count; fi++) {
                    if (idx.funcs[fi].file_idx != fid) continue;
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
                fc.incs = st.file_includes[fid];
                fc.struct_count = (int)f_structs.size();
                fc.func_count = (int)f_free_funcs.size();
                for (uint32_t fi : f_free_funcs) fc.total_loc += fn_loc[fi];
                for (uint32_t si : f_structs) {
                    fc.func_count += (int)s_funcs[si].size();
                    for (uint32_t fi : s_funcs[si]) fc.total_loc += fn_loc[fi];
                }
                float inc_h = fc.incs.empty() ? 0.0f : 26.0f;
                fc.header_h = 34.0f + inc_h;

                /* Multi-column structs (wide) go in a clean top shelf inside the file;
                   1-col structs + functions pack cleanly via shortest-column masonry below. */
                float wide_x = 0.0f, wide_y = 0.0f, wide_row_h = 0.0f, wide_max_w = 0.0f;
                std::vector<uint32_t> narrow_structs;
                for (uint32_t si : f_structs) {
                    float sw, sh; int scols, srows;
                    compute_struct_dims(idx, si, max_struct_bytes, sw, sh, scols, srows);
                    if (scols > 1) {
                        auto &fv = s_funcs[si];
                        std::sort(fv.begin(), fv.end(), [&](uint32_t a, uint32_t b) { return fn_loc[a] > fn_loc[b]; });
                        FileCard::ColBlock cb;
                        cb.si = si; cb.w = sw; cb.h = sh;
                        for (uint32_t fi : fv) {
                            GraphNode gn = make_fn_node(fi, fid, std::min(sw, FN_W));
                            cb.h += GAP_Y + gn.h;
                            cb.fns.push_back(gn);
                        }
                        if (wide_x + cb.w > 1650.0f && wide_x > 0.0f) {
                            wide_x = 0.0f; wide_y += wide_row_h + 22.0f; wide_row_h = 0.0f;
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
                float masonry_y0 = (wide_row_h > 0.0f) ? (wide_y + wide_row_h + 22.0f) : 0.0f;

                int total_items = (int)narrow_structs.size() + (int)f_free_funcs.size();
                int ncols = std::max(1, std::min(5, (int)std::ceil(std::sqrt((double)std::max(1, total_items) * 0.75))));
                if (!narrow_structs.empty()) ncols = std::max(ncols, std::min(4, (int)narrow_structs.size()));
                float col_w = !narrow_structs.empty() ? STRUCT_W : FN_W;
                std::vector<float> col_y(ncols, masonry_y0);

                for (uint32_t si : narrow_structs) {
                    auto &fv = s_funcs[si];
                    std::sort(fv.begin(), fv.end(), [&](uint32_t a, uint32_t b) { return fn_loc[a] > fn_loc[b]; });
                    float sw, sh; int scols, srows;
                    compute_struct_dims(idx, si, max_struct_bytes, sw, sh, scols, srows);
                    int c = (int)(std::min_element(col_y.begin(), col_y.end()) - col_y.begin());
                    FileCard::ColBlock cb;
                    cb.si = si; cb.w = col_w; cb.h = sh;
                    for (uint32_t fi : fv) {
                        GraphNode gn = make_fn_node(fi, fid, col_w - 10.0f);
                        cb.h += GAP_Y + gn.h;
                        cb.fns.push_back(gn);
                    }
                    cb.rx = c * (col_w + GAP_X);
                    cb.ry = col_y[c];
                    col_y[c] += cb.h + 20.0f;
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

                fc.box_w = PAD * 2 + std::max(inner_w, 360.0f);
                fc.box_h = PAD * 2 + fc.header_h + std::max(inner_h, 110.0f);
                total_area += (double)(fc.box_w + 48.0f) * (double)(fc.box_h + 48.0f);
                cards.push_back(std::move(fc));
            }
            if (cards.empty()) return start_y;

            /* Sort tallest-first for clean shelf packing, targeting ~16:10 widescreen aspect */
            std::sort(cards.begin(), cards.end(), [](const FileCard &a, const FileCard &b) {
                return a.box_h > b.box_h;
            });
            float max_w = std::max(4200.0f, (float)std::sqrt(total_area * 3.2));
            float cur_x = 50.0f, cur_y = start_y, shelf_h = 0.0f;

            for (const auto &fc : cards) {
                if (cur_x + fc.box_w > max_w && cur_x > 50.0f) {
                    cur_x = 50.0f; cur_y += shelf_h + 52.0f; shelf_h = 0.0f;
                }

                ContainerBox cbox;
                cbox.id = fc.fid;
                cbox.title = rel_path_of(common_root, idx.files[fc.fid].path);
                cbox.subtitle = "";
                cbox.includes = fc.incs;
                cbox.is_header = (idx.files[fc.fid].is_header != 0);
                cbox.struct_count = fc.struct_count;
                cbox.func_count = fc.func_count;
                cbox.total_loc = fc.total_loc;
                cbox.x0 = cur_x; cbox.y0 = cur_y;
                cbox.x1 = cur_x + fc.box_w; cbox.y1 = cur_y + fc.box_h;
                st.containers.push_back(cbox);

                float ox = cur_x + PAD;
                float oy = cur_y + PAD + fc.header_h;

                for (const auto &cb : fc.blocks) {
                    float sw, sh; int scols, srows;
                    compute_struct_dims(idx, cb.si, max_struct_bytes, sw, sh, scols, srows);
                    GraphNode sn;
                    sn.is_struct = true;
                    sn.role = NodeRole::Struct;
                    sn.row_idx = cb.si;
                    sn.group_id = fc.fid;
                    sn.w = cb.w; sn.h = sh;
                    sn.struct_field_cols = scols;
                    sn.struct_display_rows = srows;
                    sn.x = ox + cb.rx + cb.w * 0.5f;
                    sn.y = oy + cb.ry + sh * 0.5f;
                    st.struct_to_node[cb.si] = (int)st.nodes.size();
                    st.nodes.push_back(sn);

                    float fy = oy + cb.ry + sh + GAP_Y;
                    for (GraphNode gn : cb.fns) {
                        gn.x = ox + cb.rx + cb.w * 0.5f;
                        gn.y = fy + gn.h * 0.5f;
                        fy += gn.h + GAP_Y;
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

                cur_x += fc.box_w + 48.0f;
                shelf_h = std::max(shelf_h, fc.box_h);
            }
            return cur_y + shelf_h + 70.0f;
        };

        float next_y = layout_file_row(headers, 50.0f);
        layout_file_row(tus, next_y);

        int max_c_loc = 1;
        for (const auto &c : st.containers) max_c_loc = std::max(max_c_loc, c.total_loc);
        for (auto &c : st.containers)
            c.rel_loc = std::sqrt((float)c.total_loc / (float)std::max(1, max_c_loc));
    }
    /* ================================================================== */
    /* VIEW MODE B: STRUCT-PRIMACY VIEW (Structs as top-level containers) */
    /* ================================================================== */
    else {
        std::map<uint32_t, std::vector<uint32_t>> s_funcs;
        std::vector<uint32_t> free_funcs;
        for (uint32_t fi = 0; fi < idx.function_count; fi++) {
            if (fn_struct[fi] < idx.struct_count) s_funcs[fn_struct[fi]].push_back(fi);
            else free_funcs.push_back(fi);
        }

        std::vector<uint32_t> ordered_structs;
        for (uint32_t si = 0; si < idx.struct_count; si++) ordered_structs.push_back(si);
        std::sort(ordered_structs.begin(), ordered_structs.end(), [&](uint32_t a, uint32_t b) {
            if (s_funcs[a].size() != s_funcs[b].size()) return s_funcs[a].size() > s_funcs[b].size();
            return idx.structs[a].field_count > idx.structs[b].field_count;
        });

        float cur_x = 50.0f, cur_y = 50.0f, shelf_h = 0.0f;
        const float MAX_W = std::max(3800.0f, (float)ordered_structs.size() * 140.0f);

        for (uint32_t si : ordered_structs) {
            auto &fv = s_funcs[si];
            std::sort(fv.begin(), fv.end(), [&](uint32_t a, uint32_t b) { return fn_loc[a] > fn_loc[b]; });

            int fcols = fv.size() <= 4 ? 1 : (fv.size() <= 10 ? 2 : 3);
            std::vector<float> col_y(fcols, 0.0f);
            std::vector<GraphNode> fns;
            for (uint32_t fi : fv) {
                int c = (int)(std::min_element(col_y.begin(), col_y.end()) - col_y.begin());
                GraphNode gn = make_fn_node(fi, si, FN_W);
                gn.x = c * (FN_W + GAP_X) + FN_W * 0.5f;
                gn.y = col_y[c] + gn.h * 0.5f;
                col_y[c] += gn.h + GAP_Y;
                fns.push_back(gn);
            }
            float sw, sh; int scols, srows;
            compute_struct_dims(idx, si, max_struct_bytes, sw, sh, scols, srows);
            float fblock_w = fv.empty() ? sw : (fcols * FN_W + (fcols - 1) * GAP_X);
            float fblock_h = fv.empty() ? 0.0f : (*std::max_element(col_y.begin(), col_y.end()) - GAP_Y);
            float pad_here = fv.empty() ? 0.0f : PAD;
            float box_w = pad_here * 2 + std::max(sw, fblock_w);
            float box_h = pad_here * 2 + sh + (fv.empty() ? 0.0f : (18.0f + fblock_h));

            if (cur_x + box_w > MAX_W && cur_x > 50.0f) {
                cur_x = 50.0f; cur_y += shelf_h + 44.0f; shelf_h = 0.0f;
            }

            if (!fv.empty()) {
                ContainerBox cbox;
                cbox.id = si;
                cbox.title = idx.structs[si].name;
                cbox.subtitle = basename_of(idx.structs[si].file_idx < idx.file_count ? idx.files[idx.structs[si].file_idx].path : "");
                cbox.is_struct_container = true;
                cbox.struct_count = (int)idx.structs[si].field_count;
                cbox.func_count = (int)fv.size();
                cbox.total_loc = (int)idx.structs[si].size_bytes;
                cbox.rel_loc = std::sqrt((float)idx.structs[si].size_bytes / (float)std::max(1u, max_struct_bytes));
                cbox.x0 = cur_x; cbox.y0 = cur_y;
                cbox.x1 = cur_x + box_w; cbox.y1 = cur_y + box_h;
                st.containers.push_back(cbox);
            }

            GraphNode sn;
            sn.is_struct = true;
            sn.role = NodeRole::Struct;
            sn.row_idx = si;
            sn.group_id = si;
            sn.w = box_w - pad_here * 2;
            sn.h = sh;
            sn.struct_field_cols = scols;
            sn.struct_display_rows = srows;
            sn.x = cur_x + box_w * 0.5f;
            sn.y = cur_y + pad_here + sh * 0.5f;
            st.struct_to_node[si] = (int)st.nodes.size();
            st.nodes.push_back(sn);

            float fx0 = cur_x + pad_here;
            float fy0 = cur_y + pad_here + sh + 18.0f;
            for (GraphNode gn : fns) {
                gn.x += fx0;
                gn.y += fy0;
                st.func_to_node[gn.row_idx] = (int)st.nodes.size();
                st.nodes.push_back(gn);
            }

            cur_x += box_w + 42.0f;
            shelf_h = std::max(shelf_h, box_h);
        }

        /* Standalone / utility functions subdivided by file/TU */
        if (!free_funcs.empty()) {
            std::map<uint32_t, std::vector<uint32_t>> free_by_file;
            for (uint32_t fi : free_funcs) free_by_file[idx.funcs[fi].file_idx].push_back(fi);

            float ux = 50.0f, uy = cur_y + shelf_h + 64.0f, ushelf = 0.0f;
            const float U_MAX_W = std::max(4200.0f, MAX_W);
            for (auto &kv : free_by_file) {
                uint32_t fid = kv.first;
                auto &fv = kv.second;
                std::sort(fv.begin(), fv.end(), [&](uint32_t a, uint32_t b) { return fn_loc[a] > fn_loc[b]; });
                int fcols = std::min(3, std::max(1, (int)fv.size()));
                std::vector<float> col_y(fcols, 0.0f);
                std::vector<GraphNode> fns;
                for (uint32_t fi : fv) {
                    int c = (int)(std::min_element(col_y.begin(), col_y.end()) - col_y.begin());
                    GraphNode gn = make_fn_node(fi, fid, FN_W);
                    gn.x = c * (FN_W + GAP_X) + FN_W * 0.5f;
                    gn.y = col_y[c] + gn.h * 0.5f;
                    col_y[c] += gn.h + GAP_Y;
                    fns.push_back(gn);
                }
                float fw = fcols * FN_W + (fcols - 1) * GAP_X;
                float fh = *std::max_element(col_y.begin(), col_y.end()) - GAP_Y;
                float bw = PAD * 2 + std::max(fw, 380.0f);
                float bh = PAD * 2 + 34.0f + std::max(fh, 100.0f);

                if (ux + bw > U_MAX_W && ux > 50.0f) {
                    ux = 50.0f; uy += ushelf + 44.0f; ushelf = 0.0f;
                }
                int uloc = 0;
                for (uint32_t fi : fv) uloc += fn_loc[fi];
                ContainerBox cbox;
                cbox.id = fid;
                cbox.title = (fid < idx.file_count) ? rel_path_of(common_root, idx.files[fid].path) : "Other";
                cbox.subtitle = "";
                cbox.func_count = (int)fv.size();
                cbox.total_loc = uloc;
                cbox.x0 = ux; cbox.y0 = uy;
                cbox.x1 = ux + bw; cbox.y1 = uy + bh;
                st.containers.push_back(cbox);

                for (GraphNode gn : fns) {
                    gn.x += ux + PAD;
                    gn.y += uy + PAD + 34.0f;
                    st.func_to_node[gn.row_idx] = (int)st.nodes.size();
                    st.nodes.push_back(gn);
                }
                ux += bw + 44.0f;
                ushelf = std::max(ushelf, bh);
            }
        }
    }

    /* Deduplicate and aggregate edges per (from_node, to_node) pair */
    std::map<std::pair<int, int>, int> agg_map;
    std::vector<std::set<std::string>> agg_fields;
    st.node_adj_edges.assign(st.nodes.size(), {});

    for (uint32_t e = 0; e < idx.edge_count; e++) {
        int a = -1, b = -1;
        if (!viewer_edge_endpoints(st, idx.edges[e], a, b)) continue;

        uint32_t fa = st.nodes[a].is_struct ? idx.structs[st.nodes[a].row_idx].file_idx : idx.funcs[st.nodes[a].row_idx].file_idx;
        uint32_t fb = st.nodes[b].is_struct ? idx.structs[st.nodes[b].row_idx].file_idx : idx.funcs[st.nodes[b].row_idx].file_idx;

        auto key = std::make_pair(a, b);
        auto it = agg_map.find(key);
        int idx_agg = -1;
        if (it == agg_map.end()) {
            idx_agg = (int)st.agg_edges.size();
            agg_map[key] = idx_agg;
            AggEdge ae;
            ae.from_node = a;
            ae.to_node = b;
            ae.kind = idx.edges[e].kind;
            ae.first_edge_idx = e;
            ae.count = 1;
            ae.cross_file = (fa != fb);
            st.agg_edges.push_back(ae);
            agg_fields.emplace_back();
            st.node_adj_edges[a].push_back(idx_agg);
            st.node_adj_edges[b].push_back(idx_agg);
            st.nodes[a].degree++;
            st.nodes[b].degree++;
        } else {
            idx_agg = it->second;
            AggEdge &ae = st.agg_edges[idx_agg];
            ae.count++;
            if (edge_kind_priority(idx.edges[e].kind) > edge_kind_priority(ae.kind)) {
                ae.kind = idx.edges[e].kind;
                ae.first_edge_idx = e;
            }
        }
        if (idx.edges[e].field_idx != INDEX_INVALID_IDX && idx.edges[e].field_idx < idx.field_count) {
            agg_fields[idx_agg].insert(idx.fields[idx.edges[e].field_idx].name);
        }
    }
    for (size_t i = 0; i < st.agg_edges.size(); i++) {
        AggEdge &ae = st.agg_edges[i];
        ae.label = edge_kind_name(ae.kind);
        if (!agg_fields[i].empty()) {
            ae.label += " .";
            int shown = 0;
            for (const auto &fn : agg_fields[i]) {
                if (shown > 0) ae.label += ", .";
                if (shown == 2) { ae.label += "+" + std::to_string(agg_fields[i].size() - 2); break; }
                ae.label += fn;
                shown++;
            }
        } else if (ae.count > 1) {
            ae.label += " x" + std::to_string(ae.count);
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

    /* Flag unused structs (0 incident edges & not referenced as a field type) + single-use static structs */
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
        /* Check if referenced as a field type by any other struct */
        bool used_as_field = false;
        if (distinct_funcs == 0 && sr.name[0]) {
            for (uint32_t fi = 0; fi < idx.field_count; fi++) {
                if (strstr(idx.fields[fi].type_spelling, sr.name)) { used_as_field = true; break; }
            }
        }
        if (distinct_funcs == 0 && !used_as_field) {
            n.is_unused = true;
        } else if (!in_header && distinct_funcs <= 1 && !any_public) {
            n.is_single_static_struct = true;
        }
    }

    viewer_analyze_boundaries(st);
    viewer_discover_targets(st);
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

void viewer_analyze_boundaries(ViewerState &st) {
    for (auto &n : st.nodes) {
        n.is_io_gateway = false;
        n.thread_mask = 0;
        n.mt_hazard = false;
    }
    uint32_t next_thread_bit = 1u;
    for (size_t i = 0; i < st.nodes.size(); i++) {
        if (st.nodes[i].role == NodeRole::EntryPoint) st.nodes[i].thread_mask |= 1u;
    }
    for (uint32_t e = 0; e < st.idx.edge_count; e++) {
        const EdgeRow &ed = st.idx.edges[e];
        if (ed.kind != EDGE_CALL || ed.from_fn >= st.func_to_node.size()) continue;
        int fn_node = st.func_to_node[ed.from_fn];
        if (fn_node < 0) continue;
        if (is_io_sink_name(ed.target_name)) st.nodes[fn_node].is_io_gateway = true;
        if (is_thread_spawn_name(ed.target_name) && next_thread_bit < 31u) {
            st.nodes[fn_node].thread_mask |= (1u << next_thread_bit++);
        }
    }
    bool changed = true;
    for (int iter = 0; iter < 16 && changed; iter++) {
        changed = false;
        for (const auto &ae : st.agg_edges) {
            if (ae.kind != EDGE_CALL && ae.kind != EDGE_CALLBACK && ae.kind != EDGE_INDIRECT) continue;
            if (st.nodes[ae.from_node].is_sync_channel || st.nodes[ae.to_node].is_sync_channel) continue;
            uint32_t src_mask = st.nodes[ae.from_node].thread_mask;
            if ((st.nodes[ae.to_node].thread_mask | src_mask) != st.nodes[ae.to_node].thread_mask) {
                st.nodes[ae.to_node].thread_mask |= src_mask;
                changed = true;
            }
        }
    }
    std::vector<bool> struct_mutated(st.nodes.size(), false);
    for (const auto &ae : st.agg_edges) {
        if (!st.nodes[ae.to_node].is_struct || st.nodes[ae.to_node].is_sync_channel) continue;
        st.nodes[ae.to_node].thread_mask |= st.nodes[ae.from_node].thread_mask;
        if (ae.kind == EDGE_MUTATE || ae.kind == EDGE_INIT || ae.kind == EDGE_DESTROY)
            struct_mutated[ae.to_node] = true;
    }
    for (size_t i = 0; i < st.nodes.size(); i++) {
        if (!st.nodes[i].is_struct || !struct_mutated[i]) continue;
        uint32_t m = st.nodes[i].thread_mask;
        if (m && (m & (m - 1u)) != 0) st.nodes[i].mt_hazard = true;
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
    z = std::max(0.12f, std::min(1.4f, z));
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
