#include "viewer_state.h"
#include "mc_prof.h"
#include "sdf_renderer.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <unordered_map>

static ImU32 lang_accent_col(LangKind lk, int alpha) {
    switch (lk) {
        case LangKind::Asm:    return IM_COL32(235, 168, 62, alpha);  /* warm amber */
        case LangKind::C:      return IM_COL32(95, 168, 240, alpha);  /* steel blue */
        case LangKind::Cpp:    return IM_COL32(155, 130, 245, alpha); /* periwinkle indigo */
        case LangKind::Python: return IM_COL32(70, 205, 155, alpha);  /* teal emerald */
        case LangKind::CSharp: return IM_COL32(178, 122, 248, alpha); /* vibrant violet */
        case LangKind::Java:   return IM_COL32(238, 120, 82, alpha);  /* terracotta orange */
        default:               return IM_COL32(110, 125, 148, alpha);
    }
}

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
    if (!src || !src[0] || max_px <= 8.0f) { dst[0] = '\0'; return; }
    if (font->CalcTextSizeA(font_sz, FLT_MAX, 0.0f, src).x <= max_px) {
        snprintf(dst, cap, "%s", src);
        return;
    }
    size_t len = strlen(src);
    size_t lo = 0, hi = std::min(len, cap - 3);
    char tmp[256];
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        memcpy(tmp, src, mid);
        memcpy(tmp + mid, "..", 3);
        if (font->CalcTextSizeA(font_sz, FLT_MAX, 0.0f, tmp).x <= max_px) lo = mid;
        else hi = mid - 1;
    }
    if (lo < 1) { dst[0] = '\0'; return; }
    memcpy(dst, src, lo);
    memcpy(dst + lo, "..", 3);
}

static ImFont *pick_font(const ViewerState &st, float target_px) {
    /* Prefer the smallest baked font >= target_px (downscaling crisp glyphs rather than
       upscaling small bitmaps) for smooth, non-blurry zoom scaling without jarring pops. */
    for (int i = 0; i < 5; i++) {
        if (st.fonts[i] && st.font_sizes[i] >= target_px - 0.5f) return st.fonts[i];
    }
    for (int i = 4; i >= 0; i--) {
        if (st.fonts[i]) return st.fonts[i];
    }
    return ImGui::GetFont();
}

static void ensure_body_loaded(const ViewerState &st, GraphNode &n) {
    if (n.body_loaded || n.is_struct) return;
    n.body_loaded = true;
    const FuncRow &fr = st.idx.funcs[n.row_idx];
    if (fr.file_idx >= st.idx.file_count || fr.line == 0 || fr.end_line < fr.line) return;
    McMappedLines ml;
    if (!mc_mmap_open_lines(st.idx.files[fr.file_idx].path, &ml)) return;
    uint32_t lo = fr.line;
    uint32_t hi = std::min(fr.end_line, ml.nlines);
    if (lo <= hi) {
        n.body_lines.reserve(hi - lo + 1);
        for (uint32_t ln = lo; ln <= hi; ln++) {
            McLineView lv = ml.lines[ln - 1];
            n.body_lines.emplace_back(lv.ptr, lv.len);
        }
    }
    mc_mmap_close_lines(&ml);
}

static ImVec2 w2s(const ViewerState &st, ImVec2 origin, float wx, float wy) {
    return ImVec2(origin.x + wx * st.cam.zoom + st.cam.pan_x,
                  origin.y + wy * st.cam.zoom + st.cam.pan_y);
}

static float dist_point_to_seg(ImVec2 p, ImVec2 a, ImVec2 b);

static void curved_edge_ctrl(ImVec2 p0, ImVec2 p1, ImVec2 &c0, ImVec2 &c1, ImVec2 &mid) {
    float dx = p1.x - p0.x, dy = p1.y - p0.y;
    float dist = std::hypot(dx, dy);
    float bend = std::min(90.0f, dist * 0.25f);
    if (std::fabs(dy) >= std::fabs(dx)) {
        c0 = ImVec2(p0.x, p0.y + (dy > 0 ? bend : -bend));
        c1 = ImVec2(p1.x, p1.y + (dy > 0 ? -bend : bend));
    } else {
        c0 = ImVec2(p0.x + (dx > 0 ? bend : -bend), p0.y);
        c1 = ImVec2(p1.x + (dx > 0 ? -bend : bend), p1.y);
    }
    mid = ImVec2(0.125f*p0.x + 0.375f*c0.x + 0.375f*c1.x + 0.125f*p1.x,
                 0.125f*p0.y + 0.375f*c0.y + 0.375f*c1.y + 0.125f*p1.y);
}

static float dist_point_to_curved_edge(ImVec2 p, ImVec2 p0, ImVec2 p1) {
    ImVec2 c0, c1, mid;
    curved_edge_ctrl(p0, p1, c0, c1, mid);
    float best = 1e9f;
    ImVec2 prev = p0;
    const int segs = 10;
    for (int s = 1; s <= segs; s++) {
        float t = (float)s / (float)segs;
        float u = 1.0f - t;
        ImVec2 cur(
            u*u*u*p0.x + 3*u*u*t*c0.x + 3*u*t*t*c1.x + t*t*t*p1.x,
            u*u*u*p0.y + 3*u*u*t*c0.y + 3*u*t*t*c1.y + t*t*t*p1.y
        );
        float d = dist_point_to_seg(p, prev, cur);
        if (d < best) best = d;
        prev = cur;
    }
    return best;
}

static std::string format_note_pill(const std::string &first_note, int count) {
    if (count <= 0) return "";
    std::string label;
    if (first_note.rfind("Explain", 0) == 0) {
        label = "Explain";
    } else if (first_note.rfind("Why is this unused", 0) == 0 || first_note.rfind("Safe to delete", 0) == 0) {
        label = "Unused?";
    } else if (first_note.rfind("Why", 0) == 0) {
        label = "Why?";
    } else if (first_note.rfind("Check for bugs", 0) == 0) {
        label = "Bugs?";
    } else if (first_note.rfind("Can this be simplified", 0) == 0) {
        label = "Refactor";
    } else if (first_note.rfind("Review the recent", 0) == 0) {
        label = "Review";
    } else if (first_note.rfind("Audit this struct", 0) == 0) {
        label = "Race?";
    } else {
        size_t s = first_note.find_first_not_of(" \t\r\n");
        if (s == std::string::npos) {
            label = "Note";
        } else {
            size_t e = first_note.find_first_of("\r\n", s);
            std::string line = (e == std::string::npos) ? first_note.substr(s) : first_note.substr(s, e - s);
            while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.pop_back();
            if (line.size() > 18) line = line.substr(0, 16) + "..";
            label = line;
        }
    }
    if (count > 1) label += " +" + std::to_string(count - 1);
    return label;
}

static void draw_note_pill(ImDrawList *dl, ImFont *font, float font_sz, ImVec2 top_right, const char *label) {
    if (!label || !label[0]) return;
    ImVec2 ts = font->CalcTextSizeA(font_sz, FLT_MAX, 0.0f, label);
    float pw = ts.x + 10.0f;
    float ph = font_sz + 4.0f;
    ImVec2 b0(top_right.x - pw - 4.0f, top_right.y + 4.0f);
    ImVec2 b1(top_right.x - 4.0f, top_right.y + 4.0f + ph);
    dl->AddRectFilled(b0, b1, IM_COL32(250, 202, 68, 248), ph * 0.42f);
    dl->AddRect(b0, b1, IM_COL32(42, 34, 14, 220), ph * 0.42f, 0, 1.0f);
    dl->AddText(font, font_sz, ImVec2(b0.x + 5.0f, b0.y + 1.5f),
                IM_COL32(22, 20, 14, 255), label);
}

static void draw_curved_edge(ImDrawList *dl, ImVec2 p0, ImVec2 p1, ImU32 col, float thick, bool dashed,
                             const char *label, bool show_arrow, const char *note_pill = nullptr,
                             ImFont *pill_font = nullptr, float progress = 1.0f, bool severed = false) {
    float dx = p1.x - p0.x, dy = p1.y - p0.y;
    float dist = std::hypot(dx, dy);
    if (dist < 2.0f || progress <= 0.01f) return;
    progress = std::max(0.0f, std::min(1.0f, progress));

    ImVec2 c0, c1, mid;
    curved_edge_ctrl(p0, p1, c0, c1, mid);

    /* De Casteljau cubic subdivision for sprouting/retracting timeline animation */
    ImVec2 dc0 = c0, dc1 = c1, dp1 = p1;
    if (progress < 0.995f) {
        auto lerpv = [](ImVec2 a, ImVec2 b, float t) {
            return ImVec2(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
        };
        ImVec2 q0 = lerpv(p0, c0, progress);
        ImVec2 q1 = lerpv(c0, c1, progress);
        ImVec2 q2 = lerpv(c1, p1, progress);
        ImVec2 r0 = lerpv(q0, q1, progress);
        ImVec2 r1 = lerpv(q1, q2, progress);
        dc0 = q0;
        dc1 = r0;
        dp1 = lerpv(r0, r1, progress);
    }

    if (dashed) {
        const int segs = 12;
        ImVec2 prev = p0;
        for (int s = 1; s <= segs; s++) {
            float t = (float)s / segs;
            float u = 1.0f - t;
            ImVec2 cur(
                u*u*u*p0.x + 3*u*u*t*dc0.x + 3*u*t*t*dc1.x + t*t*t*dp1.x,
                u*u*u*p0.y + 3*u*u*t*dc0.y + 3*u*t*t*dc1.y + t*t*t*dp1.y
            );
            if ((s & 1) == 1) dl->AddLine(prev, cur, col, thick);
            prev = cur;
        }
    } else {
        dl->AddBezierCubic(p0, dc0, dc1, dp1, col, thick, 14);
    }

    if (progress < 0.96f && progress > 0.04f) {
        /* Crisp triangular arrowhead riding the leading tip along the exact Bezier tangent (dp1 - dc1) */
        draw_arrow_head(dl, dc1, dp1, col, std::max(7.0f, thick * 3.0f));
    }
    if (severed && progress > 0.35f) {
        /* Crisp 'X' sever mark at midpoint for removed connections */
        float xr = std::max(4.5f, thick * 2.2f);
        dl->AddCircleFilled(mid, xr + 2.5f, IM_COL32(20, 14, 16, 225));
        dl->AddLine(ImVec2(mid.x - xr, mid.y - xr), ImVec2(mid.x + xr, mid.y + xr), col, std::max(2.0f, thick));
        dl->AddLine(ImVec2(mid.x - xr, mid.y + xr), ImVec2(mid.x + xr, mid.y - xr), col, std::max(2.0f, thick));
    }

    bool has_note = (note_pill && note_pill[0] && progress > 0.65f);
    if (has_note) {
        dl->AddCircleFilled(mid, 5.5f, IM_COL32(250, 202, 68, 248));
        dl->AddCircle(mid, 5.5f, IM_COL32(24, 20, 12, 255), 0, 1.4f);
        ImFont *pf = pill_font ? pill_font : ImGui::GetFont();
        float psz = std::max(10.0f, ImGui::GetFontSize() * 0.72f);
        ImVec2 ts = pf->CalcTextSizeA(psz, FLT_MAX, 0.0f, note_pill);
        ImVec2 b0(mid.x + 8.0f, mid.y - (psz + 4.0f) * 0.5f);
        ImVec2 b1(b0.x + ts.x + 10.0f, b0.y + psz + 4.0f);
        dl->AddRectFilled(b0, b1, IM_COL32(250, 202, 68, 248), 5.0f);
        dl->AddRect(b0, b1, IM_COL32(42, 34, 14, 220), 5.0f, 0, 1.0f);
        dl->AddText(pf, psz, ImVec2(b0.x + 5.0f, b0.y + 1.5f), IM_COL32(22, 20, 14, 255), note_pill);
    }

    if (show_arrow && progress > 0.55f) {
        ImVec2 tan(c1.x - c0.x + (p1.x - p0.x) * 0.25f, c1.y - c0.y + (p1.y - p0.y) * 0.25f);
        draw_arrow_head(dl, ImVec2(mid.x - tan.x, mid.y - tan.y), mid, col, 7.0f);
        if (label && label[0]) {
            ImVec2 ts = ImGui::CalcTextSize(label);
            ImVec2 lp(mid.x + 8.0f, mid.y + (has_note ? 12.0f : -ts.y * 0.5f));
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

static inline float srgb_to_lin(float c) {
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
static inline float lin_to_srgb(float c) {
    c = std::max(0.0f, std::min(1.0f, c));
    return (c <= 0.0031308f) ? (12.92f * c) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}
static void srgb_to_oklab(float r, float g, float b, float &L, float &a, float &ob) {
    float lr = srgb_to_lin(r), lg = srgb_to_lin(g), lb = srgb_to_lin(b);
    float l = std::cbrtf(0.4122214708f * lr + 0.5363325363f * lg + 0.0514459929f * lb);
    float m = std::cbrtf(0.2119034982f * lr + 0.6806995451f * lg + 0.1073969566f * lb);
    float s = std::cbrtf(0.0883024619f * lr + 0.2817188376f * lg + 0.6299787005f * lb);
    L  = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
    a  = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
    ob = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
}
static ImU32 oklab_lerp_col(int r0, int g0, int b0, int r1, int g1, int b1, float t, int alpha, float scale_rgb = 1.0f) {
    t = std::max(0.0f, std::min(1.0f, t));
    float L0, a0, b0o, L1, a1, b1o;
    srgb_to_oklab(r0 / 255.0f, g0 / 255.0f, b0 / 255.0f, L0, a0, b0o);
    srgb_to_oklab(r1 / 255.0f, g1 / 255.0f, b1 / 255.0f, L1, a1, b1o);
    float L  = L0  + (L1  - L0)  * t;
    float a  = a0  + (a1  - a0)  * t;
    float ob = b0o + (b1o - b0o) * t;
    float l_ = L + 0.3963377774f * a + 0.2158037573f * ob;
    float m_ = L - 0.1055613458f * a - 0.0638541728f * ob;
    float s_ = L - 0.0894841775f * a - 1.2914855480f * ob;
    float l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
    float lr = +4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
    float lg = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
    float lb = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
    int rr = (int)(lin_to_srgb(lr) * 255.0f * scale_rgb + 0.5f);
    int gg = (int)(lin_to_srgb(lg) * 255.0f * scale_rgb + 0.5f);
    int bb = (int)(lin_to_srgb(lb) * 255.0f * scale_rgb + 0.5f);
    rr = std::max(0, std::min(255, rr));
    gg = std::max(0, std::min(255, gg));
    bb = std::max(0, std::min(255, bb));
    return IM_COL32(rr, gg, bb, std::max(0, std::min(255, alpha)));
}

void viewer_draw_canvas(ViewerState &st) {
    MC_PROF_SCOPE("canvas_total");
    ImVec2 origin = ImGui::GetCursorScreenPos();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x < 10.0f || avail.y < 10.0f) return;
    st.last_canvas_w = avail.x;
    st.last_canvas_h = avail.y;

    ImGui::InvisibleButton("##canvas", avail, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
    bool raw_hovered = ImGui::IsItemHovered();
    ImGuiIO &io = ImGui::GetIO();
    ImVec2 clip_max(origin.x + avail.x, origin.y + avail.y);

    bool tl_active = st.timeline.open && st.git_history.ready && !st.git_history.commits.empty();
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) st.timeline.scrubbing = false;
    float tl_bx0 = origin.x + 12.0f, tl_bx1 = clip_max.x - 12.0f;
    float tl_by1 = clip_max.y - 10.0f, tl_by0 = tl_by1 - 70.0f;
    bool over_tl_bar = tl_active && (tl_bx1 - tl_bx0 >= 280.0f) &&
                       io.MousePos.x >= tl_bx0 && io.MousePos.x <= tl_bx1 &&
                       io.MousePos.y >= tl_by0 && io.MousePos.y <= tl_by1;
    if (over_tl_bar && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (io.MousePos.y >= tl_by0 + 23.0f) st.timeline.scrubbing = true;
    }
    bool hovered = raw_hovered && !over_tl_bar && !st.timeline.scrubbing;

    /* Smooth cursor-anchored zoom (wide range 0.2% .. 300% for mega-repos) */
    if (hovered && io.MouseWheel != 0.0f) {
        float factor = std::pow(1.16f, io.MouseWheel);
        st.cam.target_zoom = std::max(0.002f, std::min(3.0f, st.cam.target_zoom * factor));
        st.cam.anchor_sx = io.MousePos.x - origin.x;
        st.cam.anchor_sy = io.MousePos.y - origin.y;
        st.cam.easing = true;
    }
    if (st.cam.easing) {
        float old_z = st.cam.zoom;
        float new_z = old_z + (st.cam.target_zoom - old_z) * std::min(1.0f, io.DeltaTime * 18.0f);
        if (std::fabs(new_z - st.cam.target_zoom) < 0.0002f) {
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
    dl->PushClipRect(origin, clip_max, true);
    dl->AddRectFilled(origin, clip_max, IM_COL32(16, 18, 24, 255));
    const bool use_sdf = st.use_sdf_rects && sdf_renderer_available();

    char buf[192];

    /* Build per-frame verb/custom-text note pills for nodes, containers, files, and edges */
    struct NoteMeta { int count = 0; std::string first_note; };
    std::vector<NoteMeta> node_notes(st.nodes.size());
    std::vector<NoteMeta> container_notes(st.containers.size());
    std::unordered_map<uint32_t, NoteMeta> direct_file_notes;
    std::unordered_map<int, NoteMeta> edge_notes;
    {
        MC_PROF_SCOPE("canvas_note_maps");
        for (const auto &an : st.annotations) {
        if (an.edge_idx >= 0) {
            auto &em = edge_notes[an.edge_idx];
            if (em.count == 0) em.first_note = an.note;
            em.count++;
        }
        if (an.file_idx != INDEX_INVALID_IDX && an.file_idx < st.idx.file_count) {
            auto &fm = direct_file_notes[an.file_idx];
            if (fm.count == 0) fm.first_note = an.note;
            fm.count++;
            for (size_t ci = 0; ci < st.containers.size(); ci++) {
                if (!st.containers[ci].is_struct_container && st.containers[ci].id == an.file_idx) {
                    if (container_notes[ci].count == 0) container_notes[ci].first_note = an.note;
                    container_notes[ci].count++;
                    break;
                }
            }
            continue;
        }
        int ni = -1;
        if (an.fn_idx < st.func_to_node.size() && st.func_to_node[an.fn_idx] >= 0)
            ni = st.func_to_node[an.fn_idx];
        else if (an.struct_idx < st.struct_to_node.size() && st.struct_to_node[an.struct_idx] >= 0)
            ni = st.struct_to_node[an.struct_idx];
        if (ni >= 0 && ni < (int)node_notes.size()) {
            if (node_notes[ni].count == 0) node_notes[ni].first_note = an.note;
            node_notes[ni].count++;
            uint32_t gid = st.nodes[ni].group_id;
            for (size_t ci = 0; ci < st.containers.size(); ci++) {
                if (st.containers[ci].id == gid) {
                    if (container_notes[ci].count == 0) container_notes[ci].first_note = an.note;
                    container_notes[ci].count++;
                    break;
                }
            }
        }
    }
    }

    auto zoom_to_container = [&](int ci) {
        if (ci < 0 || ci >= (int)st.containers.size()) return;
        viewer_nav_record_before_move(st);
        const auto &c = st.containers[ci];
        float gw = std::max(1.0f, c.x1 - c.x0);
        float gh = std::max(1.0f, c.y1 - c.y0);
        float z = std::min((avail.x - 80.0f) / gw, (avail.y - 80.0f) / gh);
        z = std::max(0.42f, std::min(1.1f, z));
        st.cam.zoom = st.cam.target_zoom = z;
        st.cam.easing = false;
        st.cam.pan_x = avail.x * 0.5f - (c.x0 + c.x1) * 0.5f * z;
        st.cam.pan_y = avail.y * 0.5f - (c.y0 + c.y1) * 0.5f * z;
        viewer_nav_record_after_move(st);
    };

    auto draw_canvas_context_menu = [&]() {
        if (!ImGui::BeginPopup("##canvas_ctx")) return;
        char tl_buf[512];
        auto with_tl = [&](const char *msg) -> const char * {
            if (st.timeline.open && st.git_history.ready && !st.git_history.commits.empty()) {
                int nc = (int)st.git_history.commits.size();
                int cur = std::max(0, std::min(nc - 1, st.timeline.cursor));
                if (st.timeline.range_anchor >= 0 && st.timeline.range_anchor < nc && st.timeline.range_anchor != cur) {
                    int lo = std::min(cur, st.timeline.range_anchor);
                    int hi = std::max(cur, st.timeline.range_anchor);
                    snprintf(tl_buf, sizeof(tl_buf), "[commits %s..%s] %s",
                             st.git_history.commits[hi].short_hash.c_str(),
                             st.git_history.commits[lo].short_hash.c_str(), msg);
                } else {
                    snprintf(tl_buf, sizeof(tl_buf), "[commit %s] %s",
                             st.git_history.commits[cur].short_hash.c_str(), msg);
                }
                return tl_buf;
            }
            return msg;
        };
        if (st.ctx_node >= 0 && st.ctx_node < (int)st.nodes.size()) {
            const GraphNode &cn = st.nodes[st.ctx_node];
            if (cn.is_struct)
                ImGui::TextColored(ImVec4(0.55f, 0.82f, 1.0f, 1.0f), "struct %s", viewer_node_name(st, st.ctx_node));
            else
                ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.45f, 1.0f), "%s()", viewer_node_name(st, st.ctx_node));
            ImGui::Separator();

            if (ImGui::MenuItem("Explain")) {
                viewer_add_note(st, st.ctx_node, -1, INDEX_INVALID_IDX,
                                with_tl(cn.is_struct ? "Explain how this is structured and used."
                                                     : "Explain what this function does and why."));
            }
            if (ImGui::MenuItem("Why?")) {
                viewer_add_note(st, st.ctx_node, -1, INDEX_INVALID_IDX,
                                with_tl(cn.is_struct ? "Why does this exist / why is it designed this way?"
                                                     : "Why is this function called / implemented this way?"));
            }
            if (ImGui::MenuItem("Bugs / Edge cases")) {
                viewer_add_note(st, st.ctx_node, -1, INDEX_INVALID_IDX,
                                with_tl("Check for bugs, memory/resource leaks, UB, or missed edge cases here."));
            }
            if (ImGui::MenuItem("Simplify / Refactor")) {
                viewer_add_note(st, st.ctx_node, -1, INDEX_INVALID_IDX,
                                with_tl("Can this be simplified, decomposed, or refactored more cleanly?"));
            }
            if (cn.is_unused && ImGui::MenuItem("Why unused? / Safe to delete?")) {
                viewer_add_note(st, st.ctx_node, -1, INDEX_INVALID_IDX,
                                with_tl("Why is this unused, and is it safe to delete or is it dead/missing wiring?"));
            }
            if (((size_t)st.ctx_node < st.node_changed.size() && st.node_changed[st.ctx_node]) ||
                (st.timeline.open && st.timeline.node_deltas_ready &&
                 (size_t)st.ctx_node < st.timeline.node_deltas.size() && st.timeline.node_deltas[st.ctx_node].status != 0)) {
                if (ImGui::MenuItem("Review diff")) {
                    viewer_add_note(st, st.ctx_node, -1, INDEX_INVALID_IDX,
                                    with_tl("Review the changes here for bugs or unintended side effects."));
                }
            }
            if (cn.mt_hazard && ImGui::MenuItem("Audit race")) {
                viewer_add_note(st, st.ctx_node, -1, INDEX_INVALID_IDX,
                                with_tl("Audit this struct for multithreading data races or missing lock protection."));
            }
            if (ImGui::MenuItem("Custom Note...")) {
                viewer_open_note_popup(st, st.ctx_node, -1);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Select & Focus")) {
                viewer_select_node(st, st.ctx_node, false);
            }
            if (st.ctx_container >= 0 && ImGui::MenuItem("Zoom In")) {
                zoom_to_container(st.ctx_container);
            }
            if (!cn.is_struct && ImGui::MenuItem("Trace Codepath")) {
                viewer_nav_record_before_move(st);
                st.codepath_root_fn = cn.row_idx;
                st.view_mode = ViewMode::Codepath;
                viewer_build_layout(st);
                viewer_fit_view(st, avail.x, avail.y);
                viewer_nav_record_after_move(st);
            }
            if (ImGui::MenuItem(viewer_is_pinned(st, st.ctx_node) ? "Unpin" : "Pin")) {
                viewer_toggle_pin(st, st.ctx_node);
            }

            bool has_any = (node_notes[st.ctx_node].count > 0);
            if (!has_any) {
                for (int ei : st.node_adj_edges[st.ctx_node]) {
                    if (edge_notes.count((int)st.agg_edges[ei].first_edge_idx) > 0) { has_any = true; break; }
                }
            }
            if (has_any) {
                ImGui::Separator();
                if (ImGui::MenuItem("Clear Notes (+ edges)")) {
                    viewer_clear_node_notes(st, st.ctx_node);
                }
            }
        } else if (st.ctx_file != INDEX_INVALID_IDX && st.ctx_file < st.idx.file_count) {
            const char *fp = st.idx.files[st.ctx_file].sid;
            if (strncmp(fp, "file:", 5) == 0 && fp[5]) fp += 5;
            ImGui::TextColored(ImVec4(0.62f, 0.85f, 1.0f, 1.0f), "File: %s", fp);
            ImGui::Separator();
            if (ImGui::MenuItem("Explain Module")) {
                viewer_add_note(st, -1, -1, INDEX_INVALID_IDX,
                                with_tl("Explain this file/module's role and architecture."), st.ctx_file);
            }
            if (ImGui::MenuItem("Why?")) {
                viewer_add_note(st, -1, -1, INDEX_INVALID_IDX,
                                with_tl("Why does this file/module exist and how does it fit into the project?"), st.ctx_file);
            }
            if (ImGui::MenuItem("Simplify / Refactor")) {
                viewer_add_note(st, -1, -1, INDEX_INVALID_IDX,
                                with_tl("Can this be simplified, decomposed, or refactored more cleanly?"), st.ctx_file);
            }
            if (((st.ctx_file < st.file_changed.size() && st.file_changed[st.ctx_file]) ||
                 (st.timeline.open && st.ctx_file < st.timeline.file_touched.size() && st.timeline.file_touched[st.ctx_file])) &&
                ImGui::MenuItem("Review diff")) {
                viewer_add_note(st, -1, -1, INDEX_INVALID_IDX,
                                with_tl("Review the changes here for bugs or unintended side effects."), st.ctx_file);
            }
            if (ImGui::MenuItem("Custom Note...")) {
                viewer_open_note_popup(st, -1, -1, INDEX_INVALID_IDX, st.ctx_file);
            }
            if (st.ctx_container >= 0) {
                ImGui::Separator();
                if (ImGui::MenuItem("Zoom In")) {
                    zoom_to_container(st.ctx_container);
                }
            }
            bool has_fnotes = (direct_file_notes.count(st.ctx_file) > 0) ||
                              (st.ctx_container >= 0 && st.ctx_container < (int)container_notes.size() &&
                               container_notes[st.ctx_container].count > 0);
            if (has_fnotes) {
                ImGui::Separator();
                if (ImGui::MenuItem("Clear File Notes (+ contents)")) {
                    viewer_clear_file_notes(st, st.ctx_file);
                }
            }
        } else if (st.ctx_edge >= 0 && (uint32_t)st.ctx_edge < st.idx.edge_count) {
            const EdgeRow &ed = st.idx.edges[st.ctx_edge];
            const char *from_fn = (ed.from_fn < st.idx.function_count) ? st.idx.funcs[ed.from_fn].name : "?";
            ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.35f, 1.0f), "%s: %s -> %s",
                               edge_kind_name(ed.kind), from_fn, ed.target_name);
            ImGui::Separator();
            if (ImGui::MenuItem("Explain")) {
                viewer_add_note(st, -1, st.ctx_edge, INDEX_INVALID_IDX,
                                with_tl("Explain this interaction and why it happens here."));
            }
            if (ImGui::MenuItem("Why?")) {
                viewer_add_note(st, -1, st.ctx_edge, INDEX_INVALID_IDX,
                                with_tl("Why did this call/access change or happen here?"));
            }
            if (ImGui::MenuItem("Custom Note...")) {
                viewer_open_note_popup(st, -1, st.ctx_edge);
            }
            if (edge_notes.count(st.ctx_edge) > 0) {
                ImGui::Separator();
                if (ImGui::MenuItem("Clear Edge Notes")) {
                    st.annotations.erase(
                        std::remove_if(st.annotations.begin(), st.annotations.end(),
                                       [&](const Annotation &an) { return an.edge_idx == st.ctx_edge; }),
                        st.annotations.end());
                    viewer_rebuild_prompt(st);
                }
            }
        }
        ImGui::EndPopup();
    };

    /* Smooth sub-linear zoom typography (no sudden size drop at 0.30 macro->detail, no oversized ballooning) */
    const bool is_codepath = (st.view_mode == ViewMode::Codepath);
    const bool macro_cards = (!is_codepath && st.cam.zoom < 0.30f && st.focused_node < 0);
    const int lod = (st.cam.zoom < 0.30f) ? 0 : (st.cam.zoom < 0.42f) ? 1 : 2;
    const float z_t = std::sqrt(std::max(0.0f, st.cam.zoom));
    const float fs = viewer_ui_scale(st);
    const float g_hdr_sz   = std::max(12.0f * fs, std::min(30.0f * fs, (10.5f + 8.0f * z_t) * fs));
    const float g_title_sz = std::max(11.5f * fs, std::min(28.0f * fs, (10.5f + 6.0f * z_t) * fs));
    const float g_sub_sz   = std::max(10.0f * fs, std::min(22.0f * fs, (9.5f  + 3.8f * z_t) * fs));
    const float g_field_sz = std::max(10.0f * fs, std::min(22.0f * fs, (9.8f  + 3.5f * z_t) * fs));
    ImFont *sub_font   = pick_font(st, g_sub_sz);
    ImFont *code_font  = st.code_font ? st.code_font : sub_font;

    /* Helper: draw clickable XML <see cref="..."/> pills right inside the main viewport! */
    auto draw_see_pills = [&](ImVec2 start, float max_w, float max_y, int doc_ni, int alpha, int &out_hit_see) -> float {
        if (doc_ni < 0 || doc_ni >= (int)st.nodes.size()) return start.y;
        const auto &refs = st.nodes[doc_ni].doc_refs;
        if (refs.empty()) return start.y;
        float psz = 9.5f * fs;
        ImFont *pf = pick_font(st, psz);
        float ph = psz + 5.0f * fs;
        if (start.y + ph > max_y) return start.y;
        float cx = start.x, cy = start.y;
        bool drew_any = false;
        ImVec2 lbl_sz = pf->CalcTextSizeA(psz, FLT_MAX, 0.0f, "See:");
        for (size_t ri = 0; ri < refs.size(); ri++) {
            int tni = viewer_find_symbol_node(st, refs[ri].c_str());
            if (tni < 0) continue;
            if (!drew_any) {
                dl->AddText(pf, psz, ImVec2(cx, cy + 2.0f), IM_COL32(138, 178, 198, std::min(220, alpha)), "See:");
                cx += lbl_sz.x + 5.0f;
                drew_any = true;
            }
            ImVec2 ts = pf->CalcTextSizeA(psz, FLT_MAX, 0.0f, refs[ri].c_str());
            float pw = std::min(max_w - 8.0f, ts.x + 10.0f);
            if (cx + pw > start.x + max_w && cx > start.x + lbl_sz.x + 6.0f) {
                cx = start.x;
                cy += ph + 3.0f;
                if (cy + ph > max_y) break;
            }
            ImVec2 b0(cx, cy), b1(cx + pw, cy + ph);
            bool hov_p = hovered && io.MousePos.x >= b0.x && io.MousePos.x <= b1.x &&
                         io.MousePos.y >= b0.y && io.MousePos.y <= b1.y;
            if (hov_p) {
                out_hit_see = tni;
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            }
            dl->AddRectFilled(b0, b1, hov_p ? IM_COL32(52, 114, 172, 245) : IM_COL32(30, 56, 86, std::min(225, alpha)), 4.0f);
            dl->AddRect(b0, b1, hov_p ? IM_COL32(142, 212, 255, 255) : IM_COL32(78, 134, 188, std::min(210, alpha)), 4.0f, 0, 1.0f);
            elide_text_exact(pf, psz, buf, sizeof(buf), refs[ri].c_str(), pw - 8.0f);
            dl->AddText(pf, psz, ImVec2(b0.x + 5.0f, b0.y + 2.0f),
                        hov_p ? IM_COL32(255, 255, 255, 255) : IM_COL32(178, 224, 255, std::min(245, alpha + 15)), buf);
            cx += pw + 4.0f;
        }
        return drew_any ? (cy + ph + 3.0f) : start.y;
    };

    /* Helper: render rich tooltip for a target node (used by See-also links & node hover) */
    auto draw_node_tooltip = [&](int ni, const char *see_prefix) {
        if (ni < 0 || ni >= (int)st.nodes.size()) return;
        const GraphNode &hn = st.nodes[ni];
        ImGui::BeginTooltip();
        if (see_prefix && see_prefix[0]) {
            ImGui::TextDisabled("%s", see_prefix);
        }
        if (hn.is_struct) {
            const StructRow &sr = st.idx.structs[hn.row_idx];
            char bstr[32];
            viewer_format_bytes(sr.size_bytes, bstr, sizeof(bstr));
            ImGui::TextColored(ImVec4(0.55f, 0.82f, 1.0f, 1.0f), "struct %s", sr.name);
            ImGui::Text("%s (align %u) | %u fields | %s", bstr, sr.align_bytes, sr.field_count, viewer_node_file_base(st, ni));
        } else {
            const FuncRow &fr = st.idx.funcs[hn.row_idx];
            ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.45f, 1.0f), "%s", fr.name);
            ImGui::TextDisabled("%s | %d LOC | %d callsites%s",
                                viewer_node_file_base(st, ni), hn.loc, hn.callsite_count,
                                hn.is_unused ? " (unused)" : "");
            ImGui::TextUnformatted(fr.signature);
        }
        const std::string &doc = viewer_node_doc_comment(st, ni);
        if (!doc.empty()) {
            ImGui::Separator();
            ImGui::PushTextWrapPos(380.0f * fs);
            ImGui::TextColored(ImVec4(0.68f, 0.86f, 0.78f, 1.0f), "%s", doc.c_str());
            ImGui::PopTextWrapPos();
        }
        if (hn.mt_hazard && !hn.mt_threads.empty()) {
            std::string tl;
            for (size_t ti = 0; ti < hn.mt_threads.size(); ti++) {
                if (ti > 0) tl += ", ";
                tl += hn.mt_threads[ti];
            }
            ImGui::TextColored(ImVec4(0.98f, 0.58f, 0.36f, 1.0f), "[MT] Unlocked mutation across threads: %s", tl.c_str());
        }
        if ((size_t)ni < st.node_changed.size() && st.node_changed[ni]) {
            ImGui::TextColored(ImVec4(0.45f, 0.92f, 0.58f, 1.0f), "[MOD] Modified vs git HEAD");
        }
        if (st.timeline.open && st.git_history.ready && !st.git_history.commits.empty() &&
            st.timeline.node_deltas_ready && (size_t)ni < st.timeline.node_deltas.size() &&
            st.timeline.node_deltas[ni].status != 0) {
            const auto &nd = st.timeline.node_deltas[ni];
            const char *st_lbl = (nd.status == 2) ? "Added" : (nd.status == 3 ? "Deleted" : "Modified");
            int cur = std::max(0, std::min((int)st.git_history.commits.size() - 1, st.timeline.cursor));
            const auto &cm = st.git_history.commits[cur];
            const char *anm = (cm.author_idx >= 0 && cm.author_idx < (int)st.git_history.authors.size())
                            ? st.git_history.authors[cm.author_idx].name.c_str() : "";
            ImVec4 tcol = (nd.status == 2 || (nd.added > 0 && nd.deleted == 0))
                        ? ImVec4(0.32f, 0.92f, 0.56f, 1.0f)
                        : (nd.status == 3 || (nd.deleted > 0 && nd.added == 0))
                        ? ImVec4(0.95f, 0.38f, 0.42f, 1.0f)
                        : ImVec4(0.96f, 0.80f, 0.36f, 1.0f);
            if (st.timeline.range_anchor >= 0 && st.timeline.range_anchor != cur) {
                int span = std::abs(st.timeline.range_anchor - cur) + 1;
                if (nd.added > 0 || nd.deleted > 0)
                    ImGui::TextColored(tcol, "Timeline range (%d commits, %s): +%d / -%d", span, st_lbl, nd.added, nd.deleted);
                else
                    ImGui::TextColored(tcol, "Timeline range (%d commits, %s)", span, st_lbl);
            } else {
                if (nd.added > 0 || nd.deleted > 0)
                    ImGui::TextColored(tcol, "Commit %s (%s): +%d / -%d%s%s",
                                       cm.short_hash.c_str(), st_lbl, nd.added, nd.deleted,
                                       anm[0] ? " by " : "", anm);
                else
                    ImGui::TextColored(tcol, "Commit %s (%s)%s%s",
                                       cm.short_hash.c_str(), st_lbl,
                                       anm[0] ? " by " : "", anm);
            }
        }
        if (ni < (int)node_notes.size() && node_notes[ni].count > 0) {
            std::string pill = format_note_pill(node_notes[ni].first_note, node_notes[ni].count);
            ImGui::TextColored(ImVec4(0.98f, 0.80f, 0.28f, 1.0f), "Note: %s (%d total)",
                               pill.c_str(), node_notes[ni].count);
        }
        ImGui::EndTooltip();
    };

    auto container_file_idx = [&](const ContainerBox &c) -> uint32_t {
        if (!c.is_struct_container && c.id < st.idx.file_count) return c.id;
        if (c.is_struct_container && c.id < st.idx.struct_count) return st.idx.structs[c.id].file_idx;
        return INDEX_INVALID_IDX;
    };
    auto active_file_stats = [&](uint32_t fid) -> const FileHistoryStats * {
        if (!st.git_history.ready || fid >= st.idx.file_count) return nullptr;
        if (tl_active && fid < st.timeline.file_stats.size()) return &st.timeline.file_stats[fid];
        if (fid < st.git_history.file_stats.size()) return &st.git_history.file_stats[fid];
        return nullptr;
    };

    /* Helper: compute container fill & border color for the active ColorLens (respects timeline time!) */
    auto compute_container_lens_colors = [&](const ContainerBox &c, bool is_hov, bool c_mod, int alpha,
                                             ImU32 &out_fill, ImU32 &out_border) {
        LangKind clk = viewer_container_lang(st, c);
        uint32_t fid = container_file_idx(c);
        const FileHistoryStats *hs = active_file_stats(fid);

        if (st.color_lens == ColorLens::ActivityHeat && hs) {
            out_fill   = viewer_heat_fill_col(hs->heat_score, alpha);
            out_border = is_hov ? IM_COL32(255, 235, 160, 255) : viewer_heat_border_col(hs->heat_score, alpha);
            return;
        }
        if (st.color_lens == ColorLens::AgeSediment && hs) {
            out_fill   = viewer_age_fill_col(hs->recency_score, alpha);
            out_border = is_hov ? IM_COL32(255, 240, 175, 255) : viewer_age_border_col(hs->recency_score, alpha);
            return;
        }
        if (st.color_lens == ColorLens::BlameAuthor && hs) {
            out_fill   = viewer_author_fill_col(hs->dominant_author, st.git_history, alpha);
            out_border = is_hov ? IM_COL32(255, 255, 255, 255) : viewer_author_border_col(hs->dominant_author, st.git_history, alpha);
            return;
        }
        if (st.color_lens == ColorLens::DiffStatus) {
            int add_n = 0, del_n = 0;
            char st_ch = 0;
            if (tl_active && fid < st.timeline.file_deltas.size()) {
                const auto &td = st.timeline.file_deltas[fid];
                add_n = td.added;
                del_n = td.deleted;
                st_ch = td.status;
            } else {
                uint8_t dk = (!c.is_struct_container && c.id < st.file_changed.size()) ? st.file_changed[c.id]
                           : (c.is_struct_container && c.id < st.struct_to_node.size() && st.struct_to_node[c.id] >= 0 &&
                              (size_t)st.struct_to_node[c.id] < st.node_changed.size() ? st.node_changed[st.struct_to_node[c.id]] : 0);
                if (dk == (uint8_t)DiffKind::Added) st_ch = 'A';
                else if (c_mod || dk == (uint8_t)DiffKind::Modified) st_ch = 'M';
                if (fid < st.file_line_diffs.size()) {
                    add_n = (int)st.file_line_diffs[fid].added_lines.size();
                    del_n = (int)st.file_line_diffs[fid].del_at_lines.size();
                }
            }
            if (st_ch != 0 || add_n > 0 || del_n > 0) {
                /* Oklab red (deletions) <-> emerald green (additions) blend! */
                float ratio = 0.5f;
                if (add_n + del_n > 0) ratio = (float)add_n / (float)(add_n + del_n);
                else if (st_ch == 'A') ratio = 1.0f;
                else if (st_ch == 'D') ratio = 0.0f;
                float intensity = std::min(1.0f, 0.42f + 0.14f * (float)std::log2(1.0 + (double)(add_n + del_n)));
                float fill_scale = is_hov ? std::min(0.72f, intensity * 0.65f + 0.15f) : (intensity * 0.48f);
                out_fill   = oklab_lerp_col(224, 54, 62, 36, 204, 112, ratio, alpha, fill_scale);
                out_border = is_hov ? IM_COL32(255, 250, 220, 255)
                                    : oklab_lerp_col(245, 76, 82, 62, 236, 138, ratio, alpha, 1.0f);
            } else {
                int dim_a = tl_active ? std::min(alpha, 34) : std::min(alpha, 135);
                out_fill   = is_hov ? IM_COL32(36, 40, 50, alpha) : IM_COL32(18, 21, 28, dim_a);
                out_border = is_hov ? IM_COL32(110, 130, 165, 220) : IM_COL32(48, 54, 68, dim_a);
            }
            return;
        }
        if (st.color_lens == ColorLens::Language && clk != LangKind::Unknown) {
            ImU32 lc = lang_accent_col(clk, alpha);
            int r = (lc >> IM_COL32_R_SHIFT) & 0xFF;
            int g = (lc >> IM_COL32_G_SHIFT) & 0xFF;
            int b = (lc >> IM_COL32_B_SHIFT) & 0xFF;
            out_fill   = IM_COL32(18 + r / 5, 18 + g / 5, 22 + b / 5, alpha);
            out_border = is_hov ? IM_COL32(255, 255, 255, 255) : lc;
            return;
        }
        /* Default Role lens */
        bool is_entry_file = ((st.view_mode == ViewMode::FileTU || st.view_mode == ViewMode::Buoyancy) &&
                              c.has_entry && !c.is_header && !c.is_struct_container);
        out_fill = (c.is_header || c.is_struct_container)
            ? (is_hov ? IM_COL32(40, 60, 92, alpha) : IM_COL32(28, 41, 64, alpha))
            : (is_entry_file
                ? (is_hov ? IM_COL32(34, 68, 54, alpha) : IM_COL32(24, 48, 39, alpha))
                : (is_hov ? IM_COL32(40, 48, 66, alpha) : IM_COL32(25, 31, 45, alpha)));
        out_border = is_hov ? IM_COL32(130, 205, 255, 255)
                     : (is_entry_file ? IM_COL32(88, 205, 138, alpha)
                     : ((c.is_header || c.is_struct_container) ? IM_COL32(85, 142, 215, alpha) : IM_COL32(68, 84, 114, alpha)));
    };

    /* Helper: draw compact lens legend pill at bottom-left of canvas */
    auto draw_lens_legend = [&]() {
        if (st.color_lens == ColorLens::Role) return;
        float tsz = 11.5f * fs;
        float ssz = 10.5f * fs;
        ImFont *lf = pick_font(st, tsz);
        float lh = tsz + 10.0f * fs;
        float lx = origin.x + 12.0f * fs;
        float ly = clip_max.y - lh - 12.0f * fs;
        if (st.color_lens == ColorLens::ActivityHeat || st.color_lens == ColorLens::AgeSediment) {
            bool is_heat = (st.color_lens == ColorLens::ActivityHeat);
            const char *title = is_heat ? "Heat:" : "Age:";
            const char *lo_s  = is_heat ? "Cold" : "Ancient";
            const char *hi_s  = is_heat ? "Hot"  : "Recent";
            float tw = lf->CalcTextSizeA(tsz, FLT_MAX, 0.0f, title).x;
            float low = lf->CalcTextSizeA(ssz, FLT_MAX, 0.0f, lo_s).x;
            float hiw = lf->CalcTextSizeA(ssz, FLT_MAX, 0.0f, hi_s).x;
            float pad = 7.0f * fs, gap = 6.0f * fs, bar_w = 88.0f * fs;
            float bw = pad + tw + gap + low + gap + bar_w + gap + hiw + pad;
            dl->AddRectFilled(ImVec2(lx, ly), ImVec2(lx + bw, ly + lh), IM_COL32(16, 18, 24, 232), 4.0f * fs);
            dl->AddRect(ImVec2(lx, ly), ImVec2(lx + bw, ly + lh), IM_COL32(64, 74, 98, 200), 4.0f * fs, 0, 1.0f);
            float cx = lx + pad;
            dl->AddText(lf, tsz, ImVec2(cx, ly + (lh - tsz) * 0.5f), IM_COL32(215, 224, 238, 245), title);
            cx += tw + gap;
            dl->AddText(lf, ssz, ImVec2(cx, ly + (lh - ssz) * 0.5f), IM_COL32(145, 165, 195, 230), lo_s);
            cx += low + gap;
            float gx0 = cx, gx1 = cx + bar_w;
            int steps = 12;
            float sw = (gx1 - gx0) / (float)steps;
            for (int k = 0; k < steps; k++) {
                float t = (float)k / (float)(steps - 1);
                ImU32 sc = is_heat ? viewer_heat_border_col(t, 240) : viewer_age_border_col(t, 240);
                dl->AddRectFilled(ImVec2(gx0 + k * sw, ly + 5.0f * fs), ImVec2(gx0 + (k + 1) * sw + 0.5f, ly + lh - 5.0f * fs), sc);
            }
            dl->AddText(lf, ssz, ImVec2(gx1 + gap, ly + (lh - ssz) * 0.5f), IM_COL32(240, 210, 145, 240), hi_s);
        } else {
            char ltxt[128];
            snprintf(ltxt, sizeof(ltxt), "Lens: %s%s", viewer_lens_name(st.color_lens),
                     st.git_history.shallow_clone ? " (shallow clone: 1 commit)" : "");
            ImVec2 ts = lf->CalcTextSizeA(tsz, FLT_MAX, 0.0f, ltxt);
            dl->AddRectFilled(ImVec2(lx, ly), ImVec2(lx + ts.x + 16.0f * fs, ly + lh), IM_COL32(16, 18, 24, 232), 4.0f * fs);
            dl->AddRect(ImVec2(lx, ly), ImVec2(lx + ts.x + 16.0f * fs, ly + lh), IM_COL32(64, 74, 98, 200), 4.0f * fs, 0, 1.0f);
            dl->AddText(lf, tsz, ImVec2(lx + 8.0f * fs, ly + (lh - tsz) * 0.5f), IM_COL32(215, 224, 238, 245), ltxt);
        }
    };

    /* Phase 3: Tick anchored timeline scrubber state, time-sliced stats & floating +/- HP markers */
    st.timeline.animating = false;
    if (tl_active) {
        int nc = (int)st.git_history.commits.size();
        st.timeline.cursor = std::max(0, std::min(nc - 1, st.timeline.cursor));
        if (st.timeline.playing) {
            st.timeline.play_accum += io.DeltaTime * st.timeline.play_speed;
            while (st.timeline.play_accum >= 1.0f) {
                st.timeline.play_accum -= 1.0f;
                if (st.timeline.cursor > 0) st.timeline.cursor--;
                else { st.timeline.playing = false; break; }
            }
        }
        size_t nf = st.idx.file_count;
        if (st.timeline.file_alpha.size() != nf) {
            st.timeline.file_alpha.assign(nf, 1.0f);
            st.timeline.file_flash.assign(nf, 0.0f);
            st.timeline.file_alive.assign(nf, 1);
            st.timeline.file_touched.assign(nf, 0);
            st.timeline.file_deltas.assign(nf, TimelineFileDelta{});
            st.timeline.last_cursor = -1;
            st.timeline.last_range_anchor = -1;
            st.timeline.floaters.clear();
        }
        if (st.timeline.cursor != st.timeline.last_cursor || st.timeline.range_anchor != st.timeline.last_range_anchor) {
            bool had_prev = (st.timeline.last_cursor >= 0);
            bool cursor_moved = (st.timeline.cursor != st.timeline.last_cursor);
            st.timeline.last_cursor = st.timeline.cursor;
            st.timeline.last_range_anchor = st.timeline.range_anchor;
            const auto &cm = st.git_history.commits[st.timeline.cursor];
            viewer_compute_timeline_stats(st, st.timeline.cursor, st.timeline.file_stats);
            st.timeline.file_touched.assign(nf, 0);
            st.timeline.file_deltas.assign(nf, TimelineFileDelta{});
            for (size_t fi = 0; fi < nf; fi++) {
                int64_t ft = (fi < st.git_history.file_stats.size()) ? st.git_history.file_stats[fi].first_touch_ts : 0;
                st.timeline.file_alive[fi] = (ft == 0) ? (st.timeline.cursor == 0 ? 1 : 0)
                                                       : (ft <= cm.timestamp ? 1 : 0);
            }
            int c_lo = st.timeline.cursor;
            int c_hi = st.timeline.cursor;
            if (st.timeline.range_anchor >= 0 && st.timeline.range_anchor < nc) {
                c_lo = std::min(st.timeline.cursor, st.timeline.range_anchor);
                c_hi = std::max(st.timeline.cursor, st.timeline.range_anchor);
            }
            for (int ci = c_hi; ci >= c_lo; ci--) {
                const auto &rcm = st.git_history.commits[ci];
                for (const auto &d : rcm.deltas) {
                    if (d.file_idx >= 0 && (size_t)d.file_idx < nf) {
                        st.timeline.file_alive[d.file_idx] = 1;
                        st.timeline.file_touched[d.file_idx] = 1;
                        if (ci == st.timeline.cursor) st.timeline.file_flash[d.file_idx] = 1.0f;
                        auto &td = st.timeline.file_deltas[d.file_idx];
                        td.added += d.added;
                        td.deleted += d.deleted;
                        td.author_idx = rcm.author_idx;
                        if (td.status == 0 || d.status == 'A' || d.status == 'D') td.status = d.status;
                    }
                }
            }
            viewer_request_timeline_node_diff(st);
            const char *anm = (cm.author_idx >= 0 && cm.author_idx < (int)st.git_history.authors.size())
                            ? st.git_history.authors[cm.author_idx].name.c_str() : "";
            uint32_t acol = viewer_author_border_col(cm.author_idx, st.git_history, 245);
            int spawned = 0;
            for (const auto &d : cm.deltas) {
                if (d.file_idx >= 0 && (size_t)d.file_idx < nf) {
                    /* Spawn RPG-style floating +/- line & author marker above affected card */
                    if (had_prev && cursor_moved && st.timeline.show_floaters && spawned < 48) {
                        float wx = 0.0f, wy = 0.0f;
                        bool found_pos = false;
                        for (const auto &c : st.containers) {
                            if (container_file_idx(c) == (uint32_t)d.file_idx) {
                                wx = (c.x0 + c.x1) * 0.5f;
                                wy = c.y0;
                                found_pos = true;
                                break;
                            }
                        }
                        if (!found_pos) {
                            for (const auto &n : st.nodes) {
                                uint32_t nfid = n.is_struct ? st.idx.structs[n.row_idx].file_idx
                                                            : st.idx.funcs[n.row_idx].file_idx;
                                if (nfid == (uint32_t)d.file_idx) {
                                    wx = n.x;
                                    wy = n.y - n.h * 0.5f;
                                    found_pos = true;
                                    break;
                                }
                            }
                        }
                        if (found_pos) {
                            FloatingMarker fm = {};
                            fm.wx = wx;
                            fm.wy = wy;
                            fm.added = d.added;
                            fm.deleted = d.deleted;
                            fm.status = d.status;
                            snprintf(fm.author, sizeof(fm.author), "%.*s", (int)sizeof(fm.author) - 1, anm);
                            fm.author_col = acol;
                            fm.age = 0.0f;
                            fm.lifetime = (st.timeline.play_speed >= 8.0f) ? 0.95f : 1.55f;
                            st.timeline.floaters.push_back(fm);
                            spawned++;
                        }
                    }
                }
            }
        }
        float lerp_k = std::min(1.0f, io.DeltaTime * 10.0f);
        for (size_t fi = 0; fi < nf; fi++) {
            float target_a = st.timeline.file_alive[fi] ? 1.0f : 0.0f;
            float diff_a = target_a - st.timeline.file_alpha[fi];
            if (std::fabs(diff_a) > 0.005f) {
                st.timeline.file_alpha[fi] += diff_a * lerp_k;
                st.timeline.animating = true;
            } else {
                st.timeline.file_alpha[fi] = target_a;
            }
            if (st.timeline.file_flash[fi] > 0.005f) {
                st.timeline.file_flash[fi] = std::max(0.0f, st.timeline.file_flash[fi] - io.DeltaTime * 2.2f);
                st.timeline.animating = true;
            } else {
                st.timeline.file_flash[fi] = 0.0f;
            }
        }
        if (st.timeline.edge_anim_t < 1.0f) {
            /* Gentle animation speed scaled to play_speed so arrows reach target and stay readable before fading */
            float dt_speed = st.timeline.playing
                           ? std::max(1.25f, st.timeline.play_speed * 1.15f)
                           : 1.35f;
            st.timeline.edge_anim_t = std::min(1.0f, st.timeline.edge_anim_t + io.DeltaTime * dt_speed);
            st.timeline.animating = true;
        }
        /* Advance & prune floating markers */
        for (size_t fi = 0; fi < st.timeline.floaters.size(); ) {
            st.timeline.floaters[fi].age += io.DeltaTime;
            if (st.timeline.floaters[fi].age >= st.timeline.floaters[fi].lifetime) {
                st.timeline.floaters.erase(st.timeline.floaters.begin() + (ptrdiff_t)fi);
            } else {
                fi++;
            }
        }
        if (!st.timeline.floaters.empty() || st.timeline.playing) st.timeline.animating = true;
    }

    /* Helper: draw floating RPG-style +/- line & author markers above affected cards */
    auto draw_floating_markers = [&]() {
        if (!tl_active || !st.timeline.show_floaters || st.timeline.floaters.empty()) return;
        float fsz = 11.5f * fs;
        float asz = 10.5f * fs;
        ImFont *ff = pick_font(st, fsz);
        for (const auto &fm : st.timeline.floaters) {
            ImVec2 sp = w2s(st, origin, fm.wx, fm.wy);
            if (sp.x < origin.x - 120.0f * fs || sp.x > clip_max.x + 120.0f * fs ||
                sp.y < origin.y - 60.0f * fs  || sp.y > clip_max.y + 40.0f * fs) continue;

            float u = std::max(0.0f, std::min(1.0f, fm.age / std::max(0.1f, fm.lifetime)));
            float ease = 1.0f - (1.0f - u) * (1.0f - u);
            float dy = 52.0f * fs * ease;
            float fade = (u < 0.55f) ? 1.0f : std::max(0.0f, 1.0f - (u - 0.55f) / 0.45f);
            int a_bg  = (int)(225.0f * fade);
            int a_txt = (int)(255.0f * fade);
            if (a_txt < 8) continue;

            char add_s[24] = {}, del_s[24] = {};
            if (fm.added > 0 || fm.deleted > 0) {
                if (fm.added > 0)   snprintf(add_s, sizeof(add_s), "+%d", fm.added);
                if (fm.deleted > 0) snprintf(del_s, sizeof(del_s), "-%d", fm.deleted);
            } else {
                if (fm.status == 'A') snprintf(add_s, sizeof(add_s), "+NEW");
                else if (fm.status == 'D') snprintf(del_s, sizeof(del_s), "-DEL");
                else snprintf(add_s, sizeof(add_s), "~MOD");
            }

            float w_add = add_s[0] ? ff->CalcTextSizeA(fsz, FLT_MAX, 0.0f, add_s).x : 0.0f;
            float w_del = del_s[0] ? ff->CalcTextSizeA(fsz, FLT_MAX, 0.0f, del_s).x : 0.0f;
            bool show_auth = st.timeline.show_floater_author && fm.author[0] != '\0';
            float w_auth = show_auth ? ff->CalcTextSizeA(asz, FLT_MAX, 0.0f, fm.author).x : 0.0f;

            float pad_x = 6.0f * fs, gap = 5.0f * fs;
            float total_w = pad_x * 2.0f + w_add + (w_add > 0 && w_del > 0 ? gap : 0.0f) + w_del
                          + (show_auth ? (gap + 3.0f * fs + w_auth) : 0.0f);
            float pill_h = fsz + 7.5f * fs;
            float px0 = sp.x - total_w * 0.5f;
            float py0 = sp.y - pill_h - 6.0f * fs - dy;

            dl->AddRectFilled(ImVec2(px0, py0), ImVec2(px0 + total_w, py0 + pill_h),
                              IM_COL32(14, 17, 24, a_bg), 4.0f * fs);
            dl->AddRect(ImVec2(px0, py0), ImVec2(px0 + total_w, py0 + pill_h),
                        IM_COL32(84, 102, 134, (int)(185.0f * fade)), 4.0f * fs, 0, 1.0f);

            float cx = px0 + pad_x;
            float ty_f = py0 + (pill_h - fsz) * 0.5f;
            if (add_s[0]) {
                ImU32 c_add = (fm.status == 'M' && fm.added == 0 && fm.deleted == 0)
                            ? IM_COL32(245, 200, 88, a_txt)
                            : IM_COL32(82, 238, 140, a_txt);
                dl->AddText(ff, fsz, ImVec2(cx, ty_f), c_add, add_s);
                cx += w_add + gap;
            }
            if (del_s[0]) {
                dl->AddText(ff, fsz, ImVec2(cx, ty_f), IM_COL32(252, 106, 106, a_txt), del_s);
                cx += w_del + gap;
            }
            if (show_auth) {
                int ar = (fm.author_col >> IM_COL32_R_SHIFT) & 0xFF;
                int ag = (fm.author_col >> IM_COL32_G_SHIFT) & 0xFF;
                int ab = (fm.author_col >> IM_COL32_B_SHIFT) & 0xFF;
                dl->AddText(ff, asz, ImVec2(cx + 2.0f * fs, py0 + (pill_h - asz) * 0.5f), IM_COL32(ar, ag, ab, a_txt), fm.author);
            }
        }
    };

    /* Helper: draw bottom commit timeline scrubber bar with speed & floater controls */
    auto draw_timeline_bar = [&]() {
        if (!tl_active) return;
        draw_floating_markers();
        int nc = (int)st.git_history.commits.size();
        float hdr_sz = 11.5f * fs;
        float pill_sz = 10.5f * fs;
        float ph = pill_sz + 7.0f * fs;
        float bx0 = origin.x + 12.0f * fs, bx1 = clip_max.x - 12.0f * fs;
        float bar_w_avail = bx1 - bx0;
        if (bar_w_avail < 220.0f) return;

        ImFont *tf = pick_font(st, hdr_sz);
        static const char *kCtrlProbe[] = {
            "Dim Others", "Pin Range", "Author", "+/- Markers",
            "16x", "8x", "4x", "2x", "1x", "0.5x", "0.25x", ">", "Pause", "<"
        };
        float pills_total_w = 16.0f * fs;
        for (const char *lbl : kCtrlProbe) {
            pills_total_w += tf->CalcTextSizeA(pill_sz, FLT_MAX, 0.0f, lbl).x + 14.0f * fs;
        }
        bool two_row_hdr = (bar_w_avail < pills_total_w + 170.0f * fs);
        float bar_h = ph + (two_row_hdr ? (hdr_sz + 8.0f * fs) : 0.0f) + 50.0f * fs;
        float by1 = clip_max.y - 10.0f * fs, by0 = by1 - bar_h;

        dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by1), IM_COL32(14, 16, 22, 244), 6.0f * fs);
        dl->AddRect(ImVec2(bx0, by0), ImVec2(bx1, by1), IM_COL32(68, 86, 120, 215), 6.0f * fs, 0, 1.2f);

        const auto &cm = st.git_history.commits[st.timeline.cursor];
        const char *anm = (cm.author_idx >= 0 && cm.author_idx < (int)st.git_history.authors.size())
                        ? st.git_history.authors[cm.author_idx].name.c_str() : "?";
        float age_d = (float)std::max(0.0, (double)(st.git_history.now_ts - cm.timestamp) / 86400.0);
        char age_s[32]; viewer_format_age(age_d, age_s, sizeof(age_s));
        char hdr[256];
        snprintf(hdr, sizeof(hdr), "[%d/%d] %s  |  %s (%s)  |  %d files (+%d/-%d)  |  %s",
                 nc - st.timeline.cursor, nc, cm.short_hash.c_str(), anm, age_s,
                 cm.files_changed, cm.lines_added, cm.lines_deleted, cm.subject.c_str());

        /* Right-aligned interactive control pills: [Play/Pause] [0.25x..16x] [+/-] [Author] */
        auto draw_pill_btn = [&](float &rx, float py, const char *label, bool active_pill, ImU32 active_bg) -> bool {
            ImVec2 ts = tf->CalcTextSizeA(pill_sz, FLT_MAX, 0.0f, label);
            float pw = ts.x + 10.0f * fs;
            rx -= pw + 4.0f * fs;
            if (rx < bx0 + 6.0f * fs) return false;
            ImVec2 p0(rx, py), p1(rx + pw, py + ph);
            bool hov_p = io.MousePos.x >= p0.x && io.MousePos.x <= p1.x &&
                         io.MousePos.y >= p0.y && io.MousePos.y <= p1.y;
            ImU32 bg = active_pill ? active_bg : (hov_p ? IM_COL32(46, 56, 76, 235) : IM_COL32(28, 34, 48, 220));
            ImU32 fg = active_pill ? IM_COL32(252, 252, 255, 255) : IM_COL32(170, 186, 212, 235);
            dl->AddRectFilled(p0, p1, bg, 3.0f * fs);
            dl->AddRect(p0, p1, hov_p ? IM_COL32(145, 185, 240, 230) : IM_COL32(62, 74, 98, 175), 3.0f * fs, 0, 1.0f);
            dl->AddText(tf, pill_sz, ImVec2(p0.x + 5.0f * fs, p0.y + (ph - pill_sz) * 0.5f), fg, label);
            if (hov_p) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            return hov_p && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        };

        float rx = bx1 - 6.0f * fs;
        float ctrl_y = by0 + 5.0f * fs + (two_row_hdr ? (hdr_sz + 6.0f * fs) : 0.0f);
        if (draw_pill_btn(rx, ctrl_y, "Dim Others", st.timeline.dim_unaffected, IM_COL32(138, 86, 178, 240))) {
            st.timeline.dim_unaffected = !st.timeline.dim_unaffected;
        }
        bool has_range = (st.timeline.range_anchor >= 0 && st.timeline.range_anchor < nc);
        if (draw_pill_btn(rx, ctrl_y, has_range ? "Range ON" : "Pin Range", has_range, IM_COL32(182, 114, 42, 240))) {
            if (has_range) st.timeline.range_anchor = -1;
            else           st.timeline.range_anchor = st.timeline.cursor;
        }
        if (draw_pill_btn(rx, ctrl_y, "Author", st.timeline.show_floater_author, IM_COL32(46, 98, 158, 240))) {
            st.timeline.show_floater_author = !st.timeline.show_floater_author;
        }
        if (draw_pill_btn(rx, ctrl_y, "+/- Markers", st.timeline.show_floaters, IM_COL32(36, 134, 82, 240))) {
            st.timeline.show_floaters = !st.timeline.show_floaters;
            if (!st.timeline.show_floaters) st.timeline.floaters.clear();
        }
        static const float kSpeeds[] = { 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 0.25f };
        static const char *kSpeedLbls[] = { "16x", "8x", "4x", "2x", "1x", "0.5x", "0.25x" };
        rx -= 4.0f * fs;
        for (int si = 0; si < 7; si++) {
            bool is_sp = (std::fabs(st.timeline.play_speed - kSpeeds[si]) < 0.05f);
            if (draw_pill_btn(rx, ctrl_y, kSpeedLbls[si], is_sp, IM_COL32(162, 118, 34, 240))) {
                st.timeline.play_speed = kSpeeds[si];
            }
        }
        rx -= 4.0f * fs;
        if (draw_pill_btn(rx, ctrl_y, ">", false, IM_COL32(52, 118, 185, 240))) {
            st.timeline.playing = false;
            st.timeline.cursor = std::max(0, st.timeline.cursor - 1);
        }
        if (draw_pill_btn(rx, ctrl_y, st.timeline.playing ? "Pause" : "Play", st.timeline.playing, IM_COL32(52, 118, 185, 240))) {
            if (st.timeline.cursor == 0 && !st.timeline.playing)
                st.timeline.cursor = nc - 1;
            st.timeline.playing = !st.timeline.playing;
        }
        if (draw_pill_btn(rx, ctrl_y, "<", false, IM_COL32(52, 118, 185, 240))) {
            st.timeline.playing = false;
            st.timeline.cursor = std::min(nc - 1, st.timeline.cursor + 1);
        }

        float hdr_max_w = two_row_hdr
                        ? std::max(60.0f, bar_w_avail - 20.0f * fs)
                        : std::max(0.0f, (rx - 10.0f * fs) - (bx0 + 10.0f * fs));
        if (hdr_max_w > 24.0f) {
            elide_text_exact(tf, hdr_sz, buf, sizeof(buf), hdr, hdr_max_w);
            float hdr_y = two_row_hdr ? (by0 + 5.0f * fs) : (ctrl_y + (ph - hdr_sz) * 0.5f);
            dl->AddText(tf, hdr_sz, ImVec2(bx0 + 10.0f * fs, hdr_y), IM_COL32(230, 236, 246, 250), buf);
        }

        float tx0 = bx0 + 10.0f * fs, tx1 = bx1 - 10.0f * fs;
        float ty0 = ctrl_y + ph + 5.0f * fs, ty1 = by1 - 7.0f * fs;
        float tw = tx1 - tx0, th = ty1 - ty0;
        dl->AddRectFilled(ImVec2(tx0, ty0), ImVec2(tx1, ty1), IM_COL32(22, 26, 36, 220), 3.0f);

        float bar_w = std::max(1.5f, tw / (float)std::max(1, nc));
        for (int k = 0; k < nc; k++) {
            int ci = nc - 1 - k;
            const auto &c = st.git_history.commits[ci];
            float frac = std::min(1.0f, (float)std::log2(1.0 + (double)(c.lines_added + c.lines_deleted + c.files_changed * 5)) / 10.0f);
            float bh = std::max(3.0f, th * frac);
            float cx = tx0 + ((float)k / (float)std::max(1, nc)) * tw;
            bool is_cur = (ci == st.timeline.cursor);
            ImU32 col = is_cur ? IM_COL32(255, 225, 110, 255)
                               : viewer_author_border_col(c.author_idx, st.git_history, ci < st.timeline.cursor ? 70 : 195);
            dl->AddRectFilled(ImVec2(cx, ty1 - bh), ImVec2(cx + std::max(1.2f, bar_w - 0.6f), ty1), col);
        }
        if (st.timeline.range_anchor >= 0 && st.timeline.range_anchor < nc) {
            float k_a = (float)(nc - 1 - st.timeline.range_anchor);
            float k_b = (float)(nc - 1 - st.timeline.cursor);
            float rx0 = tx0 + (std::min(k_a, k_b) / (float)std::max(1, nc)) * tw;
            float rx1 = tx0 + ((std::max(k_a, k_b) + 1.0f) / (float)std::max(1, nc)) * tw;
            dl->AddRectFilled(ImVec2(rx0, ty0), ImVec2(rx1, ty1), IM_COL32(255, 196, 82, 58), 2.0f);
            dl->AddRect(ImVec2(rx0, ty0), ImVec2(rx1, ty1), IM_COL32(255, 206, 98, 210), 2.0f, 0, 1.2f);
        }
        float cur_k = (float)(nc - 1 - st.timeline.cursor);
        float px = tx0 + (cur_k + 0.5f) / (float)std::max(1, nc) * tw;
        dl->AddLine(ImVec2(px, ty0 - 2.0f), ImVec2(px, ty1 + 2.0f), IM_COL32(255, 230, 120, 255), 2.0f);

        bool in_track = io.MousePos.x >= tx0 && io.MousePos.x <= tx1 &&
                        io.MousePos.y >= ty0 - 4.0f && io.MousePos.y <= ty1 + 4.0f;
        if (in_track || st.timeline.scrubbing) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && (in_track || st.timeline.scrubbing)) {
                if (io.KeyShift && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && st.timeline.range_anchor < 0) {
                    st.timeline.range_anchor = st.timeline.cursor;
                }
                st.timeline.scrubbing = true;
                float u = std::max(0.0f, std::min(0.9999f, (io.MousePos.x - tx0) / std::max(1.0f, tw)));
                int k = (int)(u * nc);
                st.timeline.cursor = std::max(0, std::min(nc - 1, nc - 1 - k));
                st.timeline.playing = false;
            }
        }
    };

    /* Helper: non-blocking top-center busy banner while git history or background layout is running */
    auto draw_busy_banner = [&]() {
        const char *msg = nullptr;
        if (st.bg_indexing || st.async_relayout_needed) {
            msg = st.bg_index_stage.empty() ? "Updating layout..." : st.bg_index_stage.c_str();
        } else if (st.git_history.loading && (st.view_mode == ViewMode::Buoyancy || st.timeline.open ||
                   st.color_lens == ColorLens::ActivityHeat || st.color_lens == ColorLens::AgeSediment ||
                   st.color_lens == ColorLens::BlameAuthor)) {
            msg = "Loading git history...";
        }
        if (!msg) return;
        static const char kSpin[4] = { '|', '/', '-', '\\' };
        int sp_i = ((int)(ImGui::GetTime() * 8.0)) & 3;
        char btxt[128];
        snprintf(btxt, sizeof(btxt), " %c  %s ", kSpin[sp_i], msg);
        float bsz = 12.0f * fs;
        ImFont *bf = pick_font(st, bsz);
        ImVec2 ts = bf->CalcTextSizeA(bsz, FLT_MAX, 0.0f, btxt);
        float pw = ts.x + 18.0f * fs, ph = bsz + 12.0f * fs;
        float px0 = (origin.x + clip_max.x - pw) * 0.5f;
        float py0 = origin.y + 10.0f * fs;
        dl->AddRectFilled(ImVec2(px0, py0), ImVec2(px0 + pw, py0 + ph), IM_COL32(20, 28, 44, 240), 5.0f * fs);
        dl->AddRect(ImVec2(px0, py0), ImVec2(px0 + pw, py0 + ph), IM_COL32(92, 165, 245, 225), 5.0f * fs, 0, 1.2f);
        dl->AddText(bf, bsz, ImVec2(px0 + 9.0f * fs, py0 + (ph - bsz) * 0.5f), IM_COL32(226, 238, 255, 255), btxt);
    };

    /* 0. Continuous World-Space Macro Facade (zoom < 30%, unfocused):
       Uses the EXACT SAME world coords (x0,y0,x1,y1) so mouse-wheel zoom & pan
       ALWAYS move smoothly with zero teleports! */
    if (macro_cards && !st.containers.empty()) {
        MC_PROF_SCOPE("canvas_macro");
        const float macro_dir_sz   = std::max(10.0f * fs, std::min(22.0f * fs, (10.0f + st.cam.zoom * 7.5f) * fs));
        const float macro_title_sz = std::max(11.5f * fs, std::min(28.0f * fs, (11.5f + st.cam.zoom * 14.0f) * fs));
        const float macro_sub_sz   = std::max(10.0f * fs, std::min(22.0f * fs, (10.0f + st.cam.zoom * 8.5f) * fs));
        ImFont *df = pick_font(st, macro_dir_sz);
        ImFont *sf = pick_font(st, macro_sub_sz);
        int hit_see_macro = -1;

        /* First pass: determine hovered container (skipping hidden/filtered/timeline-unborn cards!) */
        int hit_container = -1;
        for (size_t ci = 0; ci < st.containers.size(); ci++) {
            const auto &c = st.containers[ci];
            bool in_tgt = viewer_container_in_active_target(st, c);
            if (!in_tgt && st.hide_out_of_target) continue;
            if (!viewer_container_passes_filter(st, c) && st.filters.hide_filtered) continue;
            uint32_t cfid = container_file_idx(c);
            if (tl_active && cfid < st.timeline.file_alpha.size() && st.timeline.file_alpha[cfid] < 0.05f) continue;
            ImVec2 p0 = w2s(st, origin, c.x0, c.y0);
            ImVec2 p1 = w2s(st, origin, c.x1, c.y1);
            if (hovered && io.MousePos.x >= p0.x && io.MousePos.x <= p1.x &&
                io.MousePos.y >= p0.y && io.MousePos.y <= p1.y) {
                hit_container = (int)ci;
            }
        }

        /* 0a. Architectural Flow Columns & Shelf Bands */
        for (const auto &tb : st.tier_bands) {
            if (tb.is_column) {
                ImVec2 p0 = w2s(st, origin, tb.x0, tb.y0);
                ImVec2 p1 = w2s(st, origin, tb.x1, tb.y1);
                if (p1.x < origin.x || p0.x > clip_max.x || p1.y < origin.y || p0.y > clip_max.y) continue;
                dl->AddRectFilled(p0, p1, IM_COL32(20, 24, 34, 82), 10.0f);
                dl->AddRect(p0, p1, IM_COL32(46, 56, 76, 110), 10.0f, 0, 1.0f);
            } else {
                ImVec2 p0 = w2s(st, origin, tb.x0, tb.y0);
                ImVec2 p1 = w2s(st, origin, tb.x1, tb.y1);
                if (p1.y < origin.y || p0.y > clip_max.y) continue;
                dl->AddLine(ImVec2(origin.x + 8.0f, p0.y), ImVec2(clip_max.x - 8.0f, p0.y),
                            IM_COL32(46, 54, 70, 130), 1.0f);
            }
        }

        /* 0b. Louvain / Directory Subsystem Hulls */
        int hit_hull = -1;
        if (hovered && hit_container < 0) {
            for (size_t hi = 0; hi < st.cluster_hulls.size(); hi++) {
                const auto &ch = st.cluster_hulls[hi];
                ImVec2 p0 = w2s(st, origin, ch.x0, ch.y0);
                ImVec2 p1 = w2s(st, origin, ch.x1, ch.y1);
                if (io.MousePos.x >= p0.x && io.MousePos.x <= p1.x &&
                    io.MousePos.y >= p0.y && io.MousePos.y <= p1.y) {
                    hit_hull = (int)hi;
                    break;
                }
            }
        }
        int active_hull = hit_hull;
        if (active_hull < 0 && hit_container >= 0 && !st.containers[hit_container].is_struct_container) {
            active_hull = (int)st.containers[hit_container].cluster_id;
            if (active_hull >= (int)st.cluster_hulls.size()) active_hull = -1;
        }

        for (size_t hi = 0; hi < st.cluster_hulls.size(); hi++) {
            const auto &ch = st.cluster_hulls[hi];
            ImVec2 p0 = w2s(st, origin, ch.x0, ch.y0);
            ImVec2 p1 = w2s(st, origin, ch.x1, ch.y1);
            if (p1.x < origin.x || p0.x > clip_max.x || p1.y < origin.y || p0.y > clip_max.y) continue;
            bool is_hov_h = ((int)hi == active_hull);
            dl->AddRectFilled(p0, p1, is_hov_h ? IM_COL32(34, 46, 68, 128) : IM_COL32(25, 33, 49, 108), 10.0f);
            dl->AddRect(p0, p1, is_hov_h ? IM_COL32(115, 178, 245, 220) : IM_COL32(68, 96, 142, 145), 10.0f, 0, is_hov_h ? 1.8f : 1.2f);
            float avail_hull_hdr = 185.0f * st.cam.zoom;
            if (p1.x - p0.x > 40.0f) {
                char hlbl[160];
                snprintf(hlbl, sizeof(hlbl), "%s (%df)", ch.label.c_str(), ch.file_count);
                if (avail_hull_hdr >= 13.0f * fs) {
                    snprintf(hlbl, sizeof(hlbl), "%s  (%df · %dL)", ch.label.c_str(), ch.file_count, ch.total_loc);
                    float hsz = std::max(8.5f * fs, std::min(12.5f * fs, avail_hull_hdr - 5.0f));
                    ImFont *hf = pick_font(st, hsz);
                    float hbar_h = std::min(avail_hull_hdr - 2.0f, hsz + 7.0f * fs);
                    dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + hbar_h),
                                      is_hov_h ? IM_COL32(48, 70, 108, 175) : IM_COL32(34, 48, 74, 155),
                                      10.0f, ImDrawFlags_RoundCornersTop);
                    elide_text_exact(hf, hsz, buf, sizeof(buf), hlbl, (p1.x - p0.x) - 14.0f);
                    dl->AddText(hf, hsz, ImVec2(p0.x + 7.0f, p0.y + (hbar_h - hsz) * 0.5f),
                                is_hov_h ? IM_COL32(228, 242, 255, 255) : IM_COL32(174, 204, 242, 235), buf);
                } else {
                    /* Zoomed way out: keep big-block title visible as a compact folder-tab perched on top border */
                    float hsz = 9.0f * fs;
                    ImFont *hf = pick_font(st, hsz);
                    elide_text_exact(hf, hsz, buf, sizeof(buf), hlbl, (p1.x - p0.x) - 10.0f);
                    if (buf[0]) {
                        ImVec2 ts = hf->CalcTextSizeA(hsz, FLT_MAX, 0.0f, buf);
                        float tab_h = hsz + 3.5f * fs;
                        ImVec2 t0(p0.x + 2.0f, p0.y - tab_h + 1.0f);
                        ImVec2 t1(std::min(p1.x - 2.0f, t0.x + ts.x + 10.0f), p0.y + 1.0f);
                        dl->AddRectFilled(t0, t1, is_hov_h ? IM_COL32(46, 68, 106, 230) : IM_COL32(28, 40, 62, 222),
                                          4.0f, ImDrawFlags_RoundCornersTop);
                        dl->AddRect(t0, t1, is_hov_h ? IM_COL32(115, 178, 245, 220) : IM_COL32(70, 100, 148, 175),
                                    4.0f, ImDrawFlags_RoundCornersTop, 1.0f);
                        dl->AddText(hf, hsz, ImVec2(t0.x + 5.0f, t0.y + 1.5f),
                                    is_hov_h ? IM_COL32(232, 244, 255, 255) : IM_COL32(178, 208, 246, 240), buf);
                    }
                }
            }
        }

        /* 0c. Bundled Subsystem->Subsystem Highways (Architecture) & Struct->Struct Dataflow Edges */
        int edge_hov_c = st.show_hover_edges ? hit_container : -1;
        int edge_hov_h = st.show_hover_edges ? active_hull : -1;
        bool diff_macro_edges = (st.color_lens == ColorLens::DiffStatus) && (tl_active || st.changed_file_count > 0);
        if (st.show_file_edges && !st.cluster_edges.empty() && edge_hov_c < 0 && !diff_macro_edges) {
            MC_PROF_SCOPE("canvas_macro_edges");
            std::vector<float> hull_alpha;
            if (tl_active) {
                hull_alpha.assign(st.cluster_hulls.size(), 0.0f);
                for (const auto &c : st.containers) {
                    uint32_t cfid = container_file_idx(c);
                    float fa = (cfid < st.timeline.file_alpha.size()) ? st.timeline.file_alpha[cfid] : 1.0f;
                    for (size_t hi = 0; hi < st.cluster_hulls.size(); hi++) {
                        if (st.cluster_hulls[hi].cluster_id == c.cluster_id) {
                            if (fa > hull_alpha[hi]) hull_alpha[hi] = fa;
                            break;
                        }
                    }
                }
            }
            int idle_ce = 0;
            for (const auto &ce : st.cluster_edges) {
                if (ce.from_hull < 0 || ce.to_hull < 0 ||
                    ce.from_hull >= (int)st.cluster_hulls.size() || ce.to_hull >= (int)st.cluster_hulls.size()) continue;
                float edge_prog = 1.0f;
                if (tl_active && !hull_alpha.empty()) {
                    edge_prog = std::min(hull_alpha[ce.from_hull], hull_alpha[ce.to_hull]);
                    if (edge_prog < 0.02f) continue;
                }
                const auto &ha = st.cluster_hulls[ce.from_hull];
                const auto &hb = st.cluster_hulls[ce.to_hull];
                bool incident = (edge_hov_h >= 0) && (ce.from_hull == edge_hov_h || ce.to_hull == edge_hov_h);
                if (edge_hov_h >= 0 && !incident) continue;
                if (edge_hov_h < 0 && idle_ce >= 20) break;

                ImVec2 a0 = w2s(st, origin, ha.x0, ha.y0), a1 = w2s(st, origin, ha.x1, ha.y1);
                ImVec2 b0 = w2s(st, origin, hb.x0, hb.y0), b1 = w2s(st, origin, hb.x1, hb.y1);
                ImVec2 p0, p1;
                if (ha.x1 < hb.x0) {
                    p0 = ImVec2(a1.x, (a0.y + a1.y) * 0.5f);
                    p1 = ImVec2(b0.x, (b0.y + b1.y) * 0.5f);
                } else if (hb.x1 < ha.x0) {
                    p0 = ImVec2(a0.x, a0.y + (a1.y - a0.y) * 0.25f);
                    p1 = ImVec2(b1.x, b0.y + (b1.y - b0.y) * 0.25f);
                } else {
                    p0 = ImVec2(a1.x, (a0.y + a1.y) * 0.5f);
                    p1 = ImVec2(b1.x, (b0.y + b1.y) * 0.5f);
                }
                if ((p0.x < origin.x && p1.x < origin.x) || (p0.x > clip_max.x && p1.x > clip_max.x) ||
                    (p0.y < origin.y && p1.y < origin.y) || (p0.y > clip_max.y && p1.y > clip_max.y)) continue;
                if (edge_hov_h < 0) idle_ce++;

                int alpha = (int)((incident ? 235 : 76) * edge_prog);
                ImU32 col = ce.is_backedge ? IM_COL32(245, 165, 65, alpha)
                          : (ce.mutate_count > 0 && ce.mutate_count * 2 >= ce.call_count) ? IM_COL32(235, 102, 96, alpha)
                          : (ce.read_count > ce.call_count) ? IM_COL32(95, 178, 245, alpha)
                          : IM_COL32(110, 208, 148, alpha);
                float thick = incident ? std::min(5.0f, 2.2f + std::log2f(1.0f + (float)ce.total_weight) * 0.55f)
                                       : std::min(3.0f, 1.2f + std::log2f(1.0f + (float)ce.total_weight) * 0.30f);
                char elbl[48];
                if (ce.mutate_count > 0) snprintf(elbl, sizeof(elbl), "%dC·%dW", ce.call_count, ce.mutate_count);
                else if (ce.call_count > 0) snprintf(elbl, sizeof(elbl), "%dC", ce.call_count);
                else snprintf(elbl, sizeof(elbl), "%dR", ce.read_count);
                st.drawn_edges++;
                draw_curved_edge(dl, p0, p1, col, thick, ce.is_backedge,
                                 incident ? elbl : nullptr, incident, nullptr, sf, edge_prog);
            }
        }
        const float tl_raw_t = st.timeline.edge_anim_t;
        const float tl_sp_u = std::min(1.0f, tl_raw_t / 0.48f);
        const float tl_ea_smooth = tl_sp_u * tl_sp_u * (3.0f - 2.0f * tl_sp_u);
        const float tl_rem_u = std::min(1.0f, tl_raw_t / 0.85f);
        const float tl_play_tail = (st.timeline.playing && tl_raw_t > 0.84f)
                                 ? std::max(0.0f, 1.0f - (tl_raw_t - 0.84f) / 0.16f) : 1.0f;
        int hov_file_edge = -1;
        float best_fe_dist = 11.0f;
        if (st.show_file_edges && !st.file_agg_edges.empty() &&
            (diff_macro_edges ||
             ((st.view_mode == ViewMode::Buoyancy) ? (edge_hov_c >= 0)
                                                   : (st.cluster_edges.empty() || edge_hov_c >= 0)))) {
            int idle_drawn = 0;
            for (size_t fei = 0; fei < st.file_agg_edges.size(); fei++) {
                const auto &fe = st.file_agg_edges[fei];
                const auto &ca = st.containers[fe.from_container];
                const auto &cb = st.containers[fe.to_container];
                bool in_a = viewer_container_in_active_target(st, ca);
                bool in_b = viewer_container_in_active_target(st, cb);
                if ((!in_a || !in_b) && st.hide_out_of_target) continue;
                if (st.filters.hide_filtered && (!viewer_container_passes_filter(st, ca) || !viewer_container_passes_filter(st, cb))) continue;
                uint32_t fa = container_file_idx(ca), fb = container_file_idx(cb);
                float edge_prog = 1.0f;
                bool edge_dim = false;
                uint8_t fed = 0;
                if (tl_active) {
                    float a_al = (fa < st.timeline.file_alpha.size()) ? st.timeline.file_alpha[fa] : 1.0f;
                    float b_al = (fb < st.timeline.file_alpha.size()) ? st.timeline.file_alpha[fb] : 1.0f;
                    edge_prog = std::min(a_al, b_al);
                    if (edge_prog < 0.02f) continue;
                    if (st.timeline.node_deltas_ready && fei < st.timeline.file_edge_deltas.size())
                        fed = st.timeline.file_edge_deltas[fei];
                    bool ta = (fa < st.timeline.file_touched.size() && st.timeline.file_touched[fa] != 0);
                    bool tb = (fb < st.timeline.file_touched.size() && st.timeline.file_touched[fb] != 0);
                    if ((st.timeline.dim_unaffected || st.color_lens == ColorLens::DiffStatus) && !ta && !tb)
                        edge_dim = true;
                } else if (diff_macro_edges) {
                    bool ta = (fa < st.file_changed.size() && st.file_changed[fa] != 0);
                    bool tb = (fb < st.file_changed.size() && st.file_changed[fb] != 0);
                    if (ta || tb) fed = 3;
                    else edge_dim = true;
                }

                bool incident = (edge_hov_c >= 0) &&
                                (fe.from_container == edge_hov_c || fe.to_container == edge_hov_c);
                if (edge_hov_c >= 0 && !incident) continue;
                /* In Diff lens during timeline, show ONLY connections that actually changed (added/removed/modified)! */
                if (diff_macro_edges && edge_hov_c < 0 && fed == 0) continue;
                /* In StructPrimacy / Classes macro view, cap idle dataflow to top 80 heaviest edges (O(1) per frame!) */
                if (!diff_macro_edges && (st.view_mode == ViewMode::StructPrimacy || st.view_mode == ViewMode::Classes) && edge_hov_c < 0) {
                    if (fe.total_weight < 4 || idle_drawn >= 80) break;
                    idle_drawn++;
                }

                ImVec2 a0 = w2s(st, origin, ca.x0, ca.y0), a1 = w2s(st, origin, ca.x1, ca.y1);
                ImVec2 b0 = w2s(st, origin, cb.x0, cb.y0), b1 = w2s(st, origin, cb.x1, cb.y1);

                ImVec2 p0, p1;
                if (ca.x1 < cb.x0) {
                    p0 = ImVec2(a1.x, (a0.y + a1.y) * 0.5f);
                    p1 = ImVec2(b0.x, (b0.y + b1.y) * 0.5f);
                } else if (cb.x1 < ca.x0) {
                    p0 = ImVec2(a0.x, (a0.y + a1.y) * 0.5f);
                    p1 = ImVec2(b1.x, (b0.y + b1.y) * 0.5f);
                } else {
                    p0 = ImVec2((a0.x + a1.x) * 0.5f, (a1.y < b0.y) ? a1.y : a0.y);
                    p1 = ImVec2((b0.x + b1.x) * 0.5f, (a1.y < b0.y) ? b0.y : b1.y);
                }
                if ((p0.x < origin.x && p1.x < origin.x) || (p0.x > clip_max.x && p1.x > clip_max.x) ||
                    (p0.y < origin.y && p1.y < origin.y) || (p0.y > clip_max.y && p1.y > clip_max.y))
                    continue;

                /* Hit-test visible macro edges when not hovering a card */
                bool is_hov_fe = false;
                if (hovered && hit_container < 0) {
                    float d = dist_point_to_curved_edge(io.MousePos, p0, p1);
                    if (d < best_fe_dist) {
                        best_fe_dist = d;
                        hov_file_edge = (int)fei;
                        is_hov_fe = true;
                    }
                }

                bool diff_active = diff_macro_edges && (fed != 0);
                int idle_alpha = diff_active ? 228
                               : ((st.view_mode == ViewMode::StructPrimacy || st.view_mode == ViewMode::Classes) ? 42 : 96);
                int alpha = (!in_a || !in_b) ? 24 : ((incident || is_hov_fe) ? 242 : idle_alpha);
                if (edge_dim && !incident && !is_hov_fe) alpha = std::min(alpha, 24);

                float draw_prog = edge_prog;
                bool draw_dashed = fe.is_backedge;
                bool draw_severed = false;
                ImU32 col;
                if (diff_active && tl_active) {
                    if (fed == 1) { /* Added connection: emerald green sprouting 0->1, fading cleanly at playback tail */
                        draw_prog = edge_prog * tl_ea_smooth;
                        float fa_a = std::max(0.25f, draw_prog) * tl_play_tail;
                        if (fa_a < 0.02f) continue;
                        col = IM_COL32(46, 232, 132, (int)(alpha * fa_a));
                    } else if (fed == 2) { /* Removed connection: retracts smoothly & fades completely during playback */
                        draw_dashed = true;
                        float fade = 1.0f - tl_rem_u;
                        if (st.timeline.playing) {
                            draw_prog = edge_prog * (1.0f - tl_rem_u);
                            if (draw_prog < 0.02f || fade < 0.02f) continue;
                            col = IM_COL32(242, 72, 82, (int)(alpha * fade * edge_prog));
                        } else {
                            draw_prog = (tl_rem_u < 0.99f) ? (edge_prog * (1.0f - 0.85f * tl_rem_u)) : edge_prog;
                            draw_severed = (tl_rem_u >= 0.99f);
                            int ra = (tl_rem_u < 0.99f) ? (int)(alpha * std::max(0.25f, fade) * edge_prog)
                                                        : (is_hov_fe ? 220 : 68);
                            col = IM_COL32(242, 72, 82, ra);
                        }
                    } else { /* Modified connection: warm amber pulsing 0.2->1 */
                        draw_prog = edge_prog * (0.20f + 0.80f * tl_ea_smooth);
                        float fa_a = edge_prog * tl_play_tail;
                        if (fa_a < 0.02f) continue;
                        col = IM_COL32(246, 196, 68, (int)(alpha * fa_a));
                    }
                } else {
                    alpha = (int)(alpha * edge_prog);
                    if (fe.is_backedge) {
                        col = IM_COL32(245, 165, 65, alpha);
                    } else if (fe.mutate_count > 0 && fe.mutate_count * 2 >= fe.call_count) {
                        col = IM_COL32(235, 98, 92, alpha);
                    } else if (fe.read_count > fe.call_count) {
                        col = IM_COL32(95, 175, 245, alpha);
                    } else {
                        col = IM_COL32(115, 205, 145, alpha);
                    }
                }
                float thick = (incident || is_hov_fe || diff_active)
                            ? std::min(4.0f, (is_hov_fe ? 2.6f : 1.9f) + std::log2f(1.0f + (float)fe.total_weight) * 0.45f)
                            : std::min(2.8f, 1.1f + std::log2f(1.0f + (float)fe.total_weight) * 0.30f);
                st.drawn_edges++;
                draw_curved_edge(dl, p0, p1, col, thick, draw_dashed, nullptr, incident || is_hov_fe || diff_active,
                                 nullptr, nullptr, draw_prog, draw_severed);
            }
        }

        /* 0d. Macro File / Struct Cards with two-line crisp titles (never truncating basenames!) */
        if (use_sdf) {
            /* GPU Instanced SDF pass: full analytic AA rounded rects + borders + accent stripes
               for ALL visible cards in ONE single OpenGL instanced draw call! */
            for (size_t ci = 0; ci < st.containers.size(); ci++) {
                const auto &c = st.containers[ci];
                bool in_tgt = viewer_container_in_active_target(st, c);
                if (!in_tgt && st.hide_out_of_target) continue;

                ImVec2 p0 = w2s(st, origin, c.x0, c.y0);
                ImVec2 p1 = w2s(st, origin, c.x1, c.y1);
                if (p1.x < origin.x || p0.x > clip_max.x || p1.y < origin.y || p0.y > clip_max.y) continue;
                float cw = p1.x - p0.x, ch = p1.y - p0.y;
                if (cw < 0.5f && ch < 0.5f) continue;

                bool is_hov = ((int)ci == hit_container);
                bool c_mod = false;
                if (!c.is_struct_container && c.id < st.file_changed.size() && st.file_changed[c.id]) c_mod = true;
                else if (c.is_struct_container && c.id < st.struct_to_node.size() && st.struct_to_node[c.id] >= 0 &&
                         (size_t)st.struct_to_node[c.id] < st.node_changed.size() && st.node_changed[st.struct_to_node[c.id]]) c_mod = true;
                LangKind clk = viewer_container_lang(st, c);
                bool passes = viewer_container_passes_filter(st, c);
                if (!passes && st.filters.hide_filtered) continue;
                int alpha = (!in_tgt || !passes) ? 32 : 240;
                float tl_flash = 0.0f;
                uint32_t cfid = container_file_idx(c);
                uint8_t f_glow = 0;
                if (tl_active && cfid < st.timeline.file_alpha.size()) {
                    float fa = st.timeline.file_alpha[cfid];
                    if (fa < 0.03f) continue;
                    alpha = (int)(alpha * fa);
                    tl_flash = st.timeline.file_flash[cfid];
                    if (st.timeline.node_deltas_ready && cfid < st.timeline.file_conn_glow.size())
                        f_glow = st.timeline.file_conn_glow[cfid];
                    bool dim_this = (st.timeline.dim_unaffected || st.color_lens == ColorLens::DiffStatus) &&
                                    cfid < st.timeline.file_touched.size() && !st.timeline.file_touched[cfid];
                    if (dim_this) alpha = std::min(alpha, f_glow ? (int)(135 + 85 * tl_ea_smooth) : 92);
                    if (fa < 0.99f) {
                        float sc = 0.88f + 0.12f * fa;
                        float mx = (p0.x + p1.x) * 0.5f, my = (p0.y + p1.y) * 0.5f;
                        p0.x = mx - (mx - p0.x) * sc; p1.x = mx + (p1.x - mx) * sc;
                        p0.y = my - (my - p0.y) * sc; p1.y = my + (p1.y - my) * sc;
                    }
                }
                ImU32 fill = 0, border = 0;
                compute_container_lens_colors(c, is_hov, c_mod, alpha, fill, border);
                if (f_glow != 0 && !is_hov) {
                    int ga = (int)(160 + 85 * tl_ea_smooth * tl_play_tail);
                    border = (f_glow == 1) ? IM_COL32(52, 232, 136, ga)
                           : (f_glow == 2) ? IM_COL32(242, 78, 86, ga)
                           : IM_COL32(246, 196, 68, ga);
                }
                if (tl_flash > 0.05f) {
                    border = IM_COL32(255, 224, 96, (int)(255 * std::min(1.0f, 0.5f + tl_flash)));
                }
                st.drawn_cards++;
            bool draw_mod_pill = c_mod && cw >= 80.0f && ch >= 32.0f;

                SdfRectInstance ri = {};
                ri.x0 = p0.x; ri.y0 = p0.y; ri.x1 = p1.x; ri.y1 = p1.y;
                ri.fill_col = fill;
                ri.border_col = border;
                ri.radius = std::min(6.0f, std::min(cw, ch) * 0.28f);
                ri.border_px = is_hov ? 2.2f : (f_glow ? 2.1f : ((cw >= 6.0f && ch >= 5.0f) ? 1.25f : 0.75f));
                if (clk != LangKind::Unknown && cw >= 10.0f) {
                    ri.left_col = lang_accent_col(clk, alpha);
                    ri.left_px = std::min(4.0f, cw * 0.18f);
                }
                if (c_mod && !draw_mod_pill) {
                    ri.right_col = IM_COL32(42, 182, 106, alpha);
                    ri.right_px = std::min(3.5f, cw * 0.25f);
                }
                sdf_push_rect(ri);
            }
            sdf_flush_batch(dl, origin, clip_max);
        }

        for (size_t ci = 0; ci < st.containers.size(); ci++) {
            const auto &c = st.containers[ci];
            bool in_tgt = viewer_container_in_active_target(st, c);
            if (!in_tgt && st.hide_out_of_target) continue;

            ImVec2 p0 = w2s(st, origin, c.x0, c.y0);
            ImVec2 p1 = w2s(st, origin, c.x1, c.y1);
            if (p1.x < origin.x || p0.x > clip_max.x || p1.y < origin.y || p0.y > clip_max.y) continue;
            float cw = p1.x - p0.x, ch = p1.y - p0.y;
            if (cw < 0.5f && ch < 0.5f) continue;

            bool is_hov = ((int)ci == hit_container);
            bool c_mod = false;
            if (!c.is_struct_container && c.id < st.file_changed.size() && st.file_changed[c.id]) c_mod = true;
            else if (c.is_struct_container && c.id < st.struct_to_node.size() && st.struct_to_node[c.id] >= 0 &&
                     (size_t)st.struct_to_node[c.id] < st.node_changed.size() && st.node_changed[st.struct_to_node[c.id]]) c_mod = true;
            LangKind clk = viewer_container_lang(st, c);
            bool passes = viewer_container_passes_filter(st, c);
            if (!passes && st.filters.hide_filtered) continue;
            int alpha = (!in_tgt || !passes) ? 32 : 240;
            uint32_t cfid = container_file_idx(c);
            if (tl_active && cfid < st.timeline.file_alpha.size()) {
                float fa = st.timeline.file_alpha[cfid];
                if (fa < 0.03f) continue;
                alpha = (int)(alpha * fa);
                uint8_t fg = (st.timeline.node_deltas_ready && cfid < st.timeline.file_conn_glow.size())
                           ? st.timeline.file_conn_glow[cfid] : 0;
                bool dim_this = (st.timeline.dim_unaffected || st.color_lens == ColorLens::DiffStatus) &&
                                cfid < st.timeline.file_touched.size() && !st.timeline.file_touched[cfid];
                if (dim_this) alpha = std::min(alpha, fg ? (int)(145 + 80 * tl_ea_smooth) : 112);
            }
            st.drawn_cards++;
            bool draw_mod_pill = c_mod && cw >= 80.0f && ch >= 32.0f;
            bool draw_lang_pill = (clk != LangKind::Unknown && cw >= 84.0f && ch >= 58.0f);

            if (!use_sdf) {
                ImU32 fill = 0, border = 0;
                compute_container_lens_colors(c, is_hov, c_mod, alpha, fill, border);

                /* Fast geometric LOD: emit sharp 2-triangle rects for tiny zoomed-out cards
                   (cuts ImGui vertex count by ~35x at 2% zoom on 3,480 containers!) */
                if (cw < 18.0f || ch < 12.0f) {
                    dl->AddRectFilled(p0, p1, fill, 0.0f);
                    if (is_hov || (cw >= 8.0f && ch >= 6.0f)) {
                        dl->AddRect(p0, p1, border, 0.0f, 0, is_hov ? 2.0f : 1.0f);
                    }
                    if (ci < container_notes.size() && container_notes[ci].count > 0) {
                        std::string pill = format_note_pill(container_notes[ci].first_note, container_notes[ci].count);
                        draw_note_pill(dl, pick_font(st, 11.0f * fs), 11.0f * fs, ImVec2(p1.x, p0.y), pill.c_str());
                    }
                    continue;
                }

                dl->AddRectFilled(p0, p1, fill, 6.0f);
                if (clk != LangKind::Unknown) {
                    dl->AddRectFilled(p0, ImVec2(std::min(p1.x, p0.x + 4.0f), p1.y),
                                      lang_accent_col(clk, alpha), 6.0f, ImDrawFlags_RoundCornersLeft);
                }
                dl->AddRect(p0, p1, border, 6.0f, 0, is_hov ? 2.2f : 1.25f);

                if (c_mod && !draw_mod_pill) {
                    /* Compact emerald right-edge accent stripe on short/narrow modified cards (never overlaps text!) */
                    dl->AddRectFilled(ImVec2(std::max(p0.x, p1.x - 3.5f), p0.y), p1,
                                      IM_COL32(42, 182, 106, alpha), 6.0f, ImDrawFlags_RoundCornersRight);
                }
            } else if (cw <= 16.0f || ch <= 8.5f) {
                if (ci < container_notes.size() && container_notes[ci].count > 0) {
                    std::string pill = format_note_pill(container_notes[ci].first_note, container_notes[ci].count);
                    draw_note_pill(dl, pick_font(st, 11.0f * fs), 11.0f * fs, ImVec2(p1.x, p0.y), pill.c_str());
                }
                continue;
            }
            if (cw > 16.0f && ch > 8.5f) {
                std::string dir_part, base_part = c.title;
                size_t sl = c.title.rfind('/');
                if (sl != std::string::npos) {
                    dir_part = c.title.substr(0, sl + 1);
                    base_part = c.title.substr(sl + 1);
                }
                float w_cap_sz = (cw < 68.0f * st.dpi_scale) ? (9.5f * fs)
                               : (cw < 105.0f * st.dpi_scale) ? (11.5f * fs) : macro_title_sz;
                float card_title_sz = std::max(8.0f, std::min(std::min(macro_title_sz, w_cap_sz), ch - 2.5f));
                float card_sub_sz   = std::max(7.5f, std::min(macro_sub_sz, card_title_sz * 0.82f));
                ImFont *cmf = pick_font(st, card_title_sz);
                ImFont *csf = pick_font(st, card_sub_sz);

                float bot_pad = (draw_mod_pill || draw_lang_pill) ? (10.0f * fs + 8.0f * fs) : 4.0f;
                float usable_h = ch - 4.0f - bot_pad;
                bool show_dir = !dir_part.empty() && (usable_h >= macro_dir_sz + card_title_sz + 6.0f);
                bool show_stats = (usable_h >= (show_dir ? macro_dir_sz + 2.0f : 0.0f) + card_title_sz + card_sub_sz + 6.0f);
                float pad_x = (cw < 72.0f) ? 5.0f : 7.0f;
                float ty = (show_dir || show_stats) ? (p0.y + 4.0f) : (p0.y + std::max(1.0f, (ch - card_title_sz) * 0.5f));
                float text_w = cw - pad_x * 2.0f - ((draw_mod_pill && !show_stats && ch < 44.0f) ? 34.0f : 0.0f);

                int doc_ni = -1;
                if (c.is_struct_container && c.id < st.struct_to_node.size()) doc_ni = st.struct_to_node[c.id];
                else if (!c.is_struct_container && !c.node_indices.empty()) {
                    for (int ni : c.node_indices) {
                        if (st.nodes[ni].is_struct) { doc_ni = ni; break; }
                    }
                    if (doc_ni < 0) doc_ni = c.node_indices[0];
                }
                const std::string *macro_doc_ptr = nullptr;
                static int s_doc_budget_frame = -1;
                static int s_doc_loads = 0;
                int cur_frame = ImGui::GetFrameCount();
                if (cur_frame != s_doc_budget_frame) { s_doc_budget_frame = cur_frame; s_doc_loads = 0; }
                if (doc_ni >= 0 && cw >= 92.0f && ch >= 40.0f) {
                    if (st.nodes[doc_ni].doc_loaded) {
                        if (!st.nodes[doc_ni].doc_comment.empty()) macro_doc_ptr = &st.nodes[doc_ni].doc_comment;
                    } else if (s_doc_loads < 3) {
                        s_doc_loads++;
                        const std::string &d = viewer_node_doc_comment(st, doc_ni);
                        if (!d.empty()) macro_doc_ptr = &d;
                    }
                }
                bool has_np = (ci < container_notes.size() && container_notes[ci].count > 0);
                bool show_doc_badge = (macro_doc_ptr != nullptr && !has_np && cw >= 96.0f);
                float title_w = text_w - (show_doc_badge ? 34.0f : 0.0f);

                if (show_dir && title_w > 12.0f) {
                    elide_text_exact(df, macro_dir_sz, buf, sizeof(buf), dir_part.c_str(), title_w);
                    dl->AddText(df, macro_dir_sz, ImVec2(p0.x + pad_x, ty),
                                in_tgt ? IM_COL32(135, 158, 190, 215) : IM_COL32(105, 115, 130, 75), buf);
                    ty += macro_dir_sz + 1.5f;
                }

                if (title_w > 10.0f) {
                    elide_text_exact(cmf, card_title_sz, buf, sizeof(buf), base_part.c_str(), title_w);
                    dl->AddText(cmf, card_title_sz, ImVec2(p0.x + pad_x, ty),
                                in_tgt ? IM_COL32(246, 250, 255, 255) : IM_COL32(140, 150, 165, 95), buf);
                    ty += card_title_sz + 2.0f;
                }

                if (show_stats && text_w > 16.0f) {
                    char stats[128];
                    uint32_t hfid = container_file_idx(c);
                    const FileHistoryStats *hs = active_file_stats(hfid);
                    bool show_tl_diff = tl_active && hfid < st.timeline.file_deltas.size() &&
                                        st.timeline.file_deltas[hfid].status != 0 &&
                                        (st.color_lens == ColorLens::DiffStatus || st.timeline.dim_unaffected);
                    bool show_git_info = (hs && hs->commit_count > 0) &&
                                         (st.view_mode == ViewMode::Buoyancy ||
                                          st.color_lens == ColorLens::ActivityHeat ||
                                          st.color_lens == ColorLens::AgeSediment ||
                                          st.color_lens == ColorLens::BlameAuthor);
                    if (show_tl_diff) {
                        const auto &td = st.timeline.file_deltas[hfid];
                        const char *anm = (td.author_idx >= 0 && td.author_idx < (int)st.git_history.authors.size())
                                        ? st.git_history.authors[td.author_idx].name.c_str() : "";
                        if (td.added > 0 || td.deleted > 0) {
                            snprintf(stats, sizeof(stats), "+%d/-%d%s%s", td.added, td.deleted,
                                     anm[0] ? "  " : "", anm);
                        } else {
                            const char *st_lbl = (td.status == 'A') ? "+NEW" : (td.status == 'D') ? "-DEL" : "~MOD";
                            snprintf(stats, sizeof(stats), "%s%s%s", st_lbl, anm[0] ? "  " : "", anm);
                        }
                    } else if (show_git_info) {
                        char age_s[24]; viewer_format_age(hs->age_days, age_s, sizeof(age_s));
                        if (st.color_lens == ColorLens::BlameAuthor && hs->dominant_author >= 0 &&
                            hs->dominant_author < (int)st.git_history.authors.size()) {
                            int pct = hs->author_shares.empty() ? 100 : (int)(hs->author_shares[0].second * 100.0f + 0.5f);
                            snprintf(stats, sizeof(stats), "%s (%d%%) | %dc | %s",
                                     st.git_history.authors[hs->dominant_author].name.c_str(), pct, hs->commit_count, age_s);
                        } else {
                            snprintf(stats, sizeof(stats), "%s | %dc | +%d/-%d%s%s",
                                     age_s, hs->commit_count, hs->lines_added, hs->lines_deleted,
                                     hs->is_fossil ? " [FOSSIL]" : "",
                                     hs->thrash_score >= 0.6f ? " [THRASH]" : "");
                        }
                    } else if (c.is_struct_container) {
                        char bstr[32];
                        viewer_format_bytes((uint32_t)c.total_loc, bstr, sizeof(bstr));
                        if (c.is_class_container && c.func_count > 0)
                            snprintf(stats, sizeof(stats), "%s | %df | %dm", bstr, c.struct_count, c.func_count);
                        else if (c.writer_count > 0 || c.reader_count > 0)
                            snprintf(stats, sizeof(stats), "%s | %df | W:%d R:%d", bstr, c.struct_count, c.writer_count, c.reader_count);
                        else
                            snprintf(stats, sizeof(stats), "%s | %df", bstr, c.struct_count);
                    } else if (c.is_header) {
                        snprintf(stats, sizeof(stats), "%d structs | %d fn", c.struct_count, c.func_count);
                    } else {
                        snprintf(stats, sizeof(stats), "%d LOC | %d fn | %d st", c.total_loc, c.func_count, c.struct_count);
                    }
                    elide_text_exact(csf, card_sub_sz, buf, sizeof(buf), stats, text_w);
                    dl->AddText(csf, card_sub_sz, ImVec2(p0.x + pad_x, ty),
                                in_tgt ? (show_git_info ? IM_COL32(230, 212, 162, 240) : IM_COL32(155, 182, 214, 235))
                                       : IM_COL32(115, 125, 140, 80), buf);
                    ty += card_sub_sz + 4.0f;
                }

                /* Show doc comment preview right in the blank card space + subtle mint DOC badge */
                if (macro_doc_ptr) {
                    const std::string &doc = *macro_doc_ptr;
                    if (show_doc_badge) {
                        float dbsz = 8.5f * fs;
                        ImFont *dbf = pick_font(st, dbsz);
                        ImVec2 dts = dbf->CalcTextSizeA(dbsz, FLT_MAX, 0.0f, "DOC");
                        ImVec2 db0(p1.x - dts.x - 10.0f, p0.y + 4.0f);
                        ImVec2 db1(p1.x - 4.0f, p0.y + 4.0f + dbsz + 3.0f);
                        dl->AddRectFilled(db0, db1, IM_COL32(28, 92, 78, std::min(220, alpha)), 3.0f);
                        dl->AddText(dbf, dbsz, ImVec2(db0.x + 3.0f, db0.y + 1.0f),
                                    IM_COL32(175, 245, 218, std::min(245, alpha + 15)), "DOC");
                    }
                    /* Multi-line wrapped doc summary + clickable See: links in remaining blank card interior */
                    float doc_bot = p1.y - bot_pad - 2.0f;
                    float doc_sz = std::max(8.5f * fs, std::min(11.5f * fs, card_sub_sz));
                    if (ty + doc_sz + 4.0f <= doc_bot && text_w >= 82.0f) {
                        ImFont *docf = pick_font(st, doc_sz);
                        bool has_refs = !st.nodes[doc_ni].doc_refs.empty();
                        float text_bot = has_refs ? std::max(ty + doc_sz + 2.0f, doc_bot - 20.0f * fs) : doc_bot;
                        ImVec2 wrapped_sz = docf->CalcTextSizeA(doc_sz, FLT_MAX, text_w, doc.c_str());
                        dl->PushClipRect(ImVec2(p0.x + pad_x, ty), ImVec2(p1.x - pad_x, text_bot), true);
                        dl->AddText(docf, doc_sz, ImVec2(p0.x + pad_x, ty),
                                    in_tgt ? IM_COL32(148, 206, 184, 210) : IM_COL32(105, 130, 120, 75),
                                    doc.c_str(), nullptr, text_w);
                        dl->PopClipRect();
                        if (has_refs) {
                            float see_y = std::min(text_bot + 2.0f, ty + wrapped_sz.y + 4.0f);
                            draw_see_pills(ImVec2(p0.x + pad_x, see_y), text_w, doc_bot, doc_ni, alpha, hit_see_macro);
                        }
                    }
                }
            }
            if (ci < container_notes.size() && container_notes[ci].count > 0) {
                std::string pill = format_note_pill(container_notes[ci].first_note, container_notes[ci].count);
                draw_note_pill(dl, pick_font(st, 11.0f * fs), 11.0f * fs, ImVec2(p1.x, p0.y), pill.c_str());
            }
            if (draw_lang_pill) {
                const char *ln = viewer_lang_name(clk);
                if (ln && ln[0]) {
                    float lsz = 9.5f * fs;
                    ImFont *lpf = pick_font(st, lsz);
                    ImVec2 ts = lpf->CalcTextSizeA(lsz, FLT_MAX, 0.0f, ln);
                    float lph = lsz + 3.0f * fs;
                    ImVec2 lb0(p0.x + 8.0f, p1.y - lph - 4.0f);
                    ImVec2 lb1(lb0.x + ts.x + 8.0f, p1.y - 4.0f);
                    dl->AddRectFilled(lb0, lb1, lang_accent_col(clk, std::min(190, alpha)), 3.0f);
                    dl->AddText(lpf, lsz, ImVec2(lb0.x + 4.0f, lb0.y + 1.0f), IM_COL32(16, 18, 22, 255), ln);
                }
            }
            if (draw_mod_pill) {
                bool is_add = (!c.is_struct_container && c.id < st.file_changed.size() && st.file_changed[c.id] == (uint8_t)DiffKind::Added);
                const char *badge = is_add ? "ADD" : "MOD";
                float msz = 10.0f * fs;
                ImFont *mpf = pick_font(st, msz);
                ImVec2 ts = mpf->CalcTextSizeA(msz, FLT_MAX, 0.0f, badge);
                float mph = msz + 3.0f * fs;
                ImVec2 mb0(p1.x - ts.x - 10.0f, p1.y - mph - 4.0f);
                ImVec2 mb1(p1.x - 4.0f, p1.y - 4.0f);
                dl->AddRectFilled(mb0, mb1, is_add ? IM_COL32(34, 156, 88, 235) : IM_COL32(178, 122, 34, 235), 3.0f);
                dl->AddText(mpf, msz, ImVec2(mb0.x + 3.0f, mb0.y + 1.0f), IM_COL32(250, 252, 246, 255), badge);
            }

            /* Stacked author-ownership bar along bottom edge in BlameAuthor lens (respects timeline!) */
            const FileHistoryStats *bl_hs = (st.color_lens == ColorLens::BlameAuthor && cw >= 24.0f && ch >= 16.0f)
                                          ? active_file_stats(container_file_idx(c)) : nullptr;
            if (bl_hs && !bl_hs->author_shares.empty()) {
                const auto &shares = bl_hs->author_shares;
                float bx = p0.x + 3.0f, bw_bar = cw - 6.0f;
                for (size_t ai = 0; ai < shares.size() && ai < 5; ai++) {
                    float sw = bw_bar * shares[ai].second;
                    if (sw < 1.5f) continue;
                    ImU32 acol = viewer_author_border_col(shares[ai].first, st.git_history, alpha);
                    dl->AddRectFilled(ImVec2(bx, p1.y - 4.5f), ImVec2(bx + sw, p1.y - 1.5f), acol);
                    bx += sw;
                }
            }
        }

        /* 0e. Flow Column / Band Labels drawn as crisp pills on top so cards never obscure them */
        float prev_shelf_lbl_y1 = -1e9f;
        float prev_col_lbl_x1   = -1e9f;
        for (size_t tbi = 0; tbi < st.tier_bands.size(); tbi++) {
            const auto &tb = st.tier_bands[tbi];
            ImVec2 ts = df->CalcTextSizeA(macro_dir_sz, FLT_MAX, 0.0f, tb.label.c_str());
            if (tb.is_column) {
                ImVec2 p0 = w2s(st, origin, tb.x0, tb.y0);
                ImVec2 p1 = w2s(st, origin, tb.x1, tb.y1);
                if (p1.x < origin.x || p0.x > clip_max.x || p1.y < origin.y || p0.y > clip_max.y) continue;
                float pill_h = macro_dir_sz + 5.0f;
                float lx = std::max(origin.x + 6.0f, p0.x + 4.0f);
                if (lx < prev_col_lbl_x1 + 4.0f) lx = prev_col_lbl_x1 + 4.0f;
                /* Allow column pill to use the empty gap before the next column so narrow 1-file columns don't truncate! */
                float max_pill_right = clip_max.x - 6.0f;
                for (size_t nj = tbi + 1; nj < st.tier_bands.size(); nj++) {
                    if (st.tier_bands[nj].is_column) {
                        float nx = w2s(st, origin, st.tier_bands[nj].x0, st.tier_bands[nj].y0).x;
                        if (nx > lx + 20.0f) { max_pill_right = std::min(max_pill_right, nx - 4.0f); break; }
                    }
                }
                float col_vis_w = std::max(28.0f, max_pill_right - lx);
                elide_text_exact(df, macro_dir_sz, buf, sizeof(buf), tb.label.c_str(), col_vis_w - 10.0f);
                ImVec2 ets = df->CalcTextSizeA(macro_dir_sz, FLT_MAX, 0.0f, buf);
                float tab_clearance = (185.0f * st.cam.zoom < 13.0f && !st.cluster_hulls.empty()) ? 14.0f : 3.0f;
                float ly = std::max(origin.y + 4.0f, p0.y - pill_h - tab_clearance);
                ImVec2 b0(lx, ly);
                ImVec2 b1(lx + ets.x + 10.0f, ly + pill_h);
                prev_col_lbl_x1 = b1.x;
                dl->AddRectFilled(b0, b1, IM_COL32(18, 22, 32, 236), 4.0f);
                dl->AddRect(b0, b1, IM_COL32(62, 82, 118, 190), 4.0f, 0, 1.0f);
                dl->AddText(df, macro_dir_sz, ImVec2(b0.x + 5.0f, b0.y + 2.0f),
                            IM_COL32(158, 192, 236, 245), buf);
            } else {
                ImVec2 p0 = w2s(st, origin, 0.0f, tb.y0);
                ImVec2 p1 = w2s(st, origin, 0.0f, tb.y1);
                if (p1.y < origin.y || p0.y > clip_max.y) continue;
                float pill_h = macro_dir_sz + 4.0f;
                float ly = std::max(origin.y + 4.0f, p0.y - macro_dir_sz * 0.5f - 2.0f);
                if (ly < prev_shelf_lbl_y1 + 3.0f) ly = prev_shelf_lbl_y1 + 3.0f;
                prev_shelf_lbl_y1 = ly + pill_h;
                ImVec2 b0(origin.x + 10.0f, ly);
                ImVec2 b1(origin.x + 10.0f + ts.x + 10.0f, ly + pill_h);
                dl->AddRectFilled(b0, b1, IM_COL32(18, 21, 28, 232), 4.0f);
                dl->AddRect(b0, b1, IM_COL32(54, 66, 88, 175), 4.0f, 0, 1.0f);
                dl->AddText(df, macro_dir_sz, ImVec2(b0.x + 5.0f, b0.y + 1.5f),
                            IM_COL32(142, 172, 214, 235), tb.label.c_str());
            }
        }

        if (hovered && hit_see_macro >= 0 && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            draw_node_tooltip(hit_see_macro, "See also (click to jump):");
        } else if (hovered && hit_container >= 0 && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            const auto &c = st.containers[hit_container];
            ImGui::BeginTooltip();
            ImGui::TextColored(ImVec4(0.6f, 0.85f, 1.0f, 1.0f), "%s", c.title.c_str());
            if (c.is_struct_container) {
                char bstr[32]; viewer_format_bytes((uint32_t)c.total_loc, bstr, sizeof(bstr));
                ImGui::Text("%s | %d fields | %d funcs (click to zoom in)", bstr, c.struct_count, c.func_count);
            } else {
                ImGui::Text("%d LOC | %d funcs | %d structs (click to zoom in)", c.total_loc, c.func_count, c.struct_count);
                if (const FileHistoryStats *ths = active_file_stats(c.id)) {
                    const auto &hs = *ths;
                    if (hs.commit_count > 0) {
                        char age_s[32]; viewer_format_age(hs.age_days, age_s, sizeof(age_s));
                        const char *anm = (hs.dominant_author >= 0 && hs.dominant_author < (int)st.git_history.authors.size())
                                        ? st.git_history.authors[hs.dominant_author].name.c_str() : "?";
                        ImGui::TextColored(ImVec4(0.88f, 0.78f, 0.52f, 1.0f),
                                           "Git: %s | %d commits (+%d/-%d) | %s%s%s",
                                           age_s, hs.commit_count, hs.lines_added, hs.lines_deleted, anm,
                                           hs.is_fossil ? " [FOSSIL]" : "",
                                           hs.thrash_score >= 0.6f ? " [THRASH]" : "");
                    }
                }
                int shown_out = 0;
                for (const auto &fe : st.file_agg_edges) {
                    if (fe.from_container == hit_container && shown_out < 6) {
                        if (shown_out == 0) ImGui::Separator();
                        const char *tname = st.containers[fe.to_container].title.c_str();
                        ImGui::TextColored(fe.is_backedge ? ImVec4(0.96f, 0.68f, 0.30f, 1.0f) : ImVec4(0.75f, 0.86f, 0.96f, 1.0f),
                                           "-> %s  (%dC / %dR / %dW)%s",
                                           tname, fe.call_count, fe.read_count, fe.mutate_count,
                                           fe.is_backedge ? " [cycle]" : "");
                        shown_out++;
                    }
                }
            }
            ImGui::EndTooltip();
        } else if (hovered && hov_file_edge >= 0 && hov_file_edge < (int)st.file_agg_edges.size() &&
                   !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            const auto &fe = st.file_agg_edges[hov_file_edge];
            const auto &ca = st.containers[fe.from_container];
            const auto &cb = st.containers[fe.to_container];
            uint8_t fed = (tl_active && st.timeline.node_deltas_ready &&
                           (size_t)hov_file_edge < st.timeline.file_edge_deltas.size())
                        ? st.timeline.file_edge_deltas[hov_file_edge] : 0;
            ImGui::BeginTooltip();
            if (fed == 1)      ImGui::TextColored(ImVec4(0.28f, 0.94f, 0.56f, 1.0f), "[+ ADDED CONNECTION]");
            else if (fed == 2) ImGui::TextColored(ImVec4(0.96f, 0.36f, 0.40f, 1.0f), "[- REMOVED CONNECTION]");
            else if (fed == 3) ImGui::TextColored(ImVec4(0.96f, 0.80f, 0.32f, 1.0f), "[~ MODIFIED CONNECTION]");
            ImGui::TextColored(ImVec4(0.70f, 0.88f, 1.0f, 1.0f), "%s  ->  %s", ca.title.c_str(), cb.title.c_str());
            ImGui::TextDisabled("%d calls | %d reads | %d writes%s",
                                fe.call_count, fe.read_count, fe.mutate_count,
                                fe.is_backedge ? " (cycle)" : "");
            if (tl_active && st.timeline.node_deltas_ready) {
                uint32_t fa = container_file_idx(ca), fb = container_file_idx(cb);
                int listed = 0;
                for (size_t ei = 0; ei < st.agg_edges.size() && ei < st.timeline.edge_deltas.size() && listed < 6; ei++) {
                    uint8_t es = st.timeline.edge_deltas[ei];
                    if (es == 0) continue;
                    const AggEdge &ae = st.agg_edges[ei];
                    const GraphNode &na = st.nodes[ae.from_node], &nb = st.nodes[ae.to_node];
                    uint32_t efa = na.is_struct ? st.idx.structs[na.row_idx].file_idx : st.idx.funcs[na.row_idx].file_idx;
                    uint32_t efb = nb.is_struct ? st.idx.structs[nb.row_idx].file_idx : st.idx.funcs[nb.row_idx].file_idx;
                    if (efa != fa || efb != fb) continue;
                    if (listed == 0) ImGui::Separator();
                    const char *fn_a = na.is_struct ? st.idx.structs[na.row_idx].name : st.idx.funcs[na.row_idx].name;
                    const char *fn_b = nb.is_struct ? st.idx.structs[nb.row_idx].name : st.idx.funcs[nb.row_idx].name;
                    ImVec4 ec = (es == 1) ? ImVec4(0.32f, 0.92f, 0.56f, 1.0f)
                              : (es == 2) ? ImVec4(0.96f, 0.38f, 0.42f, 1.0f)
                              : ImVec4(0.96f, 0.80f, 0.36f, 1.0f);
                    const char *ep = (es == 1) ? "+" : (es == 2 ? "-" : "~");
                    ImGui::TextColored(ec, "%s %s -> %s%s%s", ep, fn_a ? fn_a : "?", fn_b ? fn_b : "?",
                                       ae.label[0] ? "  [" : "", ae.label[0] ? ae.label : "");
                    if (ae.label[0]) { ImGui::SameLine(0, 0); ImGui::TextColored(ec, "]"); }
                    listed++;
                }
            }
            ImGui::EndTooltip();
        }

        bool clicked = hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                       ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x == 0.0f &&
                       ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).y == 0.0f;
        if (clicked && hit_see_macro >= 0) {
            viewer_select_node(st, hit_see_macro, true);
        } else if (clicked && hit_container >= 0) {
            zoom_to_container(hit_container);
        }

        /* Right-click on any zoomed-out File/Module, Struct card, or Macro Arrow (no prior selection required!) */
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            if (hit_container >= 0) {
                const auto &c = st.containers[hit_container];
                st.ctx_node = -1;
                st.ctx_edge = -1;
                st.ctx_file = INDEX_INVALID_IDX;
                st.ctx_container = hit_container;
                if (c.is_struct_container && c.id < st.struct_to_node.size() && st.struct_to_node[c.id] >= 0) {
                    st.ctx_node = st.struct_to_node[c.id];
                } else if (!c.is_struct_container && c.id < st.idx.file_count) {
                    st.ctx_file = c.id;
                }
                if (st.ctx_node >= 0 || st.ctx_file != INDEX_INVALID_IDX) {
                    ImGui::OpenPopup("##canvas_ctx");
                }
            } else if (hov_file_edge >= 0 && hov_file_edge < (int)st.file_agg_edges.size()) {
                const auto &fe = st.file_agg_edges[hov_file_edge];
                uint32_t fa = container_file_idx(st.containers[fe.from_container]);
                uint32_t fb = container_file_idx(st.containers[fe.to_container]);
                int picked_edge = -1;
                for (size_t ei = 0; ei < st.agg_edges.size(); ei++) {
                    const AggEdge &ae = st.agg_edges[ei];
                    const GraphNode &na = st.nodes[ae.from_node], &nb = st.nodes[ae.to_node];
                    uint32_t efa = na.is_struct ? st.idx.structs[na.row_idx].file_idx : st.idx.funcs[na.row_idx].file_idx;
                    uint32_t efb = nb.is_struct ? st.idx.structs[nb.row_idx].file_idx : st.idx.funcs[nb.row_idx].file_idx;
                    if (efa != fa || efb != fb) continue;
                    if (tl_active && st.timeline.node_deltas_ready && ei < st.timeline.edge_deltas.size() && st.timeline.edge_deltas[ei] != 0) {
                        picked_edge = (int)ae.first_edge_idx;
                        break;
                    }
                    if (picked_edge < 0) picked_edge = (int)ae.first_edge_idx;
                }
                if (picked_edge >= 0) {
                    st.ctx_node = -1;
                    st.ctx_file = INDEX_INVALID_IDX;
                    st.ctx_container = -1;
                    st.ctx_edge = picked_edge;
                    ImGui::OpenPopup("##canvas_ctx");
                }
            }
        }
        draw_lens_legend();
        draw_busy_banner(); draw_timeline_bar();
        draw_canvas_context_menu();
        dl->PopClipRect();
        return;
    }

    /* 0. Subtle Subsystem Hulls behind detail containers so subsystem context persists when zoomed in */
    for (const auto &ch : st.cluster_hulls) {
        ImVec2 hp0 = w2s(st, origin, ch.x0, ch.y0);
        ImVec2 hp1 = w2s(st, origin, ch.x1, ch.y1);
        if (hp1.x < origin.x || hp0.x > clip_max.x || hp1.y < origin.y || hp0.y > clip_max.y) continue;
        dl->AddRectFilled(hp0, hp1, IM_COL32(20, 26, 38, 92), 12.0f);
        dl->AddRect(hp0, hp1, IM_COL32(60, 86, 126, 130), 12.0f, 0, 1.2f);
        float avail_hull_hdr = 185.0f * st.cam.zoom;
        if (hp1.x - hp0.x > 48.0f) {
            if (avail_hull_hdr >= 13.0f * fs) {
                float dhsz = std::max(9.0f * fs, std::min(g_hdr_sz, avail_hull_hdr - 6.0f));
                ImFont *dhf = pick_font(st, dhsz);
                char hlbl[160];
                snprintf(hlbl, sizeof(hlbl), "SUBSYSTEM: %s (%d files · %d LOC)", ch.label.c_str(), ch.file_count, ch.total_loc);
                elide_text_exact(dhf, dhsz, buf, sizeof(buf), hlbl, (hp1.x - hp0.x) - 20.0f);
                dl->AddText(dhf, dhsz, ImVec2(hp0.x + 10.0f, hp0.y + 5.0f), IM_COL32(142, 178, 224, 220), buf);
            } else {
                float dhsz = 9.0f * fs;
                ImFont *dhf = pick_font(st, dhsz);
                char hlbl[160];
                snprintf(hlbl, sizeof(hlbl), "%s (%df)", ch.label.c_str(), ch.file_count);
                elide_text_exact(dhf, dhsz, buf, sizeof(buf), hlbl, (hp1.x - hp0.x) - 10.0f);
                if (buf[0]) {
                    ImVec2 ts = dhf->CalcTextSizeA(dhsz, FLT_MAX, 0.0f, buf);
                    ImVec2 t0(hp0.x + 2.0f, hp0.y - dhsz - 2.5f);
                    ImVec2 t1(std::min(hp1.x - 2.0f, t0.x + ts.x + 10.0f), hp0.y + 1.0f);
                    dl->AddRectFilled(t0, t1, IM_COL32(28, 40, 62, 220), 4.0f, ImDrawFlags_RoundCornersTop);
                    dl->AddText(dhf, dhsz, ImVec2(t0.x + 5.0f, t0.y + 1.5f), IM_COL32(174, 204, 242, 235), buf);
                }
            }
        }
    }

    /* 1. Draw File/TU, StructPrimacy, or Classes containers & collect visible containers for O(visible) culling */
    int hit_container_detail = -1;
    int hit_see_detail = -1;
    std::vector<int> visible_containers;
    visible_containers.reserve(128);
    {
        MC_PROF_SCOPE("canvas_detail_containers");
        if (use_sdf) {
            /* First pass: collect visible containers and push all non-solo container rects into 1 GPU SDF batch! */
            for (size_t ci = 0; ci < st.containers.size(); ci++) {
                const auto &c = st.containers[ci];
                bool in_tgt = viewer_container_in_active_target(st, c);
                if (!in_tgt && st.hide_out_of_target) continue;

                ImVec2 p0 = w2s(st, origin, c.x0, c.y0);
                ImVec2 p1 = w2s(st, origin, c.x1, c.y1);
                if (p1.x < origin.x || p0.x > clip_max.x || p1.y < origin.y || p0.y > clip_max.y) continue;
                visible_containers.push_back((int)ci);
                if (c.solo_struct) continue;

                int ca = in_tgt ? 190 : 35;
                float tl_flash = 0.0f;
                uint32_t cfid = container_file_idx(c);
                if (tl_active && cfid < st.timeline.file_alpha.size()) {
                    float fa = st.timeline.file_alpha[cfid];
                    if (fa < 0.03f) continue;
                    ca = (int)(ca * fa);
                    tl_flash = st.timeline.file_flash[cfid];
                    if ((st.timeline.dim_unaffected || st.color_lens == ColorLens::DiffStatus) &&
                        cfid < st.timeline.file_touched.size() && !st.timeline.file_touched[cfid]) {
                        ca = std::min(ca, 92);
                    }
                }
                ImU32 fill = 0, border = 0;
                if (st.color_lens != ColorLens::Role) {
                    compute_container_lens_colors(c, false, false, ca, fill, border);
                } else {
                    fill = c.is_header ? IM_COL32(24, 30, 44, ca)
                         : c.is_struct_container ? IM_COL32(22, 27, 38, ca)
                         : IM_COL32(21, 24, 32, ca);
                    border = c.is_header ? IM_COL32(75, 115, 175, ca)
                           : c.is_class_container ? IM_COL32(82, 118, 172, ca)
                           : IM_COL32(55, 65, 85, ca);
                }
                if (tl_flash > 0.05f) {
                    border = IM_COL32(255, 224, 96, (int)(255 * std::min(1.0f, 0.5f + tl_flash)));
                }
                LangKind dlk = viewer_container_lang(st, c);

                SdfRectInstance ri = {};
                ri.x0 = p0.x; ri.y0 = p0.y; ri.x1 = p1.x; ri.y1 = p1.y;
                ri.fill_col = fill;
                ri.border_col = border;
                ri.radius = std::min(10.0f, std::min(p1.x - p0.x, p1.y - p0.y) * 0.25f);
                ri.border_px = 1.3f;
                if (dlk != LangKind::Unknown && (!c.is_struct_container || c.is_class_container)) {
                    ri.left_col = lang_accent_col(dlk, ca);
                    ri.left_px = 4.5f;
                }
                sdf_push_rect(ri);
            }
            sdf_flush_batch(dl, origin, clip_max);
        }

        size_t n_iter = use_sdf ? visible_containers.size() : st.containers.size();
        for (size_t idx_c = 0; idx_c < n_iter; idx_c++) {
        size_t ci = use_sdf ? (size_t)visible_containers[idx_c] : idx_c;
        const auto &c = st.containers[ci];
        bool in_tgt = viewer_container_in_active_target(st, c);
        if (!use_sdf && !in_tgt && st.hide_out_of_target) continue;

        ImVec2 p0 = w2s(st, origin, c.x0, c.y0);
        ImVec2 p1 = w2s(st, origin, c.x1, c.y1);
        if (!use_sdf) {
            if (p1.x < origin.x || p0.x > clip_max.x || p1.y < origin.y || p0.y > clip_max.y) continue;
            visible_containers.push_back((int)ci);
        }
        if (c.solo_struct) continue; /* solo structs draw their own card directly at LOD >= 1 */

        if (hovered && !c.is_struct_container &&
            io.MousePos.x >= p0.x && io.MousePos.x <= p1.x &&
            io.MousePos.y >= p0.y && io.MousePos.y <= p1.y) {
            hit_container_detail = (int)ci;
        }

        int ca = in_tgt ? 190 : 35;
        if (tl_active) {
            uint32_t cfid2 = container_file_idx(c);
            if (cfid2 < st.timeline.file_alpha.size()) {
                float fa2 = st.timeline.file_alpha[cfid2];
                if (fa2 < 0.03f) continue;
                ca = (int)(ca * fa2);
                if ((st.timeline.dim_unaffected || st.color_lens == ColorLens::DiffStatus) &&
                    cfid2 < st.timeline.file_touched.size() && !st.timeline.file_touched[cfid2]) {
                    ca = std::min(ca, 108);
                }
            }
        }
        LangKind dlk = viewer_container_lang(st, c);
        if (!use_sdf) {
            ImU32 fill = c.is_header ? IM_COL32(24, 30, 44, ca)
                       : c.is_struct_container ? IM_COL32(22, 27, 38, ca)
                       : IM_COL32(21, 24, 32, ca);
            ImU32 border = c.is_header ? IM_COL32(75, 115, 175, ca) : IM_COL32(55, 65, 85, ca);
            dl->AddRectFilled(p0, p1, fill, 10.0f);
            if (dlk != LangKind::Unknown && (!c.is_struct_container || c.is_class_container)) {
                dl->AddRectFilled(p0, ImVec2(std::min(p1.x, p0.x + 4.5f), p1.y),
                                  lang_accent_col(dlk, ca), 10.0f, ImDrawFlags_RoundCornersLeft);
            }
            dl->AddRect(p0, p1, border, 10.0f, 0, 1.3f);
        }

        float cw = p1.x - p0.x, ch = p1.y - p0.y;
            /* UML Class Card header in Classes view */
            if (c.is_class_container && !c.solo_struct && cw > 60.0f && ch > 28.0f) {
                float hdr_px = 52.0f * st.cam.zoom;
                if (hdr_px >= 10.0f) {
                    float csz = std::max(9.0f, std::min(g_hdr_sz, hdr_px - 4.0f));
                    ImFont *cf = pick_font(st, csz);
                    char chdr[192];
                    if (hdr_px >= 24.0f)
                        snprintf(chdr, sizeof(chdr), "class %s  (%df · %dm · %s)",
                                 c.title.c_str(), c.struct_count, c.func_count, c.subtitle.c_str());
                    else
                        snprintf(chdr, sizeof(chdr), "class %s", c.title.c_str());
                    elide_text_exact(cf, csz, buf, sizeof(buf), chdr, cw - 18.0f);
                    dl->AddText(cf, csz, ImVec2(p0.x + 10.0f, p0.y + 6.0f),
                                in_tgt ? IM_COL32(182, 212, 255, 245) : IM_COL32(120, 130, 145, 70), buf);
                    dl->AddLine(ImVec2(p0.x + 6.0f, p0.y + std::min(ch - 2.0f, csz + 10.0f)),
                                ImVec2(p1.x - 6.0f, p0.y + std::min(ch - 2.0f, csz + 10.0f)),
                                IM_COL32(75, 110, 165, ca), 1.0f);
                }
            }
            /* Producer -> State -> Consumer lane backdrops & headers inside StructPrimacy containers */
            if (c.is_struct_container && !c.is_class_container && !c.solo_struct && (c.writer_count > 0 || c.reader_count > 0) && cw > 90.0f && ch > 44.0f) {
            float lane_hdr_px = 42.0f * st.cam.zoom;
            float lsz = std::max(8.5f * fs, std::min(13.0f * fs, std::min(g_sub_sz, lane_hdr_px - 4.0f)));
            bool show_lane_txt = (lane_hdr_px >= 12.0f);
            if (c.writer_count > 0) {
                ImVec2 wp0 = ImVec2(p0.x + 6.0f, p0.y + 6.0f);
                ImVec2 wp1 = ImVec2(w2s(st, origin, c.struct_x0 - 10.0f, c.y1).x, p1.y - 6.0f);
                if (wp1.x > wp0.x + 24.0f) {
                    dl->AddRectFilled(wp0, wp1, IM_COL32(82, 34, 38, (ca * 2) / 5), 6.0f);
                    dl->AddRect(wp0, wp1, IM_COL32(185, 86, 86, ca / 2), 6.0f, 0, 1.0f);
                    if (show_lane_txt) {
                        snprintf(buf, sizeof(buf), "WRITERS (%d) ->", c.writer_count);
                        elide_text_exact(sub_font, lsz, buf, sizeof(buf), buf, (wp1.x - wp0.x) - 10.0f);
                        dl->AddText(sub_font, lsz, ImVec2(wp0.x + 6.0f, wp0.y + 3.0f), IM_COL32(238, 148, 142, ca), buf);
                    }
                }
            }
            if (c.reader_count > 0) {
                ImVec2 rp0 = ImVec2(w2s(st, origin, c.struct_x1 + 10.0f, c.y0).x, p0.y + 6.0f);
                ImVec2 rp1 = ImVec2(p1.x - 6.0f, p1.y - 6.0f);
                if (rp1.x > rp0.x + 24.0f) {
                    dl->AddRectFilled(rp0, rp1, IM_COL32(30, 56, 88, (ca * 2) / 5), 6.0f);
                    dl->AddRect(rp0, rp1, IM_COL32(86, 152, 224, ca / 2), 6.0f, 0, 1.0f);
                    if (show_lane_txt) {
                        snprintf(buf, sizeof(buf), "-> READERS (%d)", c.reader_count);
                        elide_text_exact(sub_font, lsz, buf, sizeof(buf), buf, (rp1.x - rp0.x) - 10.0f);
                        dl->AddText(sub_font, lsz, ImVec2(rp0.x + 6.0f, rp0.y + 3.0f), IM_COL32(150, 204, 248, ca), buf);
                    }
                }
            }
        }
        float file_hdr_px = 54.0f * st.cam.zoom;
        if (!c.is_struct_container && cw > 32.0f && ch > 14.0f && file_hdr_px >= 10.0f) {
            float fhdr_sz = std::max(8.5f, std::min(g_hdr_sz, file_hdr_px - 4.0f));
            ImFont *fhf = pick_font(st, fhdr_sz);
            const char *ln = viewer_lang_name(dlk);
            char hdr[192];
            if (ln && ln[0]) snprintf(hdr, sizeof(hdr), "[%s] %s", ln, c.title.c_str());
            else snprintf(hdr, sizeof(hdr), "%s", c.title.c_str());
            elide_text_exact(fhf, fhdr_sz, buf, sizeof(buf), hdr, cw - 16.0f);
            if (file_hdr_px >= 14.0f) {
                dl->AddText(fhf, fhdr_sz, ImVec2(p0.x + 10.0f, p0.y + 4.0f), IM_COL32(190, 210, 238, 240), buf);
            } else if (buf[0]) {
                /* Zoomed out (e.g. Codepath fit): perch container title as a compact folder-tab so it never overlaps children! */
                float tsz_px = 9.5f * fs;
                ImFont *tf = pick_font(st, tsz_px);
                ImVec2 tts = tf->CalcTextSizeA(tsz_px, FLT_MAX, 0.0f, buf);
                ImVec2 t0(p0.x + 3.0f, p0.y - tsz_px - 3.5f);
                ImVec2 t1(std::min(p1.x - 3.0f, t0.x + tts.x + 10.0f), p0.y + 1.0f);
                dl->AddRectFilled(t0, t1, IM_COL32(24, 32, 48, 230), 4.0f, ImDrawFlags_RoundCornersTop);
                dl->AddText(tf, tsz_px, ImVec2(t0.x + 5.0f, t0.y + 1.5f), IM_COL32(190, 214, 244, 245), buf);
            }

            auto df_it = direct_file_notes.find(c.id);
            if (df_it != direct_file_notes.end() && df_it->second.count > 0) {
                std::string pill = format_note_pill(df_it->second.first_note, df_it->second.count);
                float npsz = std::max(10.5f * fs, std::min(13.0f * fs, g_sub_sz));
                draw_note_pill(dl, pick_font(st, npsz), npsz, ImVec2(p1.x, p0.y), pill.c_str());
            }

            /* LOD >= 1: compact 1-line #include summary (only when header band has room so it never overlaps children) */
            if (lod >= 1 && !c.includes.empty() && file_hdr_px >= fhdr_sz + g_sub_sz + 10.0f) {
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
                elide_text_exact(sub_font, g_sub_sz, buf, sizeof(buf), inc_line.c_str(), cw - 20.0f);
                dl->AddText(sub_font, g_sub_sz, ImVec2(p0.x + 10.0f, p0.y + 6.0f + fhdr_sz), IM_COL32(130, 155, 190, 215), buf);
            }
        }

        /* Keep container doc comment + clickable See: links visible in dead space when zoomed in! */
        if (cw >= 220.0f && ch >= 90.0f) {
            int doc_ni = -1;
            if (c.is_struct_container && c.id < st.struct_to_node.size()) doc_ni = st.struct_to_node[c.id];
            else if (!c.is_struct_container && !c.node_indices.empty()) {
                for (int ni : c.node_indices) {
                    if (st.nodes[ni].is_struct) { doc_ni = ni; break; }
                }
                if (doc_ni < 0) doc_ni = c.node_indices[0];
            }
            if (doc_ni >= 0) {
                const std::string &doc = viewer_node_doc_comment(st, doc_ni);
                if (!doc.empty()) {
                    float dsz = std::max(10.0f * fs, std::min(13.0f * fs, g_sub_sz));
                    ImFont *docf = pick_font(st, dsz);
                    float box_x = 0.0f, box_y = 0.0f, box_w = 0.0f, box_max_h = 0.0f;
                    bool placed = false;

                    /* Place doc box strictly in true dead space (never behind child cards!) */
                    if (doc_ni < (int)st.nodes.size()) {
                        const GraphNode &sn = st.nodes[doc_ni];
                        ImVec2 sp0 = w2s(st, origin, sn.x - sn.w * 0.5f, sn.y - sn.h * 0.5f);
                        ImVec2 sp1 = w2s(st, origin, sn.x + sn.w * 0.5f, sn.y + sn.h * 0.5f);
                        float right_space = (p1.x - sp1.x) - 18.0f;
                        float left_space  = (sp0.x - p0.x) - 18.0f;
                        if (right_space >= 120.0f && (sp1.y - sp0.y) >= 48.0f) {
                            box_w = std::min(340.0f, right_space);
                            box_x = sp1.x + 10.0f;
                            box_y = sp0.y;
                            box_max_h = std::max(54.0f, sp1.y - sp0.y);
                            placed = true;
                        } else if (left_space >= 120.0f && (sp1.y - sp0.y) >= 48.0f) {
                            box_w = std::min(340.0f, left_space);
                            box_x = p0.x + 8.0f;
                            box_y = sp0.y;
                            box_max_h = std::max(54.0f, sp1.y - sp0.y);
                            placed = true;
                        } else if (!c.is_struct_container && (sp0.y - p0.y) >= 48.0f && cw >= 320.0f) {
                            box_w = std::min(340.0f, cw * 0.44f);
                            box_x = p1.x - box_w - 10.0f;
                            box_y = p0.y + 6.0f;
                            box_max_h = (sp0.y - p0.y) - 12.0f;
                            placed = true;
                        } else if (doc_ni == st.selected_node || doc_ni == st.focused_node) {
                            /* Wide struct fills container: float cleanly right beside or above card without overlapping */
                            box_w = std::min(340.0f, std::max(220.0f, cw * 0.55f));
                            box_x = p1.x + 10.0f;
                            box_y = std::max(origin.y + 8.0f, sp0.y);
                            box_max_h = 150.0f;
                            placed = true;
                        }
                    }
                    if (placed) {
                        float inner_w = box_w - 14.0f;
                        ImVec2 tsz = docf->CalcTextSizeA(dsz, FLT_MAX, inner_w, doc.c_str());
                        bool has_refs = !st.nodes[doc_ni].doc_refs.empty();
                        float want_h = std::min(box_max_h, tsz.y + (has_refs ? 34.0f : 14.0f));
                        ImVec2 b0(box_x, box_y), b1(box_x + box_w, box_y + want_h);
                        dl->AddRectFilled(b0, b1, IM_COL32(18, 28, 34, 218), 6.0f);
                        dl->AddRect(b0, b1, IM_COL32(48, 110, 96, 185), 6.0f, 0, 1.0f);
                        float text_bot = has_refs ? std::max(b0.y + dsz + 8.0f, b1.y - 22.0f) : (b1.y - 5.0f);
                        dl->PushClipRect(ImVec2(b0.x + 7.0f, b0.y + 5.0f), ImVec2(b1.x - 7.0f, text_bot), true);
                        dl->AddText(docf, dsz, ImVec2(b0.x + 7.0f, b0.y + 5.0f),
                                    IM_COL32(162, 220, 198, 235), doc.c_str(), nullptr, inner_w);
                        dl->PopClipRect();
                        if (has_refs) {
                            float see_y = std::min(text_bot + 2.0f, b0.y + 7.0f + tsz.y);
                            draw_see_pills(ImVec2(b0.x + 7.0f, see_y), inner_w, b1.y - 3.0f, doc_ni, 235, hit_see_detail);
                        }
                    }
                }
            }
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
        if (st.filters.hide_filtered && !viewer_node_passes_filter(st, ni)) return true;
        if (tl_active) {
            const GraphNode &n = st.nodes[ni];
            uint32_t nfid = n.is_struct ? st.idx.structs[n.row_idx].file_idx : st.idx.funcs[n.row_idx].file_idx;
            if (nfid < st.timeline.file_alpha.size() && st.timeline.file_alpha[nfid] < 0.05f) return true;
        }
        return false;
    };

    /* 3. Pre-pass hit-testing so Z-order layering and edge click priority are exact:
          Layering: Containers -> Background Nodes & Non-Incident Edges ->
                    Focused Incident Edges -> Selected & Connected Sibling Nodes.
          Click priority: Connected Sibling/Selected Node > Incident Edge > Other Edge > Background Node. */
    auto edge_endpoints_screen = [&](const AggEdge &ae, ImVec2 &p0, ImVec2 &p1) {
        const GraphNode &na = st.nodes[ae.from_node];
        const GraphNode &nb = st.nodes[ae.to_node];
        if (is_codepath) {
            p0 = w2s(st, origin, na.x + na.w * 0.5f, na.y);
            p1 = w2s(st, origin, nb.x - nb.w * 0.5f, nb.y);
        } else {
            const GraphNode &src = (ae.kind == EDGE_READ) ? nb : na;
            const GraphNode &dst = (ae.kind == EDGE_READ) ? na : nb;
            ImVec2 cs = w2s(st, origin, src.x, src.y);
            ImVec2 cd = w2s(st, origin, dst.x, dst.y);
            auto clip_border = [&](ImVec2 c, float hw, float hh, ImVec2 tgt) -> ImVec2 {
                float dx = tgt.x - c.x, dy = tgt.y - c.y;
                if (std::fabs(dx) < 1e-3f && std::fabs(dy) < 1e-3f) return c;
                float tx = (std::fabs(dx) > 1e-3f) ? (hw / std::fabs(dx)) : 1e9f;
                float ty = (std::fabs(dy) > 1e-3f) ? (hh / std::fabs(dy)) : 1e9f;
                float t = std::min(1.0f, std::min(tx, ty));
                return ImVec2(c.x + dx * t, c.y + dy * t);
            };
            p0 = clip_border(cs, src.w * 0.5f * st.cam.zoom, src.h * 0.5f * st.cam.zoom, cd);
            p1 = clip_border(cd, dst.w * 0.5f * st.cam.zoom, dst.h * 0.5f * st.cam.zoom, cs);
        }
    };

    auto for_each_visible_node = [&](auto &&fn) {
        for (int ci : visible_containers) {
            for (int ni : st.containers[ci].node_indices) fn((size_t)ni);
        }
        for (int ni : st.orphan_nodes) fn((size_t)ni);
    };

    int hit_active_node = -1, hit_bg_node = -1;
    if (hovered) {
        MC_PROF_SCOPE("canvas_detail_hittest");
        for_each_visible_node([&](size_t i) {
            if (node_hidden((int)i)) return;
            const GraphNode &n = st.nodes[i];
            ImVec2 p0 = w2s(st, origin, n.x - n.w * 0.5f, n.y - n.h * 0.5f);
            ImVec2 p1 = w2s(st, origin, n.x + n.w * 0.5f, n.y + n.h * 0.5f);
            if (io.MousePos.x >= p0.x && io.MousePos.x <= p1.x &&
                io.MousePos.y >= p0.y && io.MousePos.y <= p1.y) {
                if (st.focused_node >= 0 && node_active[i]) hit_active_node = (int)i;
                else hit_bg_node = (int)i;
            }
        });
    }

    const bool diff_detail_edges = (st.color_lens == ColorLens::DiffStatus) && (tl_active || st.changed_node_count > 0);
    const float dt_raw_t = st.timeline.edge_anim_t;
    const float dt_sp_u = std::min(1.0f, dt_raw_t / 0.48f);
    const float detail_ea_smooth = dt_sp_u * dt_sp_u * (3.0f - 2.0f * dt_sp_u);
    const float detail_rem_u = std::min(1.0f, dt_raw_t / 0.85f);
    const float detail_play_tail = (st.timeline.playing && dt_raw_t > 0.84f)
                                 ? std::max(0.0f, 1.0f - (dt_raw_t - 0.84f) / 0.16f) : 1.0f;
    auto edge_diff_status = [&](size_t ei) -> uint8_t {
        if (tl_active) {
            return (st.timeline.node_deltas_ready && ei < st.timeline.edge_deltas.size())
                 ? st.timeline.edge_deltas[ei] : 0;
        }
        if (diff_detail_edges && ei < st.agg_edges.size()) {
            const AggEdge &ae = st.agg_edges[ei];
            bool ta = (size_t)ae.from_node < st.node_changed.size() && st.node_changed[ae.from_node] != 0;
            bool tb = (size_t)ae.to_node < st.node_changed.size() && st.node_changed[ae.to_node] != 0;
            return (ta || tb) ? 3 : 0;
        }
        return 0;
    };

    int hit_incident_edge = -1, hit_any_edge = -1;
    int hov_agg_edge = -1;
    float best_inc_dist = 11.0f, best_any_dist = 9.0f;
    if (hovered && hit_active_node < 0) {
        auto test_edge_idx = [&](size_t i) {
            const AggEdge &ae = st.agg_edges[i];
            if (node_hidden(ae.from_node) || node_hidden(ae.to_node)) return;
            if (tl_active) {
                const GraphNode &na = st.nodes[ae.from_node], &nb = st.nodes[ae.to_node];
                uint32_t fa = na.is_struct ? st.idx.structs[na.row_idx].file_idx : st.idx.funcs[na.row_idx].file_idx;
                uint32_t fb = nb.is_struct ? st.idx.structs[nb.row_idx].file_idx : st.idx.funcs[nb.row_idx].file_idx;
                if ((fa < st.timeline.file_alpha.size() && st.timeline.file_alpha[fa] < 0.05f) ||
                    (fb < st.timeline.file_alpha.size() && st.timeline.file_alpha[fb] < 0.05f)) return;
            }
            bool incident = (st.focused_node >= 0) &&
                            (ae.from_node == st.focused_node || ae.to_node == st.focused_node);
            bool diff_act = diff_detail_edges && (edge_diff_status(i) != 0);
            bool visible = incident || diff_act || st.show_all_edges || is_codepath ||
                           edge_notes.count((int)ae.first_edge_idx) > 0 ||
                           ((int)ae.first_edge_idx == st.selected_edge);
            if (!visible) return;
            ImVec2 p0, p1;
            edge_endpoints_screen(ae, p0, p1);
            float d = dist_point_to_curved_edge(io.MousePos, p0, p1);
            if ((incident || diff_act) && d < best_inc_dist) {
                best_inc_dist = d;
                hit_incident_edge = (int)ae.first_edge_idx;
                hov_agg_edge = (int)i;
            } else if (!incident && d < best_any_dist) {
                best_any_dist = d;
                hit_any_edge = (int)ae.first_edge_idx;
                if (hit_incident_edge < 0) hov_agg_edge = (int)i;
            }
        };
        if (st.show_all_edges || is_codepath || !edge_notes.empty() || diff_detail_edges) {
            for (size_t i = 0; i < st.agg_edges.size(); i++) test_edge_idx(i);
        } else if (st.focused_node >= 0 && st.focused_node < (int)st.node_adj_edges.size()) {
            for (int ei : st.node_adj_edges[st.focused_node]) test_edge_idx((size_t)ei);
        }
    }

    auto draw_edge_idx = [&](size_t i, bool want_incident) {
        const AggEdge &ae = st.agg_edges[i];
        if (node_hidden(ae.from_node) || node_hidden(ae.to_node)) return;
        float edge_prog = 1.0f;
        uint8_t ed = edge_diff_status(i);
        if (tl_active) {
            const GraphNode &na = st.nodes[ae.from_node], &nb = st.nodes[ae.to_node];
            uint32_t fa = na.is_struct ? st.idx.structs[na.row_idx].file_idx : st.idx.funcs[na.row_idx].file_idx;
            uint32_t fb = nb.is_struct ? st.idx.structs[nb.row_idx].file_idx : st.idx.funcs[nb.row_idx].file_idx;
            float a_al = (fa < st.timeline.file_alpha.size()) ? st.timeline.file_alpha[fa] : 1.0f;
            float b_al = (fb < st.timeline.file_alpha.size()) ? st.timeline.file_alpha[fb] : 1.0f;
            edge_prog = std::min(a_al, b_al);
            if (edge_prog < 0.02f) return;
        }
        bool incident = (st.focused_node >= 0) &&
                        (ae.from_node == st.focused_node || ae.to_node == st.focused_node);
        bool diff_act = diff_detail_edges && (ed != 0);
        bool is_sel = ((int)ae.first_edge_idx == st.selected_edge);
        auto en_it = edge_notes.find((int)ae.first_edge_idx);
        bool has_note = (en_it != edge_notes.end() && en_it->second.count > 0);
        bool top_layer = incident || diff_act || is_sel || has_note;
        if (top_layer != want_incident) return;

        /* In Diff lens, show ONLY changed connections (added/removed/modified), zero untouched clutter */
        if (diff_detail_edges && !top_layer) return;
        if (!top_layer && !st.show_all_edges && !is_codepath) return;

        ImVec2 p0, p1;
        edge_endpoints_screen(ae, p0, p1);
        if ((p0.x < origin.x && p1.x < origin.x) || (p0.x > clip_max.x && p1.x > clip_max.x) ||
            (p0.y < origin.y && p1.y < origin.y) || (p0.y > clip_max.y && p1.y > clip_max.y))
            return;

        bool is_hov_e = ((int)i == hov_agg_edge);
        bool is_wall = (i < st.edge_wall_crossing.size() && st.edge_wall_crossing[i] != 0) &&
                       (st.color_lens == ColorLens::DiffStatus || st.filter_changed_only);
        bool dim = (st.focused_node >= 0) ? (!incident && !diff_act && !is_sel && !has_note && !is_wall)
                                          : (!diff_act && !st.show_all_edges && !is_codepath && !has_note && !is_wall);

        float draw_prog = edge_prog;
        bool dashed = (ae.kind == EDGE_CALLBACK || ae.kind == EDGE_INDIRECT || ae.is_backedge);
        bool severed = false;
        ImU32 col;
        if (diff_act && tl_active) {
            if (ed == 1) { /* Added connection: emerald green sprouting 0->1, fading cleanly at playback tail */
                draw_prog = edge_prog * detail_ea_smooth;
                float fa_a = std::max(0.25f, draw_prog) * detail_play_tail;
                if (fa_a < 0.02f) return;
                col = IM_COL32(46, 232, 132, (int)(242 * fa_a));
            } else if (ed == 2) { /* Removed connection: retracts smoothly & fades completely during playback */
                dashed = true;
                float fade = 1.0f - detail_rem_u;
                if (st.timeline.playing) {
                    draw_prog = edge_prog * (1.0f - detail_rem_u);
                    if (draw_prog < 0.02f || fade < 0.02f) return;
                    col = IM_COL32(242, 72, 82, (int)(242 * fade * edge_prog));
                } else {
                    draw_prog = (detail_rem_u < 0.99f) ? (edge_prog * (1.0f - 0.85f * detail_rem_u)) : edge_prog;
                    severed = (detail_rem_u >= 0.99f);
                    int ra = (detail_rem_u < 0.99f) ? (int)(242 * std::max(0.25f, fade) * edge_prog)
                                                    : (is_hov_e ? 225 : 68);
                    col = IM_COL32(242, 72, 82, ra);
                }
            } else { /* Modified connection: warm amber pulsing 0.2->1 */
                draw_prog = edge_prog * (0.20f + 0.80f * detail_ea_smooth);
                float fa_a = edge_prog * detail_play_tail;
                if (fa_a < 0.02f) return;
                col = IM_COL32(246, 196, 68, (int)(235 * fa_a));
            }
        } else {
            col = is_wall ? IM_COL32(92, 236, 148, 235)
                : (ae.is_backedge ? IM_COL32(235, 165, 68, dim ? 55 : 210) : edge_color_u32(ae.kind, is_sel || is_hov_e, dim));
            if (edge_prog < 0.995f) {
                int orig_a = (int)((col >> IM_COL32_A_SHIFT) & 0xFF);
                col = (col & ~(0xFFu << IM_COL32_A_SHIFT)) | ((ImU32)((int)(orig_a * edge_prog)) << IM_COL32_A_SHIFT);
            }
        }
        float thick = (is_sel || is_hov_e) ? 3.2f : (diff_act ? 2.4f : (is_wall ? 2.4f : (incident ? 2.2f : (has_note ? 2.4f : (is_codepath ? 1.5f : 1.1f)))));
        char lbl_buf[80];
        const char *lbl = nullptr;
        if (is_sel || is_hov_e) {
            if (diff_act && tl_active) {
                const char *pfx = (ed == 1) ? "[+ADDED] " : (ed == 2 ? "[-REMOVED] " : "[~MOD] ");
                snprintf(lbl_buf, sizeof(lbl_buf), "%s%s", pfx, ae.label);
                lbl = lbl_buf;
            } else {
                lbl = ae.label;
            }
        }
        std::string epill = has_note ? format_note_pill(en_it->second.first_note, en_it->second.count) : "";
        st.drawn_edges++;
        draw_curved_edge(dl, p0, p1, col, thick, dashed, lbl, incident || diff_act || is_sel || is_hov_e || has_note,
                         has_note ? epill.c_str() : nullptr, sub_font, draw_prog, severed);
    };

    struct HoveredFieldInfo {
        bool active = false;
        std::string struct_name;
        std::string name;
        std::string type_str;
        std::string off_str;
        std::string size_str;
        bool is_pad = false;
        bool is_str = false;
    };
    HoveredFieldInfo hov_field;

    enum class NodeDrawPass { FullImGui, SdfRectOnly, OverlayOnly };
    auto draw_node_idx = [&](size_t i, NodeDrawPass pass = NodeDrawPass::FullImGui) {
        if (node_hidden((int)i)) return;
        const GraphNode &n = st.nodes[i];
        ImVec2 p0 = w2s(st, origin, n.x - n.w * 0.5f, n.y - n.h * 0.5f);
        ImVec2 p1 = w2s(st, origin, n.x + n.w * 0.5f, n.y + n.h * 0.5f);
        if (p1.x < origin.x || p0.x > clip_max.x || p1.y < origin.y || p0.y > clip_max.y) return;

        bool is_sel = ((int)i == st.selected_node);
        bool is_foc = ((int)i == st.focused_node);
        bool active = node_active[i] != 0;

        bool in_tgt = viewer_node_in_active_target(st, (int)i);
        LangKind nlk = viewer_node_lang(st, (int)i);
        bool passes = viewer_node_passes_filter(st, (int)i);
        if (!passes && st.filters.hide_filtered && !is_sel && !is_foc) return;
        bool is_mod = (i < st.node_changed.size() && st.node_changed[i] != 0);
        int alpha = (!in_tgt || (!passes && !is_sel && !is_foc)) ? 34 : (n.is_unused ? (active ? 115 : 45) : (active ? 245 : 80));
        float node_tl_flash = 0.0f;
        uint32_t nfid = n.is_struct ? st.idx.structs[n.row_idx].file_idx : st.idx.funcs[n.row_idx].file_idx;
        const TimelineNodeDelta *tl_nd = (tl_active && st.timeline.node_deltas_ready &&
                                          i < st.timeline.node_deltas.size() &&
                                          st.timeline.node_deltas[i].status != 0)
                                       ? &st.timeline.node_deltas[i] : nullptr;
        uint8_t n_glow = 0;
        if (tl_active && nfid < st.timeline.file_alpha.size()) {
            float fa = st.timeline.file_alpha[nfid];
            if (fa < 0.03f && !is_sel && !is_foc) return;
            alpha = (int)(alpha * fa);
            if (st.timeline.node_deltas_ready && i < st.timeline.node_conn_glow.size())
                n_glow = st.timeline.node_conn_glow[i];
            bool node_untouched = st.timeline.node_deltas_ready
                                ? (tl_nd == nullptr)
                                : (nfid < st.timeline.file_touched.size() && !st.timeline.file_touched[nfid]);
            bool dim_this = (st.timeline.dim_unaffected || st.color_lens == ColorLens::DiffStatus) &&
                            node_untouched && !is_sel && !is_foc;
            if (dim_this) alpha = std::min(alpha, n_glow ? (int)(145 + 85 * detail_ea_smooth) : 96);
            node_tl_flash = st.timeline.file_flash[nfid];
        }
        (void)node_tl_flash;
        float bw = p1.x - p0.x, bh = p1.y - p0.y;
        float tl_nd_ratio = 0.5f;
        if (tl_nd) {
            if (tl_nd->status == 2 || (tl_nd->added > 0 && tl_nd->deleted == 0)) tl_nd_ratio = 1.0f;
            else if (tl_nd->status == 3 || (tl_nd->deleted > 0 && tl_nd->added == 0)) tl_nd_ratio = 0.0f;
            else if (tl_nd->added > 0 && tl_nd->deleted > 0) tl_nd_ratio = (float)tl_nd->added / (float)(tl_nd->added + tl_nd->deleted);
            else tl_nd_ratio = 0.55f;
        }
        bool show_tl_diff_pill = (tl_nd != nullptr) && bw > 54.0f && bh >= 22.0f;
        bool show_node_mod_pill = !show_tl_diff_pill && is_mod && bw > 68.0f && bh >= 34.0f;

        if (pass != NodeDrawPass::OverlayOnly) {
            st.drawn_cards++;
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
            if (n.is_io_gateway && !n.is_unused && n.role != NodeRole::EntryPoint) {
                fill   = IM_COL32(48, 38, 28, alpha);
                border = IM_COL32(215, 145, 58, alpha);
                accent = IM_COL32(245, 165, 60, alpha);
            }

            /* Timeline per-node diff coloring (Oklab crimson red <-> emerald green) */
            if (tl_nd) {
                ImU32 diff_b = oklab_lerp_col(224, 54, 62, 36, 204, 112, tl_nd_ratio, std::min(255, alpha + 15));
                if (st.color_lens == ColorLens::DiffStatus) {
                    int churn = tl_nd->added + tl_nd->deleted;
                    float inten = (churn > 0) ? std::min(1.0f, 0.38f + 0.62f * (std::log2((float)(1 + churn)) / 6.0f)) : 0.65f;
                    int r_lo = (int)(26 + (116 - 26) * inten), g_lo = (int)(26 + (28 - 26) * inten), b_lo = (int)(32 + (32 - 32) * inten);
                    int r_hi = (int)(22 + (24 - 22) * inten),  g_hi = (int)(36 + (108 - 36) * inten), b_hi = (int)(36 + (64 - 36) * inten);
                    fill = oklab_lerp_col(r_lo, g_lo, b_lo, r_hi, g_hi, b_hi, tl_nd_ratio, alpha);
                    accent = diff_b;
                }
                border = diff_b;
            } else if (n_glow != 0 && tl_active) {
                /* Target node lights up when a new/removed/modified connection hits it */
                int ga = (int)(165 + 85 * detail_ea_smooth * detail_play_tail);
                border = (n_glow == 1) ? IM_COL32(52, 232, 136, ga)
                       : (n_glow == 2) ? IM_COL32(242, 78, 86, ga)
                       : IM_COL32(246, 196, 68, ga);
            } else if (st.color_lens == ColorLens::DiffStatus && !tl_active && is_mod) {
                fill   = IM_COL32(24, 72, 48, alpha);
                border = IM_COL32(46, 204, 118, std::min(255, alpha + 15));
                accent = border;
            }

            if (is_sel) border = IM_COL32(255, 210, 85, 255);
            else if (is_foc) border = IM_COL32(110, 195, 255, 255);

            float rounding = n.is_struct ? 7.0f : 4.0f;
            if (pass == NodeDrawPass::SdfRectOnly) {
                SdfRectInstance ri = {};
                ri.x0 = p0.x; ri.y0 = p0.y; ri.x1 = p1.x; ri.y1 = p1.y;
                ri.fill_col = fill;
                ri.border_col = border;
                ri.radius = std::min(rounding, std::min(bw, bh) * 0.30f);
                ri.border_px = is_sel ? 2.4f : ((tl_nd || n_glow) ? 2.0f : 1.2f);
                if (accent != 0 && bh >= 10.0f) {
                    ri.top_col = accent;
                    ri.top_px = std::min(3.5f, bh * 0.22f);
                }
                if (nlk != LangKind::Unknown && !n.is_unused && bw >= 10.0f) {
                    ri.left_col = lang_accent_col(nlk, alpha);
                    ri.left_px = std::min(3.0f, bw * 0.18f);
                }
                if (tl_nd && !show_tl_diff_pill) {
                    ri.right_col = oklab_lerp_col(224, 54, 62, 36, 204, 112, tl_nd_ratio, std::min(250, alpha + 20));
                    ri.right_px = std::min(4.0f, bw * 0.25f);
                } else if (is_mod && !show_node_mod_pill && !show_tl_diff_pill) {
                    ri.right_col = IM_COL32(42, 182, 106, std::min(245, alpha + 20));
                    ri.right_px = std::min(3.5f, bw * 0.25f);
                }
                sdf_push_rect(ri);
                return;
            }

            if (bw < 16.0f || bh < 10.0f) {
                dl->AddRectFilled(p0, p1, fill, 0.0f);
                if (is_sel || is_foc || (bw >= 7.0f && bh >= 5.0f))
                    dl->AddRect(p0, p1, border, 0.0f, 0, is_sel ? 2.0f : 1.0f);
                return;
            }
            dl->AddRectFilled(p0, p1, fill, rounding);
            if (accent != 0) {
                dl->AddRectFilled(p0, ImVec2(p1.x, std::min(p1.y, p0.y + 3.5f)),
                                  accent, rounding, ImDrawFlags_RoundCornersTop);
            }
            if (nlk != LangKind::Unknown && !n.is_unused) {
                dl->AddRectFilled(p0, ImVec2(std::min(p1.x, p0.x + 3.0f), p1.y),
                                  lang_accent_col(nlk, alpha), rounding, ImDrawFlags_RoundCornersLeft);
            }
            dl->AddRect(p0, p1, border, rounding, 0, is_sel ? 2.4f : 1.2f);
        }

        if (node_notes[i].count > 0) {
            std::string pill = format_note_pill(node_notes[i].first_note, node_notes[i].count);
            float npsz = std::max(10.0f * fs, std::min(13.0f * fs, g_sub_sz));
            draw_note_pill(dl, pick_font(st, npsz), npsz, ImVec2(p1.x, p0.y), pill.c_str());
        }
        /* Clean status indicators: timeline +/- diff pill or MOD pill on tall cards, right-edge stripe on compact cards */
        float br_x = p1.x - 4.0f;
        if (show_tl_diff_pill) {
            char dp[32];
            if (tl_nd->added > 0 && tl_nd->deleted > 0) {
                if (bw >= 92.0f) snprintf(dp, sizeof(dp), "+%d/-%d", tl_nd->added, tl_nd->deleted);
                else             snprintf(dp, sizeof(dp), "+%d", tl_nd->added);
            } else if (tl_nd->added > 0) {
                if (tl_nd->status == 2 && bw >= 110.0f) snprintf(dp, sizeof(dp), "NEW +%d", tl_nd->added);
                else                                     snprintf(dp, sizeof(dp), "+%d", tl_nd->added);
            } else if (tl_nd->deleted > 0) {
                if (tl_nd->status == 3 && bw >= 110.0f) snprintf(dp, sizeof(dp), "DEL -%d", tl_nd->deleted);
                else                                     snprintf(dp, sizeof(dp), "-%d", tl_nd->deleted);
            } else {
                snprintf(dp, sizeof(dp), "%s", tl_nd->status == 2 ? "+NEW" : (tl_nd->status == 3 ? "-DEL" : "~MOD"));
            }
            float psz = std::max(9.5f * fs, std::min(15.0f * fs, 10.0f * fs));
            ImFont *pf = pick_font(st, psz);
            ImVec2 ts = pf->CalcTextSizeA(psz, FLT_MAX, 0.0f, dp);
            float pw = ts.x + 8.0f, ph = psz + 3.0f;
            ImVec2 mb0(br_x - pw, p1.y - ph - 3.0f);
            ImVec2 mb1(br_x, p1.y - 3.0f);
            ImU32 pbg = oklab_lerp_col(168, 36, 44, 24, 148, 82, tl_nd_ratio, std::min(248, alpha + 20));
            dl->AddRectFilled(mb0, mb1, pbg, 3.0f);
            dl->AddText(pf, psz, ImVec2(mb0.x + 4.0f, mb0.y + 1.0f), IM_COL32(246, 255, 248, 255), dp);
            br_x = mb0.x - 4.0f;
        } else if (tl_nd && pass == NodeDrawPass::FullImGui) {
            float rounding = n.is_struct ? 7.0f : 4.0f;
            ImU32 pbg = oklab_lerp_col(224, 54, 62, 36, 204, 112, tl_nd_ratio, std::min(250, alpha + 20));
            dl->AddRectFilled(ImVec2(std::max(p0.x, p1.x - 4.0f), p0.y), p1,
                              pbg, rounding, ImDrawFlags_RoundCornersRight);
        } else if (show_node_mod_pill) {
            float psz = 9.5f * fs;
            ImFont *pf = pick_font(st, psz);
            ImVec2 ts = pf->CalcTextSizeA(psz, FLT_MAX, 0.0f, "MOD");
            float pw = ts.x + 8.0f, ph = psz + 3.0f;
            ImVec2 mb0(br_x - pw, p1.y - ph - 3.0f);
            ImVec2 mb1(br_x, p1.y - 3.0f);
            dl->AddRectFilled(mb0, mb1, IM_COL32(34, 142, 84, std::min(245, alpha + 20)), 3.0f);
            dl->AddText(pf, psz, ImVec2(mb0.x + 4.0f, mb0.y + 1.0f), IM_COL32(236, 255, 244, 255), "MOD");
            br_x = mb0.x - 4.0f;
        } else if (is_mod && pass == NodeDrawPass::FullImGui) {
            float rounding = n.is_struct ? 7.0f : 4.0f;
            dl->AddRectFilled(ImVec2(std::max(p0.x, p1.x - 3.5f), p0.y), p1,
                              IM_COL32(42, 182, 106, std::min(245, alpha + 20)), rounding, ImDrawFlags_RoundCornersRight);
        }
            if (n.mt_hazard && bw > 68.0f && bh >= 34.0f) {
                float psz = 9.5f * fs;
                ImFont *pf = pick_font(st, psz);
                ImVec2 ts = pf->CalcTextSizeA(psz, FLT_MAX, 0.0f, "MT");
                float pw = ts.x + 8.0f, ph = psz + 3.0f;
                ImVec2 tb0(br_x - pw, p1.y - ph - 3.0f);
                ImVec2 tb1(br_x, p1.y - 3.0f);
                dl->AddRectFilled(tb0, tb1, IM_COL32(186, 78, 52, std::min(240, alpha + 20)), 3.0f);
                dl->AddText(pf, psz, ImVec2(tb0.x + 4.0f, tb0.y + 1.0f), IM_COL32(255, 240, 232, 255), "MT");
            }
            /* Subtle mint DOC indicator on documented detail cards */
            if (bw >= 76.0f && bh >= 22.0f && node_notes[i].count == 0) {
                const std::string &ndoc = viewer_node_doc_comment(st, (int)i);
                if (!ndoc.empty()) {
                    float dsz = 8.5f * fs;
                    ImFont *df_doc = pick_font(st, dsz);
                    ImVec2 dts = df_doc->CalcTextSizeA(dsz, FLT_MAX, 0.0f, "DOC");
                    ImVec2 db0(p1.x - dts.x - 9.0f, p0.y + 5.0f);
                    ImVec2 db1(p1.x - 4.0f, p0.y + 5.0f + dsz + 2.5f);
                    dl->AddRectFilled(db0, db1, IM_COL32(28, 92, 78, std::min(220, alpha)), 3.0f);
                    dl->AddText(df_doc, dsz, ImVec2(db0.x + 2.5f, db0.y + 1.0f),
                                IM_COL32(175, 245, 218, std::min(245, alpha + 15)), "DOC");
                }
            }

        /* Synchronized LOD text + inline struct memory layout + inline function body at LOD 2 */
        if (bw > 16.0f && bh > 8.5f) {
            const char *title = viewer_node_display_name(st, (int)i);
            char prefixed[160];
            if (lod >= 1 && n.role == NodeRole::EntryPoint) snprintf(prefixed, sizeof(prefixed), "ENTRY %s", title);
            else snprintf(prefixed, sizeof(prefixed), "%s", title);

            float nw_cap = (bw < 64.0f * st.dpi_scale) ? (9.5f * fs) : g_title_sz;
            float eff_title_sz = std::max(8.0f, std::min(std::min(g_title_sz, nw_cap), bh - 2.5f));
            ImFont *eff_title_font = pick_font(st, eff_title_sz);

            bool show_sub = (lod >= 1) && (bh >= eff_title_sz + g_sub_sz + 10.0f);
            bool show_strip  = n.is_struct && (lod >= 1) && (bh >= eff_title_sz + g_sub_sz + 24.0f);
            bool show_fields = n.is_struct && (lod >= 1) && (bh >= eff_title_sz + g_sub_sz + 44.0f) && (bw >= 115.0f);
            bool show_body   = !n.is_struct && (lod >= 2) && (bh >= eff_title_sz + g_sub_sz + 32.0f);

            float npad_x = (bw < 64.0f) ? 4.0f : 6.0f;
            elide_text_exact(eff_title_font, eff_title_sz, buf, sizeof(buf), prefixed, bw - npad_x * 2.0f);
            ImU32 tcol = n.is_unused ? IM_COL32(130, 136, 148, alpha)
                       : active ? IM_COL32(244, 248, 255, 255) : IM_COL32(155, 165, 180, 140);
            float ty = (show_sub || show_fields || show_body) ? (p0.y + 6.0f) : (p0.y + std::max(1.0f, (bh - eff_title_sz) * 0.5f));
            dl->AddText(eff_title_font, eff_title_sz, ImVec2(p0.x + npad_x, ty), tcol, buf);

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

            /* Codepath inline struct READ / MUTATE side-effect pills */
            if (is_codepath && !n.is_struct && (!n.mutates_structs.empty() || !n.reads_structs.empty()) &&
                st.cam.zoom >= 0.32f && bh >= g_title_sz + g_sub_sz + 26.0f) {
                float py = ty + g_title_sz + g_sub_sz + 6.0f;
                float px = p0.x + 6.0f;
                float p_sz = std::max(9.0f * fs, std::min(13.0f * fs, g_sub_sz - 0.5f));
                ImFont *pf = pick_font(st, p_sz);
                auto draw_pill = [&](const char *prefix, const std::string &sname, ImU32 bg, ImU32 fg) {
                    char ptxt[64];
                    snprintf(ptxt, sizeof(ptxt), "%s:%s", prefix, sname.c_str());
                    ImVec2 ts = pf->CalcTextSizeA(p_sz, FLT_MAX, 0.0f, ptxt);
                    float pw = ts.x + 8.0f;
                    if (px + pw > p1.x - 5.0f) return;
                    dl->AddRectFilled(ImVec2(px, py), ImVec2(px + pw, py + p_sz + 4.0f), bg, 3.0f);
                    dl->AddText(pf, p_sz, ImVec2(px + 4.0f, py + 1.5f), fg, ptxt);
                    px += pw + 4.0f;
                };
                for (const auto &ms : n.mutates_structs)
                    draw_pill("W", ms, IM_COL32(115, 42, 42, alpha), IM_COL32(255, 195, 190, alpha));
                for (const auto &rs : n.reads_structs)
                    draw_pill("R", rs, IM_COL32(36, 68, 108, alpha), IM_COL32(185, 222, 255, alpha));
            }

            /* Progressive Struct Memory Strip (LOD >= 1) + Adaptive Multi-Column Field Table (LOD >= 2) */
            if (show_strip) {
                dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(p1.x - 2.0f, p1.y - 2.0f), true);
                const StructRow &sr = st.idx.structs[n.row_idx];
                float fy = ty + eff_title_sz + g_sub_sz + 8.0f;
                bool has_mod_pill = (st.has_diff && i < st.node_changed.size() && st.node_changed[i] != 0);
                float bottom_lim = p1.y - (has_mod_pill ? 20.0f : 6.0f);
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
                    float sh_bar = (lod >= 2) ? 8.0f : 6.0f;
                    dl->AddRectFilled(ImVec2(sx, fy), ImVec2(sx + strip_w, fy + sh_bar), IM_COL32(20, 26, 38, alpha), 2.0f);
                    uint32_t cur = 0;
                    for (uint32_t k = 0; k < sr.field_count; k++) {
                        uint32_t fi = sr.field_start + k;
                        if (fi >= st.idx.field_count) break;
                        const FieldRow &fr = st.idx.fields[fi];
                        if (fr.size_bytes == 0 && (strstr(fr.type_spelling, "[const]") || strstr(fr.type_spelling, "[static]"))) continue;
                        if (fr.offset > cur) {
                            float px0 = sx + strip_w * ((float)cur / sr.size_bytes);
                            float px1 = sx + strip_w * ((float)fr.offset / sr.size_bytes);
                            dl->AddRectFilled(ImVec2(px0, fy), ImVec2(std::max(px0 + 1.5f, px1), fy + sh_bar),
                                              IM_COL32(235, 150, 65, alpha));
                        }
                        uint32_t fend = field_end(fr);
                        float fx0 = sx + strip_w * ((float)fr.offset / sr.size_bytes);
                        float fx1 = sx + strip_w * ((float)fend / sr.size_bytes);
                        ImU32 fcol = (k & 1) ? IM_COL32(78, 140, 218, alpha) : IM_COL32(56, 108, 178, alpha);
                        dl->AddRectFilled(ImVec2(fx0, fy), ImVec2(std::max(fx0 + 1.0f, fx1 - 0.5f), fy + sh_bar), fcol);
                        if (fend > cur) cur = fend;
                    }
                    if (sr.size_bytes > cur) {
                        float px0 = sx + strip_w * ((float)cur / sr.size_bytes);
                        dl->AddRectFilled(ImVec2(px0, fy), ImVec2(sx + strip_w, fy + sh_bar), IM_COL32(235, 150, 65, alpha));
                    }
                    fy += sh_bar + 6.0f;
                }

                if (show_fields && fy + 12.0f < bottom_lim) {
                    struct SRow {
                        bool is_pad = false;
                        bool is_str = false;
                        std::string off_str;
                        std::string name;
                        std::string type_str;
                        std::string size_str;
                    };
                    std::vector<SRow> rows;
                    rows.reserve(sr.field_count + 8);
                    uint32_t cursor = 0;
                    for (uint32_t k = 0; k < sr.field_count; k++) {
                        uint32_t fi = sr.field_start + k;
                        if (fi >= st.idx.field_count) break;
                        const FieldRow &fr = st.idx.fields[fi];
                        bool is_const_f = (fr.size_bytes == 0 && strstr(fr.type_spelling, "[const]") != nullptr);
                        bool is_stat_f  = (fr.size_bytes == 0 && strstr(fr.type_spelling, "[static]") != nullptr);
                        if (valid_layout && !is_const_f && !is_stat_f && fr.offset > cursor) {
                            char ob[16], sb[32];
                            snprintf(ob, sizeof(ob), "+%u", cursor);
                            viewer_format_bytes(fr.offset - cursor, sb, sizeof(sb));
                            rows.push_back({true, false, ob, "[padding]", "", sb});
                        }
                        char ob[16], sb[32];
                        if (is_const_f)      { snprintf(ob, sizeof(ob), "CONST"); snprintf(sb, sizeof(sb), "-"); }
                        else if (is_stat_f)  { snprintf(ob, sizeof(ob), "STAT");  snprintf(sb, sizeof(sb), "-"); }
                        else {
                            if (valid_layout) snprintf(ob, sizeof(ob), "+%u", fr.offset);
                            else snprintf(ob, sizeof(ob), "+?");
                            if (fr.is_bitfield) snprintf(sb, sizeof(sb), ":%ub", fr.bitfield_width);
                            else viewer_format_bytes(fr.size_bytes, sb, sizeof(sb));
                        }
                        bool is_str = (fr.type_spelling[0] == '"');
                        rows.push_back({false, is_str, ob, fr.name, fr.type_spelling, sb});
                        if (valid_layout && !is_const_f && !is_stat_f) {
                            uint32_t fend = field_end(fr);
                            if (fend > cursor) cursor = fend;
                        }
                    }
                    if (valid_layout && sr.size_bytes > cursor) {
                        char ob[16], sb[32];
                        snprintf(ob, sizeof(ob), "+%u", cursor);
                        viewer_format_bytes(sr.size_bytes - cursor, sb, sizeof(sb));
                        rows.push_back({true, false, ob, "[tail pad]", "", sb});
                    }

                    /* Monotonic column count by screen width (never jumps backward as you zoom in) */
                    float avail_h = std::max(1.0f, bottom_lim - fy);
                    float min_col_px = 118.0f;
                    int max_cols_by_w = std::max(1, (int)std::floor((strip_w + 10.0f) / min_col_px));
                    int cols = std::max(1, std::min(n.struct_field_cols, max_cols_by_w));
                    int rows_per_col = rows.empty() ? 1 : (int)((rows.size() + (size_t)cols - 1) / (size_t)cols);

                    float rfont_sz = std::max(9.0f * fs, std::min(16.0f * fs, (8.8f + 5.2f * st.cam.zoom) * fs));
                    float row_h = rfont_sz + 4.0f * fs;
                    float col_gap = 12.0f;
                    float col_w = (strip_w - col_gap * (cols - 1)) / (float)cols;
                    bool show_off  = (col_w >= 152.0f);
                    bool show_type = (col_w >= 195.0f);
                    bool show_hdr  = (avail_h >= row_h * 4.0f && col_w >= 132.0f);

                    float hdr_h = show_hdr ? (rfont_sz + 5.0f) : 0.0f;
                    float body_y = fy + hdr_h;
                    float body_h = std::max(1.0f, bottom_lim - body_y);

                    int max_vis_rows = std::max(1, (int)std::floor(body_h / row_h));
                    /* If all rows fit when slightly tightening row_h (down to rfont_sz + 2px), fit them all */
                    if (rows_per_col > max_vis_rows && body_h / (float)rows_per_col >= rfont_sz + 2.0f) {
                        row_h = body_h / (float)rows_per_col;
                        max_vis_rows = rows_per_col;
                    }
                    int draw_rows_per_col = std::min(rows_per_col, max_vis_rows);
                    size_t total_capacity = (size_t)cols * (size_t)draw_rows_per_col;
                    bool truncated = (rows.size() > total_capacity);
                    size_t draw_limit = truncated ? (total_capacity > 0 ? total_capacity - 1 : 0) : rows.size();

                    ImFont *ff = code_font;
                    for (int c = 1; c < cols; c++) {
                        float dx = p0.x + 7.0f + c * (col_w + col_gap) - col_gap * 0.5f;
                        dl->AddLine(ImVec2(dx, fy), ImVec2(dx, bottom_lim), IM_COL32(72, 102, 146, (alpha * 2) / 3), 1.0f);
                    }

                    ImU32 off_col  = IM_COL32(126, 150, 182, alpha);
                    ImU32 name_col = IM_COL32(226, 236, 248, alpha);
                    ImU32 pad_col  = IM_COL32(245, 168, 86, alpha);
                    ImU32 str_col  = IM_COL32(138, 218, 178, alpha);
                    ImU32 type_col = IM_COL32(142, 176, 218, alpha);
                    ImU32 size_col = IM_COL32(162, 188, 220, alpha);
                    ImU32 hdr_col  = IM_COL32(142, 168, 204, alpha);
                    ImU32 rule_col = IM_COL32(82, 114, 158, alpha / 3);

                    bool can_hover_row = hovered && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);

                    /* Render each major column with locked, vertically aligned sub-columns (OFF | FIELD | TYPE/VAL | SIZE) */
                    for (int c = 0; c < cols; c++) {
                        size_t c_start = (size_t)c * (size_t)draw_rows_per_col;
                        if (c_start >= draw_limit) break;
                        size_t c_end = std::min(draw_limit, c_start + (size_t)draw_rows_per_col);
                        float rx = p0.x + 7.0f + c * (col_w + col_gap);

                        /* Measure column-wide max widths so every row in this column aligns cleanly */
                        float max_off_w = show_off ? ff->CalcTextSizeA(rfont_sz, FLT_MAX, 0.0f, "OFF").x : 0.0f;
                        float max_sz_w  = ff->CalcTextSizeA(rfont_sz, FLT_MAX, 0.0f, "SZ").x;
                        float max_name_w = ff->CalcTextSizeA(rfont_sz, FLT_MAX, 0.0f, "FIELD").x;
                        bool col_has_str = false;
                        for (size_t idx_r = c_start; idx_r < c_end; idx_r++) {
                            const SRow &srw = rows[idx_r];
                            if (show_off) {
                                float ow = ff->CalcTextSizeA(rfont_sz, FLT_MAX, 0.0f, srw.off_str.c_str()).x;
                                if (ow > max_off_w) max_off_w = ow;
                            }
                            float sw = ff->CalcTextSizeA(rfont_sz, FLT_MAX, 0.0f, srw.size_str.c_str()).x;
                            if (sw > max_sz_w) max_sz_w = sw;
                            if (!srw.is_pad) {
                                float nw = ff->CalcTextSizeA(rfont_sz, FLT_MAX, 0.0f, srw.name.c_str()).x;
                                if (nw > max_name_w) max_name_w = nw;
                            }
                            if (srw.is_str) col_has_str = true;
                        }

                        float off_col_w = show_off ? (max_off_w + 8.0f) : 0.0f;
                        float name_x = rx + off_col_w;
                        float sz_div_x = rx + col_w - max_sz_w - 6.0f;
                        float rem_w = std::max(0.0f, sz_div_x - name_x - 4.0f);
                        float name_col_w = rem_w;
                        float type_x = name_x;
                        float type_col_w = 0.0f;
                        if (show_type && rem_w > 48.0f) {
                            /* Lock name column width for the whole column; extra zoom width flows straight to TYPE/VALUE */
                            float cap_name = std::max(54.0f, rem_w * 0.40f);
                            name_col_w = std::min(max_name_w + 4.0f, cap_name);
                            type_x = name_x + name_col_w + 8.0f;
                            type_col_w = std::max(0.0f, sz_div_x - type_x - 4.0f);
                        }

                        /* Column header bar + subtle vertical sub-column hairlines */
                        float col_bot = body_y + (float)(c_end - c_start) * row_h;
                        if (show_hdr) {
                            dl->AddRectFilled(ImVec2(rx - 2.0f, fy), ImVec2(rx + col_w + 2.0f, fy + hdr_h - 1.0f),
                                              IM_COL32(255, 255, 255, 14), 2.0f);
                            dl->AddLine(ImVec2(rx - 2.0f, fy + hdr_h - 1.0f), ImVec2(rx + col_w + 2.0f, fy + hdr_h - 1.0f),
                                        IM_COL32(95, 132, 182, alpha / 2), 1.0f);
                            float hy = fy + 1.5f;
                            if (show_off) dl->AddText(ff, rfont_sz * 0.90f, ImVec2(rx, hy), hdr_col, "OFF");
                            dl->AddText(ff, rfont_sz * 0.90f, ImVec2(name_x, hy), hdr_col, "FIELD");
                            if (show_type && type_col_w > 24.0f) {
                                dl->AddText(ff, rfont_sz * 0.90f, ImVec2(type_x, hy), hdr_col, col_has_str ? "VALUE" : "TYPE");
                            }
                            float hsw = ff->CalcTextSizeA(rfont_sz * 0.90f, FLT_MAX, 0.0f, "SIZE").x;
                            dl->AddText(ff, rfont_sz * 0.90f, ImVec2(rx + col_w - hsw, hy), hdr_col, "SIZE");
                        }
                        if (show_off)
                            dl->AddLine(ImVec2(name_x - 4.0f, fy), ImVec2(name_x - 4.0f, col_bot), rule_col, 1.0f);
                        if (show_type && type_col_w > 18.0f)
                            dl->AddLine(ImVec2(type_x - 4.0f, fy), ImVec2(type_x - 4.0f, col_bot), rule_col, 1.0f);
                        dl->AddLine(ImVec2(sz_div_x, fy), ImVec2(sz_div_x, col_bot), rule_col, 1.0f);

                        for (size_t idx_r = c_start; idx_r < c_end; idx_r++) {
                            int r = (int)(idx_r - c_start);
                            const SRow &srw = rows[idx_r];
                            float ry = body_y + r * row_h;
                            ImVec2 rmin(rx - 2.0f, ry - 1.0f);
                            ImVec2 rmax(rx + col_w + 2.0f, ry + row_h - 1.0f);

                            bool row_hov = can_hover_row &&
                                           io.MousePos.x >= rmin.x && io.MousePos.x <= rmax.x &&
                                           io.MousePos.y >= rmin.y && io.MousePos.y <= rmax.y;
                            if (row_hov) {
                                dl->AddRectFilled(rmin, rmax, IM_COL32(90, 160, 255, 46), 2.0f);
                                dl->AddRect(rmin, rmax, IM_COL32(120, 188, 255, 145), 2.0f, 0, 1.0f);
                                hov_field.active = true;
                                hov_field.struct_name = sr.name;
                                hov_field.name = srw.name;
                                hov_field.type_str = srw.type_str;
                                hov_field.off_str = srw.off_str;
                                hov_field.size_str = srw.size_str;
                                hov_field.is_pad = srw.is_pad;
                                hov_field.is_str = srw.is_str;
                            } else if ((r & 1) == 1) {
                                dl->AddRectFilled(rmin, rmax, IM_COL32(255, 255, 255, 9), 2.0f);
                            }

                            /* Right-aligned size */
                            float sz_w = ff->CalcTextSizeA(rfont_sz, FLT_MAX, 0.0f, srw.size_str.c_str()).x;
                            dl->AddText(ff, rfont_sz, ImVec2(rx + col_w - sz_w, ry),
                                        srw.is_pad ? pad_col : size_col, srw.size_str.c_str());

                            /* Offset column */
                            if (show_off) {
                                dl->AddText(ff, rfont_sz, ImVec2(rx, ry), srw.is_pad ? pad_col : off_col, srw.off_str.c_str());
                            }

                            /* Field name column */
                            if (name_col_w > 12.0f) {
                                elide_text_exact(ff, rfont_sz, buf, sizeof(buf), srw.name.c_str(),
                                                 (srw.is_pad || !show_type) ? rem_w : name_col_w);
                                dl->AddText(ff, rfont_sz, ImVec2(name_x, ry), srw.is_pad ? pad_col : name_col, buf);
                            }

                            /* Aligned Type / String value column */
                            if (show_type && !srw.is_pad && !srw.type_str.empty() && type_col_w > 18.0f) {
                                elide_text_exact(ff, rfont_sz, buf, sizeof(buf), srw.type_str.c_str(), type_col_w);
                                dl->AddText(ff, rfont_sz, ImVec2(type_x, ry), srw.is_str ? str_col : type_col, buf);
                            }
                        }
                    }

                    if (truncated) {
                        int c = cols - 1;
                        int r = draw_rows_per_col - 1;
                        float rx = p0.x + 7.0f + c * (col_w + col_gap);
                        float ry = body_y + r * row_h;
                        char mtxt[64];
                        snprintf(mtxt, sizeof(mtxt), "... +%zu more (zoom in)", rows.size() - draw_limit);
                        elide_text_exact(sub_font, rfont_sz, buf, sizeof(buf), mtxt, col_w);
                        dl->AddText(sub_font, rfont_sz, ImVec2(rx, ry), IM_COL32(150, 178, 214, alpha), buf);
                    }
                }
                dl->PopClipRect();
            }

            /* LOD 2: Inline function source body right inside the function card (not on compact Codepath cards) */
            if (show_body && !is_codepath) {
                dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(p1.x - 2.0f, p1.y - 2.0f), true);
                static int s_body_budget_frame = -1;
                static int s_body_loads = 0;
                int bf = ImGui::GetFrameCount();
                if (bf != s_body_budget_frame) { s_body_budget_frame = bf; s_body_loads = 0; }
                if (!st.nodes[i].body_loaded && s_body_loads < 4) {
                    s_body_loads++;
                    ensure_body_loaded(st, st.nodes[i]);
                }
                const FuncRow &bfr = st.idx.funcs[n.row_idx];
                const FileBlameCache *bc = (st.show_blame_gutter && st.git_history.ready && st.git_history.is_git_repo &&
                                            bfr.file_idx < st.idx.file_count)
                                         ? viewer_get_file_blame(st, bfr.file_idx) : nullptr;
                float fy = ty + g_title_sz + g_sub_sz + 8.0f;
                float bottom_lim = p1.y - 6.0f;
                float row_h = g_field_sz + 2.5f;
                dl->AddLine(ImVec2(p0.x + 6.0f, fy - 3.0f), ImVec2(p1.x - 6.0f, fy - 3.0f),
                            IM_COL32(68, 78, 98, alpha), 1.0f);
                size_t drawn = 0;
                float tx_off = bc ? 11.0f : 7.0f;
                for (size_t li = 0; li < st.nodes[i].body_lines.size(); li++) {
                    bool has_more = (li + 1 < st.nodes[i].body_lines.size());
                    if (fy + row_h + (has_more ? row_h : 0.0f) > bottom_lim) break;
                    uint32_t abs_ln = bfr.line + (uint32_t)li;
                    if (bc && abs_ln > 0 && abs_ln <= bc->lines.size() && !bc->lines[abs_ln - 1].short_hash.empty()) {
                        ImU32 bcol = viewer_author_border_col(bc->lines[abs_ln - 1].author_idx, st.git_history, std::min(210, alpha));
                        dl->AddRectFilled(ImVec2(p0.x + 4.5f, fy + 1.0f), ImVec2(p0.x + 8.0f, fy + row_h - 1.0f), bcol);
                    }
                    elide_text_exact(code_font, g_field_sz, buf, sizeof(buf), st.nodes[i].body_lines[li].c_str(), bw - tx_off - 7.0f);
                    dl->AddText(code_font, g_field_sz, ImVec2(p0.x + tx_off, fy), IM_COL32(205, 215, 230, alpha), buf);
                    fy += row_h;
                    drawn++;
                }
                if (drawn < st.nodes[i].body_lines.size() && fy + g_field_sz <= bottom_lim) {
                    char mtxt[48];
                    snprintf(mtxt, sizeof(mtxt), "... +%zu more lines", st.nodes[i].body_lines.size() - drawn);
                    dl->AddText(sub_font, g_field_sz, ImVec2(p0.x + 7.0f, fy), IM_COL32(135, 152, 178, alpha), mtxt);
                }
                dl->PopClipRect();
            }
        }
    };

    /* Execute Z-ordered draw passes (O(degree) edge iteration unless show_all_edges / codepath / DiffStatus!) */
    bool full_edge_scan = st.show_all_edges || is_codepath || !edge_notes.empty() || st.selected_edge >= 0 || diff_detail_edges;
    if (full_edge_scan) {
        for (size_t i = 0; i < st.agg_edges.size(); i++) draw_edge_idx(i, false);
    }
    auto draw_node_layer = [&](auto &&pred) {
        if (use_sdf) {
            for_each_visible_node([&](size_t i) { if (pred(i)) draw_node_idx(i, NodeDrawPass::SdfRectOnly); });
            sdf_flush_batch(dl, origin, clip_max);
            for_each_visible_node([&](size_t i) { if (pred(i)) draw_node_idx(i, NodeDrawPass::OverlayOnly); });
        } else {
            for_each_visible_node([&](size_t i) { if (pred(i)) draw_node_idx(i, NodeDrawPass::FullImGui); });
        }
    };

    if (st.focused_node >= 0) {
        {
            MC_PROF_SCOPE("canvas_detail_nodes");
            draw_node_layer([&](size_t i) { return !node_active[i]; });
        }
        {
            MC_PROF_SCOPE("canvas_detail_edges");
            if (full_edge_scan) {
                for (size_t i = 0; i < st.agg_edges.size(); i++) draw_edge_idx(i, true);
            } else if (st.focused_node < (int)st.node_adj_edges.size()) {
                for (int ei : st.node_adj_edges[st.focused_node]) draw_edge_idx((size_t)ei, true);
            }
        }
        {
            MC_PROF_SCOPE("canvas_detail_nodes");
            draw_node_layer([&](size_t i) { return node_active[i] != 0; });
        }
    } else {
        if (full_edge_scan && diff_detail_edges) {
            /* Draw commit-change edges BEHIND inner cards (routed border-to-border) so card text is never obscured */
            MC_PROF_SCOPE("canvas_detail_edges");
            for (size_t i = 0; i < st.agg_edges.size(); i++) draw_edge_idx(i, true);
        }
        {
            MC_PROF_SCOPE("canvas_detail_nodes");
            draw_node_layer([&](size_t) { return true; });
        }
        if (full_edge_scan && !diff_detail_edges) {
            MC_PROF_SCOPE("canvas_detail_edges");
            for (size_t i = 0; i < st.agg_edges.size(); i++) draw_edge_idx(i, true);
        }
    }

    int hit_node = (hit_active_node >= 0) ? hit_active_node : ((hit_incident_edge < 0) ? hit_bg_node : -1);

    /* Hover tooltip: see-also pill > specific struct field/string > generic node tooltip */
    if (hovered && hit_see_detail >= 0 && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        draw_node_tooltip(hit_see_detail, "See also (click to jump):");
    } else if (hovered && hov_field.active && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        ImGui::BeginTooltip();
        if (hov_field.is_pad) {
            ImGui::TextColored(ImVec4(0.96f, 0.66f, 0.34f, 1.0f), "%s  %s",
                               hov_field.struct_name.c_str(), hov_field.name.c_str());
        } else {
            ImGui::TextColored(ImVec4(0.55f, 0.82f, 1.0f, 1.0f), "%s.%s",
                               hov_field.struct_name.c_str(), hov_field.name.c_str());
        }
        ImGui::TextDisabled("Offset: %s  |  Size: %s", hov_field.off_str.c_str(), hov_field.size_str.c_str());
        if (!hov_field.type_str.empty()) {
            ImGui::Separator();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 34.0f);
            ImVec4 tcol = hov_field.is_str ? ImVec4(0.55f, 0.88f, 0.72f, 1.0f)
                                           : ImVec4(0.74f, 0.85f, 0.98f, 1.0f);
            ImGui::TextColored(tcol, "%s", hov_field.type_str.c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::EndTooltip();
    } else if (hovered && hit_node >= 0 && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        draw_node_tooltip(hit_node, nullptr);
    } else if (hovered && hov_agg_edge >= 0 && hov_agg_edge < (int)st.agg_edges.size() &&
               !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        const AggEdge &ae = st.agg_edges[hov_agg_edge];
        const GraphNode &na = st.nodes[ae.from_node], &nb = st.nodes[ae.to_node];
        const char *fn_a = na.is_struct ? st.idx.structs[na.row_idx].name : st.idx.funcs[na.row_idx].name;
        const char *fn_b = nb.is_struct ? st.idx.structs[nb.row_idx].name : st.idx.funcs[nb.row_idx].name;
        uint8_t ed = edge_diff_status((size_t)hov_agg_edge);
        ImGui::BeginTooltip();
        if (tl_active && ed == 1)      ImGui::TextColored(ImVec4(0.28f, 0.94f, 0.56f, 1.0f), "[+ ADDED CONNECTION]");
        else if (tl_active && ed == 2) ImGui::TextColored(ImVec4(0.96f, 0.36f, 0.40f, 1.0f), "[- REMOVED CONNECTION]");
        else if (tl_active && ed == 3) ImGui::TextColored(ImVec4(0.96f, 0.80f, 0.32f, 1.0f), "[~ MODIFIED CONNECTION]");
        ImGui::TextColored(ImVec4(0.72f, 0.88f, 1.0f, 1.0f), "%s  ->  %s", fn_a ? fn_a : "?", fn_b ? fn_b : "?");
        const char *kstr = (ae.kind == EDGE_CALL) ? "CALL" : (ae.kind == EDGE_READ) ? "READ"
                         : (ae.kind == EDGE_MUTATE) ? "MUTATE" : (ae.kind == EDGE_CALLBACK) ? "CALLBACK"
                         : (ae.kind == EDGE_INDIRECT) ? "INDIRECT" : "EDGE";
        if (ae.label[0])
            ImGui::Text("%s: %s (%dx)%s", kstr, ae.label, ae.count, ae.cross_file ? " [cross-file]" : "");
        else
            ImGui::Text("%s (%dx)%s", kstr, ae.count, ae.cross_file ? " [cross-file]" : "");
        if (tl_active && ed != 0 && !st.git_history.commits.empty()) {
            int cur = std::max(0, std::min((int)st.git_history.commits.size() - 1, st.timeline.cursor));
            const auto &cm = st.git_history.commits[cur];
            const char *anm = (cm.author_idx >= 0 && cm.author_idx < (int)st.git_history.authors.size())
                            ? st.git_history.authors[cm.author_idx].name.c_str() : "";
            ImGui::TextDisabled("Commit %s%s%s", cm.short_hash.c_str(), anm[0] ? " by " : "", anm);
        }
        ImGui::EndTooltip();
    }

    bool clicked = hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                   ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x == 0.0f &&
                   ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).y == 0.0f;
    if (hovered && hit_node >= 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
        is_codepath && !st.nodes[hit_node].is_struct) {
        viewer_nav_record_before_move(st);
        st.codepath_root_fn = st.nodes[hit_node].row_idx;
        viewer_build_layout(st);
        viewer_fit_view(st, avail.x, avail.y);
        viewer_nav_record_after_move(st);
    } else if (clicked) {
        if (hit_see_detail >= 0) {
            viewer_select_node(st, hit_see_detail, true);
        } else if (hit_active_node >= 0) {
            if (io.KeyShift && st.selected_node >= 0) viewer_select_shortest_path(st, st.selected_node, hit_active_node);
            else viewer_select_node(st, hit_active_node, false);
        } else if (hit_incident_edge >= 0) {
            /* Incident edge takes priority over unrelated background nodes; keep st.focused_node visible! */
            st.selected_edge = hit_incident_edge;
            st.selected_node = -1;
            st.selected_sid.clear();
        } else if (hit_bg_node >= 0) {
            if (io.KeyShift && st.selected_node >= 0) viewer_select_shortest_path(st, st.selected_node, hit_bg_node);
            else viewer_select_node(st, hit_bg_node, false);
        } else if (hit_any_edge >= 0) {
            st.selected_edge = hit_any_edge;
            st.selected_node = -1;
            st.selected_sid.clear();
        } else {
            st.selected_node = -1;
            st.selected_edge = -1;
            st.focused_node = -1;
            st.selected_sid.clear();
        }
    }

    /* Right-click context menu on ANY hovered node, edge, or File/Module container */
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        st.ctx_node = -1;
        st.ctx_edge = -1;
        st.ctx_file = INDEX_INVALID_IDX;
        st.ctx_container = -1;
        if (hit_active_node >= 0) {
            st.ctx_node = hit_active_node;
        } else if (hit_incident_edge >= 0) {
            st.ctx_edge = hit_incident_edge;
        } else if (hit_bg_node >= 0) {
            st.ctx_node = hit_bg_node;
        } else if (hit_any_edge >= 0) {
            st.ctx_edge = hit_any_edge;
        } else if (hit_container_detail >= 0 && hit_container_detail < (int)st.containers.size()) {
            const auto &c = st.containers[hit_container_detail];
            if (!c.is_struct_container && c.id < st.idx.file_count) {
                st.ctx_file = c.id;
                st.ctx_container = hit_container_detail;
            }
        }
        if (st.ctx_node >= 0 || st.ctx_edge >= 0 || st.ctx_file != INDEX_INVALID_IDX) {
            ImGui::OpenPopup("##canvas_ctx");
        }
    }

    draw_lens_legend();
    draw_busy_banner(); draw_timeline_bar();
    draw_canvas_context_menu();

    dl->PopClipRect();
}
