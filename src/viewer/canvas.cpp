#include "viewer_state.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

static ImU32 edge_color_u32(uint32_t kind, bool highlight, bool dim) {
    int a = dim ? 35 : (highlight ? 255 : 210);
    switch (kind) {
        case EDGE_MUTATE:   return IM_COL32(240, 95, 85, a);
        case EDGE_INIT:
        case EDGE_DESTROY:  return IM_COL32(240, 175, 65, a);
        case EDGE_READ:     return IM_COL32(95, 190, 245, a);
        case EDGE_CALLBACK:
        case EDGE_INDIRECT: return IM_COL32(195, 130, 250, a);
        case EDGE_CALL:
        default:            return IM_COL32(140, 165, 195, a);
    }
}

static void draw_arrow_head(ImDrawList *dl, ImVec2 from, ImVec2 to, ImU32 col, float size) {
    float dx = to.x - from.x, dy = to.y - from.y;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1.0f) return;
    float ux = dx / len, uy = dy / len;
    float px = -uy, py = ux;
    ImVec2 b1(to.x - ux * size + px * size * 0.45f, to.y - uy * size + py * size * 0.45f);
    ImVec2 b2(to.x - ux * size - px * size * 0.45f, to.y - uy * size - py * size * 0.45f);
    dl->AddTriangleFilled(to, b1, b2, col);
}

/* Exact pixel-accurate elision at the actual rendered font size. */
static void elide_text_exact(ImFont *font, float font_sz, char *dst, size_t cap, const char *src, float max_px) {
    if (!src || !src[0] || max_px <= 10.0f) { dst[0] = '\0'; return; }
    if (font->CalcTextSizeA(font_sz, FLT_MAX, 0.0f, src).x <= max_px) {
        snprintf(dst, cap, "%s", src);
        return;
    }
    size_t len = strlen(src);
    size_t lo = 0, hi = std::min(len, cap - 4);
    char tmp[256];
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        memcpy(tmp, src, mid);
        memcpy(tmp + mid, "...", 4);
        if (font->CalcTextSizeA(font_sz, FLT_MAX, 0.0f, tmp).x <= max_px) lo = mid;
        else hi = mid - 1;
    }
    if (lo < 2) { dst[0] = '\0'; return; } /* don't render ugly 1-char "f..." stubs */
    memcpy(dst, src, lo);
    memcpy(dst + lo, "...", 4);
}

static ImFont *pick_font(const ViewerState &st, float target_px) {
    static const float sizes[4] = { 11.0f, 14.0f, 18.0f, 24.0f };
    int best = -1;
    float best_d = 1e9f;
    for (int i = 0; i < 4; i++) {
        if (!st.fonts[i]) continue;
        float d = std::fabs(sizes[i] - target_px);
        if (d < best_d) { best_d = d; best = i; }
    }
    return (best >= 0) ? st.fonts[best] : ImGui::GetFont();
}

static void ensure_body_loaded(const ViewerState &st, GraphNode &n) {
    if (n.body_loaded || n.is_struct) return;
    n.body_loaded = true;
    const FuncRow &fr = st.idx.funcs[n.row_idx];
    if (fr.file_idx >= st.idx.file_count || fr.line == 0 || fr.end_line < fr.line) return;
    FILE *f = fopen(st.idx.files[fr.file_idx].path, "r");
    if (!f) return;
    char lbuf[512];
    uint32_t ln = 0;
    while (fgets(lbuf, sizeof(lbuf), f)) {
        ln++;
        if (ln > fr.end_line) break;
        if (ln >= fr.line) {
            size_t len = strlen(lbuf);
            while (len > 0 && (lbuf[len - 1] == '\n' || lbuf[len - 1] == '\r')) lbuf[--len] = '\0';
            n.body_lines.emplace_back(lbuf);
        }
    }
    fclose(f);
}

static ImVec2 w2s(const ViewerState &st, ImVec2 origin, float wx, float wy) {
    return ImVec2(origin.x + wx * st.cam.zoom + st.cam.pan_x,
                  origin.y + wy * st.cam.zoom + st.cam.pan_y);
}

static void draw_curved_edge(ImDrawList *dl, ImVec2 p0, ImVec2 p1, ImU32 col, float thick, bool dashed,
                             const char *label, bool show_arrow) {
    float dx = p1.x - p0.x, dy = p1.y - p0.y;
    float dist = std::hypot(dx, dy);
    if (dist < 2.0f) return;

    float bend = std::min(90.0f, dist * 0.25f);
    ImVec2 c0, c1;
    if (std::fabs(dy) >= std::fabs(dx)) {
        c0 = ImVec2(p0.x, p0.y + (dy > 0 ? bend : -bend));
        c1 = ImVec2(p1.x, p1.y + (dy > 0 ? -bend : bend));
    } else {
        c0 = ImVec2(p0.x + (dx > 0 ? bend : -bend), p0.y);
        c1 = ImVec2(p1.x + (dx > 0 ? -bend : bend), p1.y);
    }

    if (dashed) {
        const int segs = 12;
        ImVec2 prev = p0;
        for (int s = 1; s <= segs; s++) {
            float t = (float)s / segs;
            float u = 1.0f - t;
            ImVec2 cur(
                u*u*u*p0.x + 3*u*u*t*c0.x + 3*u*t*t*c1.x + t*t*t*p1.x,
                u*u*u*p0.y + 3*u*u*t*c0.y + 3*u*t*t*c1.y + t*t*t*p1.y
            );
            if ((s & 1) == 1) dl->AddLine(prev, cur, col, thick);
            prev = cur;
        }
    } else {
        dl->AddBezierCubic(p0, c0, c1, p1, col, thick, 14);
    }

    if (show_arrow) {
        ImVec2 mid(0.125f*p0.x + 0.375f*c0.x + 0.375f*c1.x + 0.125f*p1.x,
                   0.125f*p0.y + 0.375f*c0.y + 0.375f*c1.y + 0.125f*p1.y);
        ImVec2 tan(c1.x - c0.x + (p1.x - p0.x) * 0.25f, c1.y - c0.y + (p1.y - p0.y) * 0.25f);
        draw_arrow_head(dl, ImVec2(mid.x - tan.x, mid.y - tan.y), mid, col, 7.0f);
        if (label && label[0]) {
            ImVec2 ts = ImGui::CalcTextSize(label);
            ImVec2 lp(mid.x + 8.0f, mid.y - ts.y * 0.5f);
            dl->AddRectFilled(ImVec2(lp.x - 4.0f, lp.y - 2.0f),
                              ImVec2(lp.x + ts.x + 4.0f, lp.y + ts.y + 2.0f),
                              IM_COL32(16, 18, 24, 235), 3.0f);
            dl->AddText(lp, col, label);
        }
    }
}

static float dist_point_to_seg(ImVec2 p, ImVec2 a, ImVec2 b) {
    float vx = b.x - a.x, vy = b.y - a.y;
    float wx = p.x - a.x, wy = p.y - a.y;
    float c1 = vx * wx + vy * wy;
    if (c1 <= 0.0f) return std::hypot(p.x - a.x, p.y - a.y);
    float c2 = vx * vx + vy * vy;
    if (c2 <= c1) return std::hypot(p.x - b.x, p.y - b.y);
    float t = c1 / c2;
    return std::hypot(p.x - (a.x + t * vx), p.y - (a.y + t * vy));
}

void viewer_draw_canvas(ViewerState &st) {
    ImVec2 origin = ImGui::GetCursorScreenPos();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x < 10.0f || avail.y < 10.0f) return;
    st.last_canvas_w = avail.x;
    st.last_canvas_h = avail.y;

    ImGui::InvisibleButton("##canvas", avail, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
    bool hovered = ImGui::IsItemHovered();
    ImGuiIO &io = ImGui::GetIO();

    /* Smooth cursor-anchored zoom */
    if (hovered && io.MouseWheel != 0.0f) {
        float factor = std::pow(1.16f, io.MouseWheel);
        st.cam.target_zoom = std::max(0.10f, std::min(2.5f, st.cam.target_zoom * factor));
        st.cam.anchor_sx = io.MousePos.x - origin.x;
        st.cam.anchor_sy = io.MousePos.y - origin.y;
        st.cam.easing = true;
    }
    if (st.cam.easing) {
        float old_z = st.cam.zoom;
        float new_z = old_z + (st.cam.target_zoom - old_z) * std::min(1.0f, io.DeltaTime * 18.0f);
        if (std::fabs(new_z - st.cam.target_zoom) < 0.002f) {
            new_z = st.cam.target_zoom;
            st.cam.easing = false;
        }
        float wx = (st.cam.anchor_sx - st.cam.pan_x) / old_z;
        float wy = (st.cam.anchor_sy - st.cam.pan_y) / old_z;
        st.cam.zoom = new_z;
        st.cam.pan_x = st.cam.anchor_sx - wx * new_z;
        st.cam.pan_y = st.cam.anchor_sy - wy * new_z;
    }

    if (hovered && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) ||
                    ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f))) {
        st.cam.pan_x += io.MouseDelta.x;
        st.cam.pan_y += io.MouseDelta.y;
    }

    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 clip_max(origin.x + avail.x, origin.y + avail.y);
    dl->PushClipRect(origin, clip_max, true);
    dl->AddRectFilled(origin, clip_max, IM_COL32(16, 18, 24, 255));

    char buf[192];

    /* Synchronized global Zoom LOD tiers with crisp dynamic baked fonts! */
    const bool macro_cards = (st.cam.zoom < 0.30f && st.focused_node < 0);
    const int lod = (st.cam.zoom < 0.34f) ? 0 : (st.cam.zoom < 0.55f) ? 1 : 2;
    const float g_hdr_sz   = std::max(10.0f, std::min(22.0f, 20.0f * st.cam.zoom + 5.0f));
    const float g_title_sz = std::max(9.5f,  std::min(19.0f, 17.0f * st.cam.zoom + 4.5f));
    const float g_sub_sz   = std::max(9.5f,  std::min(14.0f, 12.5f * st.cam.zoom + 3.0f));
    const float g_field_sz = std::max(10.0f, std::min(13.5f, 11.5f * st.cam.zoom + 2.5f));
    ImFont *hdr_font   = pick_font(st, g_hdr_sz);
    ImFont *title_font = pick_font(st, g_title_sz);
    ImFont *sub_font   = pick_font(st, g_sub_sz);
    ImFont *code_font  = st.code_font ? st.code_font : sub_font;

    /* 0. Continuous World-Space Macro Facade (zoom < 28%, unfocused):
       Uses the EXACT SAME world coords (x0,y0,x1,y1) so mouse-wheel zoom & pan
       ALWAYS move smoothly with zero teleports! */
    if (macro_cards && !st.containers.empty()) {
        const float macro_title_sz = 13.5f;
        const float macro_sub_sz   = 11.0f;
        ImFont *mf = pick_font(st, macro_title_sz);
        ImFont *sf = pick_font(st, macro_sub_sz);

        int hit_container = -1;
        for (size_t ci = 0; ci < st.containers.size(); ci++) {
            const auto &c = st.containers[ci];
            bool in_tgt = viewer_container_in_active_target(st, c);
            if (!in_tgt && st.hide_out_of_target) continue;

            ImVec2 p0 = w2s(st, origin, c.x0, c.y0);
            ImVec2 p1 = w2s(st, origin, c.x1, c.y1);
            if (p1.x < origin.x || p0.x > clip_max.x || p1.y < origin.y || p0.y > clip_max.y) continue;

            bool is_hov = hovered && io.MousePos.x >= p0.x && io.MousePos.x <= p1.x &&
                          io.MousePos.y >= p0.y && io.MousePos.y <= p1.y;
            if (is_hov) hit_container = (int)ci;

            int alpha = in_tgt ? 238 : 42;
            ImU32 fill = (c.is_header || c.is_struct_container)
                ? (is_hov ? IM_COL32(38, 56, 86, alpha) : IM_COL32(28, 40, 62, alpha))
                : (is_hov ? IM_COL32(38, 46, 62, alpha) : IM_COL32(25, 31, 44, alpha));
            ImU32 border = is_hov ? IM_COL32(130, 200, 255, 255)
                         : ((c.is_header || c.is_struct_container) ? IM_COL32(85, 140, 210, alpha) : IM_COL32(65, 80, 108, alpha));
            dl->AddRectFilled(p0, p1, fill, 6.0f);
            dl->AddRect(p0, p1, border, 6.0f, 0, is_hov ? 2.2f : 1.2f);

            float cw = p1.x - p0.x, ch = p1.y - p0.y;
            if (cw > 26.0f && ch > 14.0f) {
                elide_text_exact(mf, macro_title_sz, buf, sizeof(buf), c.title.c_str(), cw - 12.0f);
                bool show_stats = (ch >= macro_title_sz + macro_sub_sz + 14.0f);
                float ty = show_stats ? (p0.y + 7.0f) : (p0.y + (ch - macro_title_sz) * 0.5f);
                dl->AddText(mf, macro_title_sz, ImVec2(p0.x + 7.0f, ty),
                            in_tgt ? IM_COL32(244, 248, 255, 255) : IM_COL32(140, 150, 165, 95), buf);

                if (show_stats) {
                    char stats[96];
                    if (c.is_struct_container) {
                        char bstr[32];
                        viewer_format_bytes((uint32_t)c.total_loc, bstr, sizeof(bstr));
                        snprintf(stats, sizeof(stats), "%s | %d fields | %d funcs", bstr, c.struct_count, c.func_count);
                    } else if (c.is_header) {
                        snprintf(stats, sizeof(stats), "%d structs | %d funcs", c.struct_count, c.func_count);
                    } else {
                        snprintf(stats, sizeof(stats), "%d LOC | %d funcs | %d structs", c.total_loc, c.func_count, c.struct_count);
                    }
                    elide_text_exact(sf, macro_sub_sz, buf, sizeof(buf), stats, cw - 12.0f);
                    dl->AddText(sf, macro_sub_sz, ImVec2(p0.x + 7.0f, ty + macro_title_sz + 3.0f),
                                in_tgt ? IM_COL32(155, 182, 214, 235) : IM_COL32(115, 125, 140, 80), buf);
                }
            }
        }

        if (hovered && hit_container >= 0 && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            const auto &c = st.containers[hit_container];
            ImGui::BeginTooltip();
            ImGui::TextColored(ImVec4(0.6f, 0.85f, 1.0f, 1.0f), "%s", c.title.c_str());
            if (c.is_struct_container) {
                char bstr[32]; viewer_format_bytes((uint32_t)c.total_loc, bstr, sizeof(bstr));
                ImGui::Text("%s | %d fields | %d funcs (click to zoom in)", bstr, c.struct_count, c.func_count);
            } else {
                ImGui::Text("%d LOC | %d funcs | %d structs (click to zoom in)", c.total_loc, c.func_count, c.struct_count);
            }
            ImGui::EndTooltip();
        }

        bool clicked = hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                       ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x == 0.0f &&
                       ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).y == 0.0f;
        if (clicked && hit_container >= 0) {
            const auto &c = st.containers[hit_container];
            float gw = std::max(1.0f, c.x1 - c.x0);
            float gh = std::max(1.0f, c.y1 - c.y0);
            float z = std::min((avail.x - 80.0f) / gw, (avail.y - 80.0f) / gh);
            z = std::max(0.42f, std::min(1.1f, z));
            st.cam.zoom = st.cam.target_zoom = z;
            st.cam.easing = false;
            st.cam.pan_x = avail.x * 0.5f - (c.x0 + c.x1) * 0.5f * z;
            st.cam.pan_y = avail.y * 0.5f - (c.y0 + c.y1) * 0.5f * z;
        }
        dl->PopClipRect();
        return;
    }

    /* 1. Draw File/TU or Struct-Primacy containers */
    for (const auto &c : st.containers) {
        bool in_tgt = viewer_container_in_active_target(st, c);
        if (!in_tgt && st.hide_out_of_target) continue;

        ImVec2 p0 = w2s(st, origin, c.x0, c.y0);
        ImVec2 p1 = w2s(st, origin, c.x1, c.y1);
        if (p1.x < origin.x || p0.x > clip_max.x || p1.y < origin.y || p0.y > clip_max.y) continue;

        int ca = in_tgt ? 190 : 35;
        ImU32 fill = c.is_header ? IM_COL32(24, 30, 44, ca)
                   : c.is_struct_container ? IM_COL32(22, 27, 38, ca)
                   : IM_COL32(21, 24, 32, ca);
        ImU32 border = c.is_header ? IM_COL32(75, 115, 175, ca) : IM_COL32(55, 65, 85, ca);
        dl->AddRectFilled(p0, p1, fill, 10.0f);
        dl->AddRect(p0, p1, border, 10.0f, 0, 1.3f);

        float cw = p1.x - p0.x, ch = p1.y - p0.y;
        if (!c.is_struct_container && cw > 36.0f && ch > 18.0f) {
            char hdr[160];
            if (lod >= 1 && !c.subtitle.empty()) snprintf(hdr, sizeof(hdr), "%s  (%s)", c.title.c_str(), c.subtitle.c_str());
            else snprintf(hdr, sizeof(hdr), "%s", c.title.c_str());
            elide_text_exact(hdr_font, g_hdr_sz, buf, sizeof(buf), hdr, cw - 18.0f);
            dl->AddText(hdr_font, g_hdr_sz, ImVec2(p0.x + 10.0f, p0.y + 6.0f), IM_COL32(190, 210, 238, 240), buf);

            /* LOD >= 1: compact 1-line #include summary */
            if (lod >= 1 && !c.includes.empty()) {
                std::string inc_line = "inc: ";
                int sys_cnt = 0, proj_cnt = 0;
                for (const auto &inc : c.includes) {
                    if (!inc.empty() && inc[0] == '"') {
                        if (proj_cnt > 0) inc_line += ", ";
                        inc_line += inc;
                        proj_cnt++;
                    } else {
                        sys_cnt++;
                    }
                }
                if (sys_cnt > 0) {
                    if (proj_cnt > 0) inc_line += " ";
                    inc_line += "(+" + std::to_string(sys_cnt) + " std)";
                }
                elide_text_exact(sub_font, g_sub_sz, buf, sizeof(buf), inc_line.c_str(), cw - 22.0f);
                dl->AddText(sub_font, g_sub_sz, ImVec2(p0.x + 10.0f, p0.y + 8.0f + g_hdr_sz), IM_COL32(130, 155, 190, 215), buf);
            }
        }
    }

    /* 2. O(degree) 1-hop active neighborhood */
    std::vector<uint8_t> node_active(st.nodes.size(), st.focused_node < 0 ? 1 : 0);
    if (st.focused_node >= 0 && st.focused_node < (int)st.nodes.size()) {
        node_active[st.focused_node] = 1;
        for (int ei : st.node_adj_edges[st.focused_node]) {
            const AggEdge &ae = st.agg_edges[ei];
            node_active[ae.from_node] = 1;
            node_active[ae.to_node] = 1;
        }
    }

    auto node_hidden = [&](int ni) -> bool {
        if (ni == st.focused_node || ni == st.selected_node) return false;
        if (st.hide_out_of_target && !viewer_node_in_active_target(st, ni)) return true;
        if (st.hide_static && st.nodes[ni].role == NodeRole::StaticFunc) return true;
        if (st.hide_unused && st.nodes[ni].is_unused) return true;
        return false;
    };

    /* 3. Draw edges (cross-file / focused, zero label pile-up) */
    int hit_edge = -1;
    float best_edge_dist = 8.0f;
    for (size_t i = 0; i < st.agg_edges.size(); i++) {
        const AggEdge &ae = st.agg_edges[i];
        if (node_hidden(ae.from_node) || node_hidden(ae.to_node)) continue;
        bool incident = (st.focused_node >= 0) &&
                        (ae.from_node == st.focused_node || ae.to_node == st.focused_node);

        if (st.focused_node >= 0) {
            if (!incident && !st.show_all_edges) continue;
        } else {
            /* Keep unselected canvas completely calm unless All Edges is toggled */
            if (!st.show_all_edges) continue;
        }

        const GraphNode &na = st.nodes[ae.from_node];
        const GraphNode &nb = st.nodes[ae.to_node];
        /* Dataflow direction: READ flows Struct -> Function; MUTATE & CALL flow Function -> Target */
        ImVec2 p0 = (ae.kind == EDGE_READ) ? w2s(st, origin, nb.x, nb.y) : w2s(st, origin, na.x, na.y);
        ImVec2 p1 = (ae.kind == EDGE_READ) ? w2s(st, origin, na.x, na.y) : w2s(st, origin, nb.x, nb.y);
        if ((p0.x < origin.x && p1.x < origin.x) || (p0.x > clip_max.x && p1.x > clip_max.x) ||
            (p0.y < origin.y && p1.y < origin.y) || (p0.y > clip_max.y && p1.y > clip_max.y))
            continue;

        bool is_sel = ((int)ae.first_edge_idx == st.selected_edge);
        bool dim = (st.focused_node >= 0) ? !incident : !st.show_all_edges;
        ImU32 col = edge_color_u32(ae.kind, is_sel, dim);
        float thick = is_sel ? 3.0f : (incident ? 2.0f : 1.1f);
        bool dashed = (ae.kind == EDGE_CALLBACK || ae.kind == EDGE_INDIRECT);

        bool is_hov_edge = false;
        if (hovered && (incident || st.focused_node < 0)) {
            float d = dist_point_to_seg(io.MousePos, p0, p1);
            if (d < best_edge_dist) { best_edge_dist = d; hit_edge = (int)ae.first_edge_idx; is_hov_edge = true; }
        }
        const char *lbl = (is_sel || is_hov_edge) ? ae.label.c_str() : nullptr;
        draw_curved_edge(dl, p0, p1, col, thick, dashed, lbl, incident || is_sel);
    }

    /* 4. Draw nodes (relative LOC bar, callsite count badge, unused grayed out) */
    int hit_node = -1;
    for (size_t i = 0; i < st.nodes.size(); i++) {
        if (node_hidden((int)i)) continue;
        const GraphNode &n = st.nodes[i];
        ImVec2 p0 = w2s(st, origin, n.x - n.w * 0.5f, n.y - n.h * 0.5f);
        ImVec2 p1 = w2s(st, origin, n.x + n.w * 0.5f, n.y + n.h * 0.5f);
        if (p1.x < origin.x || p0.x > clip_max.x || p1.y < origin.y || p0.y > clip_max.y) continue;

        bool is_sel = ((int)i == st.selected_node);
        bool is_foc = ((int)i == st.focused_node);
        bool active = node_active[i] != 0;
        bool is_hov = hovered && io.MousePos.x >= p0.x && io.MousePos.x <= p1.x &&
                      io.MousePos.y >= p0.y && io.MousePos.y <= p1.y;
        if (is_hov) hit_node = (int)i;

        bool in_tgt = viewer_node_in_active_target(st, (int)i);
        int alpha = !in_tgt ? 32 : (n.is_unused ? (active ? 115 : 45) : (active ? 245 : 80));
        ImU32 fill, border, accent = 0;
        if (n.is_unused) {
            fill   = IM_COL32(26, 28, 34, alpha);
            border = IM_COL32(62, 66, 76, alpha);
        } else if (n.is_struct && n.is_single_static_struct) {
            /* Single-use static helper struct: distinct muted slate-violet card */
            fill   = IM_COL32(34, 34, 48, alpha);
            border = IM_COL32(115, 110, 150, alpha);
            accent = IM_COL32(125, 118, 165, alpha);
        } else {
            switch (n.role) {
                case NodeRole::Struct:
                    fill   = IM_COL32(34, 56, 86, alpha);
                    border = IM_COL32(95, 165, 240, alpha);
                    accent = IM_COL32(95, 165, 240, alpha);
                    break;
                case NodeRole::EntryPoint:
                    fill   = IM_COL32(30, 72, 52, alpha);
                    border = IM_COL32(90, 225, 145, alpha);
                    accent = IM_COL32(90, 225, 145, alpha);
                    break;
                case NodeRole::PublicFunc:
                    fill   = IM_COL32(42, 50, 68, alpha);
                    border = IM_COL32(130, 165, 215, alpha);
                    accent = IM_COL32(130, 175, 235, alpha);
                    break;
                case NodeRole::StaticFunc:
                default:
                    fill   = IM_COL32(30, 34, 44, alpha);
                    border = IM_COL32(76, 86, 108, alpha);
                    break;
            }
        }
        if (n.mt_hazard) border = IM_COL32(255, 75, 75, 255);
        else if (n.is_sync_channel) border = IM_COL32(75, 225, 235, 255);
        else if (n.is_io_gateway && !n.is_unused) {
            fill   = IM_COL32(48, 38, 28, alpha);
            border = IM_COL32(215, 145, 58, alpha);
            accent = IM_COL32(245, 165, 60, alpha);
        }

        if (is_sel) border = IM_COL32(255, 210, 85, 255);
        else if (is_foc) border = IM_COL32(110, 195, 255, 255);

        float rounding = n.is_struct ? 7.0f : 4.0f;
        dl->AddRectFilled(p0, p1, fill, rounding);
        if (accent != 0) {
            dl->AddRectFilled(p0, ImVec2(p1.x, std::min(p1.y, p0.y + 3.5f)),
                              accent, rounding, ImDrawFlags_RoundCornersTop);
        }

        float bw = p1.x - p0.x, bh = p1.y - p0.y;
        dl->AddRect(p0, p1, border, rounding, 0, is_sel ? 2.4f : 1.2f);

        /* Synchronized LOD text + inline struct memory layout + inline function body at LOD 2 */
        if (bw > 24.0f && bh > 9.0f) {
            const char *title = viewer_node_name(st, (int)i);
            char prefixed[160];
            if (lod >= 1 && n.role == NodeRole::EntryPoint) snprintf(prefixed, sizeof(prefixed), "ENTRY %s", title);
            else snprintf(prefixed, sizeof(prefixed), "%s", title);

            bool show_sub = (lod >= 1) && (bh >= g_title_sz + g_sub_sz + 10.0f);
            bool show_fields = n.is_struct && (lod >= 2) && (bh >= g_title_sz + g_sub_sz + 38.0f);
            bool show_body   = !n.is_struct && (lod >= 2) && (bh >= g_title_sz + g_sub_sz + 32.0f);

            elide_text_exact(title_font, g_title_sz, buf, sizeof(buf), prefixed, bw - 12.0f);
            ImU32 tcol = n.is_unused ? IM_COL32(130, 136, 148, alpha)
                       : active ? IM_COL32(244, 248, 255, 255) : IM_COL32(155, 165, 180, 140);
            float ty = (show_sub || show_fields || show_body) ? (p0.y + 6.0f) : (p0.y + (bh - g_title_sz) * 0.5f);
            dl->AddText(title_font, g_title_sz, ImVec2(p0.x + 6.0f, ty), tcol, buf);

            if (show_sub) {
                char sub[96];
                if (n.is_struct) {
                    const StructRow &sr = st.idx.structs[n.row_idx];
                    char bstr[32];
                    viewer_format_bytes(sr.size_bytes, bstr, sizeof(bstr));
                    const char *tag = n.is_unused ? " [unused]" : (n.is_single_static_struct ? " [local]" : "");
                    snprintf(sub, sizeof(sub), "%s%s | %u fields", bstr, tag, sr.field_count);
                } else {
                    if (st.view_mode == ViewMode::StructPrimacy) {
                        snprintf(sub, sizeof(sub), "%dL | %s | %s",
                                 n.loc, n.is_unused ? "unused" : (n.callsite_count > 0 ? ("x" + std::to_string(n.callsite_count)).c_str() : "entry"),
                                 viewer_node_file_base(st, (int)i));
                    } else {
                        if (n.is_unused)
                            snprintf(sub, sizeof(sub), "%d LOC | unused (0 calls)", n.loc);
                        else if (n.role == NodeRole::EntryPoint)
                            snprintf(sub, sizeof(sub), "%d LOC | entry point", n.loc);
                        else
                            snprintf(sub, sizeof(sub), "%d LOC | %d callsites", n.loc, n.callsite_count);
                    }
                }
                elide_text_exact(sub_font, g_sub_sz, buf, sizeof(buf), sub, bw - 12.0f);
                ImU32 scol = n.is_unused ? IM_COL32(115, 120, 130, alpha) : IM_COL32(155, 178, 208, alpha);
                dl->AddText(sub_font, g_sub_sz, ImVec2(p0.x + 6.0f, ty + g_title_sz + 2.0f), scol, buf);
            }

            /* LOD 2: Struct proportional memory strip + multi-column FULL field & padding list! */
            if (show_fields) {
                const StructRow &sr = st.idx.structs[n.row_idx];
                float fy = ty + g_title_sz + g_sub_sz + 8.0f;
                float bottom_lim = p1.y - 6.0f;
                float strip_w = bw - 14.0f;

                bool valid_layout = (!sr.is_opaque && sr.size_bytes > 0 && sr.field_count > 0);
                for (uint32_t k = 0; valid_layout && k < sr.field_count; k++) {
                    uint32_t fi = sr.field_start + k;
                    if (fi >= st.idx.field_count) break;
                    if (st.idx.fields[fi].offset == INDEX_INVALID_IDX || st.idx.fields[fi].offset > sr.size_bytes)
                        valid_layout = false;
                }
                auto field_end = [&](const FieldRow &fr) -> uint32_t {
                    uint32_t sz = fr.is_bitfield ? ((fr.bitfield_width + 7u) / 8u) : fr.size_bytes;
                    if (fr.is_bitfield && sz == 0 && fr.bitfield_width > 0) sz = 1u;
                    uint32_t e = fr.offset + sz;
                    return (e > sr.size_bytes) ? sr.size_bytes : e;
                };

                /* Proportional memory-layout strip (blue = fields, amber = padding) */
                if (valid_layout && fy + 10.0f < bottom_lim) {
                    float sx = p0.x + 7.0f;
                    dl->AddRectFilled(ImVec2(sx, fy), ImVec2(sx + strip_w, fy + 8.0f), IM_COL32(24, 30, 42, alpha), 2.0f);
                    uint32_t cur = 0;
                    for (uint32_t k = 0; k < sr.field_count; k++) {
                        uint32_t fi = sr.field_start + k;
                        if (fi >= st.idx.field_count) break;
                        const FieldRow &fr = st.idx.fields[fi];
                        if (fr.offset > cur) {
                            float px0 = sx + strip_w * ((float)cur / sr.size_bytes);
                            float px1 = sx + strip_w * ((float)fr.offset / sr.size_bytes);
                            dl->AddRectFilled(ImVec2(px0, fy), ImVec2(std::max(px0 + 1.5f, px1), fy + 8.0f),
                                              IM_COL32(235, 150, 65, alpha));
                        }
                        uint32_t fend = field_end(fr);
                        float fx0 = sx + strip_w * ((float)fr.offset / sr.size_bytes);
                        float fx1 = sx + strip_w * ((float)fend / sr.size_bytes);
                        ImU32 fcol = (k & 1) ? IM_COL32(75, 135, 210, alpha) : IM_COL32(55, 105, 175, alpha);
                        dl->AddRectFilled(ImVec2(fx0, fy), ImVec2(std::max(fx0 + 1.0f, fx1 - 0.5f), fy + 8.0f), fcol);
                        if (fend > cur) cur = fend;
                    }
                    if (sr.size_bytes > cur) {
                        float px0 = sx + strip_w * ((float)cur / sr.size_bytes);
                        dl->AddRectFilled(ImVec2(px0, fy), ImVec2(sx + strip_w, fy + 8.0f), IM_COL32(235, 150, 65, alpha));
                    }
                    fy += 13.0f;
                }

                /* Collect ALL field + padding rows and distribute across n.struct_field_cols columns */
                struct SRow { bool is_pad; std::string text; };
                std::vector<SRow> rows;
                uint32_t cursor = 0;
                for (uint32_t k = 0; k < sr.field_count; k++) {
                    uint32_t fi = sr.field_start + k;
                    if (fi >= st.idx.field_count) break;
                    const FieldRow &fr = st.idx.fields[fi];
                    if (valid_layout && fr.offset > cursor) {
                        char ptxt[64], pbstr[32];
                        viewer_format_bytes(fr.offset - cursor, pbstr, sizeof(pbstr));
                        snprintf(ptxt, sizeof(ptxt), "+%-4u [pad %s]", cursor, pbstr);
                        rows.push_back({true, ptxt});
                    }
                    char ftxt[192], fbstr[32];
                    if (fr.is_bitfield) snprintf(fbstr, sizeof(fbstr), ":%u", fr.bitfield_width);
                    else viewer_format_bytes(fr.size_bytes, fbstr, sizeof(fbstr));
                    if (valid_layout)
                        snprintf(ftxt, sizeof(ftxt), "+%-4u %-14s %s", fr.offset, fr.name, fbstr);
                    else
                        snprintf(ftxt, sizeof(ftxt), "+?    %-14s %s", fr.name, fbstr);
                    rows.push_back({false, ftxt});
                    if (valid_layout) {
                        uint32_t fend = field_end(fr);
                        if (fend > cursor) cursor = fend;
                    }
                }
                if (valid_layout && sr.size_bytes > cursor) {
                    char ptxt[64], pbstr[32];
                    viewer_format_bytes(sr.size_bytes - cursor, pbstr, sizeof(pbstr));
                    snprintf(ptxt, sizeof(ptxt), "+%-4u [tail pad %s]", cursor, pbstr);
                    rows.push_back({true, ptxt});
                }

                int cols = std::max(1, n.struct_field_cols);
                int rows_per_col = rows.empty() ? 1 : (int)((rows.size() + (size_t)cols - 1) / (size_t)cols);
                float avail_h = std::max(1.0f, bottom_lim - fy);
                float row_h = std::min(g_field_sz + 3.0f, avail_h / (float)std::max(1, rows_per_col));
                float rfont_sz = std::max(8.5f, std::min(g_field_sz, row_h - 2.0f));
                float col_gap = 10.0f;
                float col_w = (strip_w - col_gap * (cols - 1)) / (float)cols;

                for (int c = 1; c < cols; c++) {
                    float dx = p0.x + 7.0f + c * (col_w + col_gap) - col_gap * 0.5f;
                    dl->AddLine(ImVec2(dx, fy), ImVec2(dx, bottom_lim), IM_COL32(60, 85, 120, alpha / 2), 1.0f);
                }
                for (size_t idx_r = 0; idx_r < rows.size(); idx_r++) {
                    int c = (int)(idx_r / (size_t)rows_per_col);
                    int r = (int)(idx_r % (size_t)rows_per_col);
                    if (c >= cols) break;
                    float rx = p0.x + 7.0f + c * (col_w + col_gap);
                    float ry = fy + r * row_h;
                    if (ry + rfont_sz > bottom_lim + 2.0f) continue;
                    elide_text_exact(code_font, rfont_sz, buf, sizeof(buf), rows[idx_r].text.c_str(), col_w);
                    ImU32 rcol = rows[idx_r].is_pad ? IM_COL32(245, 165, 85, alpha) : IM_COL32(215, 228, 245, alpha);
                    dl->AddText(code_font, rfont_sz, ImVec2(rx, ry), rcol, buf);
                }
            }

            /* LOD 2: Inline function source body right inside the function card! */
            if (show_body) {
                ensure_body_loaded(st, st.nodes[i]);
                float fy = ty + g_title_sz + g_sub_sz + 8.0f;
                float bottom_lim = p1.y - 6.0f;
                float row_h = g_field_sz + 2.5f;
                dl->AddLine(ImVec2(p0.x + 6.0f, fy - 3.0f), ImVec2(p1.x - 6.0f, fy - 3.0f),
                            IM_COL32(68, 78, 98, alpha), 1.0f);
                size_t drawn = 0;
                for (size_t li = 0; li < st.nodes[i].body_lines.size(); li++) {
                    bool has_more = (li + 1 < st.nodes[i].body_lines.size());
                    if (fy + row_h + (has_more ? row_h : 0.0f) > bottom_lim) break;
                    elide_text_exact(code_font, g_field_sz, buf, sizeof(buf), st.nodes[i].body_lines[li].c_str(), bw - 14.0f);
                    dl->AddText(code_font, g_field_sz, ImVec2(p0.x + 7.0f, fy), IM_COL32(205, 215, 230, alpha), buf);
                    fy += row_h;
                    drawn++;
                }
                if (drawn < st.nodes[i].body_lines.size() && fy + g_field_sz <= bottom_lim) {
                    char mtxt[48];
                    snprintf(mtxt, sizeof(mtxt), "... +%zu more lines", st.nodes[i].body_lines.size() - drawn);
                    dl->AddText(sub_font, g_field_sz, ImVec2(p0.x + 7.0f, fy), IM_COL32(135, 152, 178, alpha), mtxt);
                }
            }
        }
    }

    /* Hover tooltip so truncated labels are always readable immediately */
    if (hovered && hit_node >= 0 && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        const GraphNode &hn = st.nodes[hit_node];
        ImGui::BeginTooltip();
        if (hn.is_struct) {
            const StructRow &sr = st.idx.structs[hn.row_idx];
            char bstr[32];
            viewer_format_bytes(sr.size_bytes, bstr, sizeof(bstr));
            ImGui::TextColored(ImVec4(0.55f, 0.82f, 1.0f, 1.0f), "struct %s", sr.name);
            ImGui::Text("%s (align %u) | %u fields | %s", bstr, sr.align_bytes, sr.field_count, viewer_node_file_base(st, hit_node));
        } else {
            const FuncRow &fr = st.idx.funcs[hn.row_idx];
            ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.45f, 1.0f), "%s", fr.name);
            ImGui::TextDisabled("%s | %d LOC | %d callsites%s",
                                viewer_node_file_base(st, hit_node), hn.loc, hn.callsite_count,
                                hn.is_unused ? " (unused)" : "");
            ImGui::TextUnformatted(fr.signature);
        }
        ImGui::EndTooltip();
    }

    bool clicked = hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                   ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x == 0.0f &&
                   ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).y == 0.0f;
    if (clicked) {
        if (hit_node >= 0) {
            if (io.KeyShift && st.selected_node >= 0) viewer_select_shortest_path(st, st.selected_node, hit_node);
            else viewer_select_node(st, hit_node, false);
        } else if (hit_edge >= 0) {
            st.selected_edge = hit_edge;
            st.selected_node = -1;
            st.selected_sid.clear();
        } else {
            st.selected_node = -1;
            st.selected_edge = -1;
            st.focused_node = -1;
            st.selected_sid.clear();
        }
    }

    dl->PopClipRect();
}
