/*
 * viewer — Phase 1 native graph shell (design doc §4, Level 2 + packer).
 *
 * Software renderer on SDL2: stdlib-only bitmap text (5x7 font embedded
 * below) so there is no font-file dependency beyond SDL2 itself.
 * Structure-centric clusters: structs are gravity wells, functions are
 * placed near the structs they touch (READ/MUTATE edges). Sticky
 * layout: positions persist to pins.marshal (schema v1: counts only;
 * full pin schema lands with Phase 2 UI pinning — positions are kept
 * in-memory keyed by sid and re-derived deterministically until then).
 *
 * Interactions (Phase 1):
 *   click node/edge  → annotate (opens a small text box; type + Enter)
 *   drag node        → move node (sticky within the session)
 *   mouse wheel      → zoom (semantic zoom thresholds switch L2↔L3-ish)
 *   keys 1/2/3       → force zoom level (2 default)
 *   Ctrl+C / button  → Pack & Copy prompt to clipboard
 *   Esc              → quit
 *
 * Usage: viewer [index.marshal]   (default: codebase_index.marshal)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <SDL.h>
#include "core.h"

static void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) { fprintf(stderr, "viewer: out of memory\n"); exit(1); } return p; }

/* ------------------------------------------------------------------ */
/* ------------------------------------------------------------------ */
/* Text rendering: stb_truetype atlas (vendored, single-header).       */
/* A monospace TTF is baked at startup into a small set of pixel       */
/* sizes; drawing blends coverage into the software framebuffer.       */
/* Fallback: the old 5x7 bitmap font if no TTF can be loaded.          */
/* ------------------------------------------------------------------ */
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

typedef struct { unsigned char cols[5]; } LegacyGlyph;
static const LegacyGlyph FONT5x7[95] = {
#include "font5x7.inc"
};
#define LEGACY_ADV 6

#define FONT_NSLOTS 4
#define FONT_ATLAS_W 1024
#define FONT_ATLAS_H 1024
static const float FONT_SIZES[FONT_NSLOTS] = { 11.0f, 13.0f, 17.0f, 21.0f };
#define FONT_PX_MIN 11.0f
#define FONT_PX_MAX 21.0f

typedef struct {
    unsigned char *alpha;          /* atlas coverage, FONT_ATLAS_W*H */
    stbtt_packedchar chars[FONT_NSLOTS][95];
    float ascent[FONT_NSLOTS];     /* px above baseline per slot */
    float advance[FONT_NSLOTS];    /* monospace advance px per slot */
    int ready;
    int legacy;
} FontAtlas;

static FontAtlas g_font;
static unsigned char *g_font_data = NULL;

static unsigned char *read_whole_file(const char *path, long *out_size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz <= 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    unsigned char *buf = (unsigned char *)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    fclose(f);
    if (out_size) *out_size = sz;
    return buf;
}

static int font_init(void) {
    static const char *candidates[] = {
        "/usr/share/fonts/truetype/liberation2/LiberationMono-Regular.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
        NULL
    };
    const char *envp = getenv("MANAGERC_FONT");
    long fsize = 0;
    unsigned char *data = NULL;
    if (envp && envp[0]) data = read_whole_file(envp, &fsize);
    for (int i = 0; !data && candidates[i]; i++)
        data = read_whole_file(candidates[i], &fsize);
    if (!data) { g_font.legacy = 1; g_font.ready = 1; return 0; }
    g_font_data = data;
    stbtt_fontinfo info;
    if (!stbtt_InitFont(&info, data, 0)) { g_font.legacy = 1; g_font.ready = 1; return 0; }
    g_font.alpha = (unsigned char *)calloc((size_t)FONT_ATLAS_W * FONT_ATLAS_H, 1);
    if (!g_font.alpha) { g_font.legacy = 1; g_font.ready = 1; return 0; }
    stbtt_pack_context pc;
    if (!stbtt_PackBegin(&pc, g_font.alpha, FONT_ATLAS_W, FONT_ATLAS_H, 0, 1, NULL)) {
        free(g_font.alpha); g_font.alpha = NULL;
        g_font.legacy = 1; g_font.ready = 1; return 0;
    }
    stbtt_PackSetOversampling(&pc, 1, 1);
    int ok = 1;
    for (int s = 0; s < FONT_NSLOTS; s++) {
        if (!stbtt_PackFontRange(&pc, data, 0, FONT_SIZES[s], 32, 95, g_font.chars[s])) { ok = 0; break; }
        float scale = stbtt_ScaleForPixelHeight(&info, FONT_SIZES[s]);
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&info, 'M', &adv, &lsb);
        g_font.advance[s] = adv * scale;
        int ascent = 0, descent = 0, gap = 0;
        stbtt_GetFontVMetrics(&info, &ascent, &descent, &gap);
        g_font.ascent[s] = ascent * scale;
    }
    stbtt_PackEnd(&pc);
    if (!ok) { free(g_font.alpha); g_font.alpha = NULL; g_font.legacy = 1; g_font.ready = 1; return 0; }
    g_font.ready = 1; g_font.legacy = 0;
    return 1;
}

static int font_slot_for_px(float px) {
    if (px <= FONT_SIZES[0] + 1.0f) return 0;
    int best = 0; float bd = 1e30f;
    for (int s = 0; s < FONT_NSLOTS; s++) {
        float d = fabsf(px - FONT_SIZES[s]);
        if (d < bd) { bd = d; best = s; }
    }
    return best;
}

/* Width of `s` at pixel size `px` (monospace advance; legacy fallback). */
static int text_width_px(const char *s, float px) {
    if (!s || !s[0]) return 0;
    if (!g_font.ready) font_init();
    if (g_font.legacy) {
        int scale = px >= 17 ? 2 : 1;
        return (int)strlen(s) * LEGACY_ADV * scale;
    }
    int slot = font_slot_for_px(px < FONT_PX_MIN ? FONT_PX_MIN : (px > FONT_PX_MAX ? FONT_PX_MAX : px));
    return (int)((float)strlen(s) * g_font.advance[slot] + 0.5f);
}

/* Pixel height (ascent+descent) for a nominal size. */
static int text_height_px(float px) {
    if (!g_font.ready) font_init();
    if (g_font.legacy) return (px >= 17 ? 14 : 7);
    if (px < FONT_PX_MIN) px = FONT_PX_MIN;
    if (px > FONT_PX_MAX) px = FONT_PX_MAX;
    int slot = font_slot_for_px(px);
    return (int)(FONT_SIZES[slot] + 0.5f);
}

/* ------------------------------------------------------------------ */
/* Software framebuffer                                                */
/* ------------------------------------------------------------------ */
typedef struct {
    SDL_Renderer *ren;
    SDL_Texture *tex;
    uint32_t *px;      /* ARGB packed */
    int w, h;
} FB;

static void fb_put(FB *fb, int x, int y, uint32_t c) {
    if (x < 0 || y < 0 || x >= fb->w || y >= fb->h) return;
    fb->px[y * fb->w + x] = c;
}
static void fb_rect(FB *fb, int x, int y, int w, int h, uint32_t c) {
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++) fb_put(fb, xx, yy, c);
}
static void fb_border(FB *fb, int x, int y, int w, int h, uint32_t c) {
    fb_rect(fb, x, y, w, 1, c); fb_rect(fb, x, y + h - 1, w, 1, c);
    fb_rect(fb, x, y, 1, h, c); fb_rect(fb, x + w - 1, y, 1, h, c);
}
/* Blend `cov` (0..255) of color c over dst pixel. Defined here so both
   lines and text share it. */
static void fb_blend_px(FB *fb, int x, int y, uint32_t c, int cov) {
    if (x < 0 || y < 0 || x >= fb->w || y >= fb->h || cov <= 0) return;
    if (cov >= 255) { fb->px[y * fb->w + x] = c; return; }
    uint32_t dst = fb->px[y * fb->w + x];
    uint32_t inv = 255 - (uint32_t)cov;
    uint32_t r = (((c >> 16) & 0xFF) * (uint32_t)cov + ((dst >> 16) & 0xFF) * inv) / 255;
    uint32_t g = (((c >> 8) & 0xFF) * (uint32_t)cov + ((dst >> 8) & 0xFF) * inv) / 255;
    uint32_t b = ((c & 0xFF) * (uint32_t)cov + (dst & 0xFF) * inv) / 255;
    fb->px[y * fb->w + x] = 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void fb_line_a(FB *fb, int x0, int y0, int x1, int y1, uint32_t c, int dashed, int alpha, int width);
static void fb_line(FB *fb, int x0, int y0, int x1, int y1, uint32_t c, int dashed) {
    fb_line_a(fb, x0, y0, x1, y1, c, dashed, 255, 1);
}
static void fb_line_a(FB *fb, int x0, int y0, int x1, int y1, uint32_t c, int dashed, int alpha, int width) {
    int dx = abs(x1 - x0), dy = -abs(y1 - y0);
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, step = 0;
    for (;;) {
        if (!dashed || ((step >> 2) & 1) == 0) {
            for (int oy = 0; oy < width; oy++)
                for (int ox = 0; ox < width; ox++)
                    fb_blend_px(fb, x0 + ox, y0 + oy, c, alpha);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
        step++;
    }
}
static void fb_circle(FB *fb, int cx, int cy, int r, uint32_t c) {
    for (int x = -r; x <= r; x++) {
        int y2 = r * r - x * x;
        int y = (int)sqrt((double)y2);
        fb_put(fb, cx + x, cy + y, c); fb_put(fb, cx + x, cy - y, c);
        fb_put(fb, cx + y, cy + x, c); fb_put(fb, cx - y, cy + x, c);
    }
}
/* Draw text with its TOP at (x,y), at nominal pixel height `px`.
   Atlas path blends coverage; legacy path keeps the 5x7 look. */
static void fb_text_px(FB *fb, int x, int y, const char *s, uint32_t c, float px) {
    if (!s) return;
    if (!g_font.ready) font_init();
    if (g_font.legacy) {
        int scale = px >= 17 ? 2 : 1;
        int adv = LEGACY_ADV * scale;
        for (int i = 0; s[i]; i++) {
            unsigned char ch = (unsigned char)s[i];
            int gi = (ch >= 32 && ch <= 126) ? ch - 32 : ('?' - 32);
            const LegacyGlyph *g = &FONT5x7[gi];
            for (int col = 0; col < 5; col++) {
                unsigned char bits = g->cols[col];
                for (int row = 0; row < 7; row++)
                    if (bits & (1u << row))
                        fb_rect(fb, x + i * adv + col * scale, y + row * scale, scale, scale, c);
            }
        }
        return;
    }
    if (px < FONT_PX_MIN) px = FONT_PX_MIN;
    if (px > FONT_PX_MAX) px = FONT_PX_MAX;
    int slot = font_slot_for_px(px);
    float adv = g_font.advance[slot];
    /* stbtt_packedchar: xoff/yoff are relative to the pen/baseline origin;
       atlas rect (x0,y0)-(x1,y1). Top of nominal box = baseline+min(yoff1,yoff2). */
    float top_off = 1e30f;
    for (int i = 0; s[i]; i++) {
        unsigned char ch = (unsigned char)s[i];
        int gi = (ch >= 32 && ch <= 126) ? ch - 32 : ('?' - 32);
        const stbtt_packedchar *pc = &g_font.chars[slot][gi];
        float t = pc->yoff < pc->yoff2 ? pc->yoff : pc->yoff2;
        if (t < top_off) top_off = t;
    }
    if (top_off > 1e29f) top_off = 0;
    float baseline = (float)y - top_off;
    float cx = (float)x;
    for (int i = 0; s[i]; i++) {
        unsigned char ch = (unsigned char)s[i];
        int gi = (ch >= 32 && ch <= 126) ? ch - 32 : ('?' - 32);
        const stbtt_packedchar *pc = &g_font.chars[slot][gi];
        int gw = (int)pc->x1 - (int)pc->x0;
        int gh = (int)pc->y1 - (int)pc->y0;
        if (gw > 0 && gh > 0) {
            int ix0 = (int)floorf(cx + pc->xoff);
            int iy0 = (int)floorf(baseline + pc->yoff);
            for (int ry = 0; ry < gh; ry++) {
                int dy = iy0 + ry;
                if (dy < 0 || dy >= fb->h) continue;
                const unsigned char *row = &g_font.alpha[((size_t)pc->y0 + ry) * FONT_ATLAS_W + (size_t)pc->x0];
                for (int rx = 0; rx < gw; rx++) {
                    int dx = ix0 + rx;
                    if (dx < 0 || dx >= fb->w) continue;
                    int cov = row[rx];
                    if (cov > 0) fb_blend_px(fb, dx, dy, c, cov);
                }
            }
        }
        /* advance: packedchar xadvance is in atlas px already */
        cx += pc->xadvance > 0 ? pc->xadvance : adv;
    }
}

/* Line height (px) for a nominal text size. */
static int text_line_px(float px) { return text_height_px(px) + 3; }

/* Text callers use fb_text_px/text_width_px/elide_px directly.

/* Colors (ARGB). */
#define COL_BG        0xFF1B1E24u
#define COL_PANEL     0xFF232732u
#define COL_STRUCT    0xFF3E6FB5u
#define COL_FUNC      0xFF7A8699u
#define COL_FUNC_PUB  0xFF8FB573u
#define COL_EDGE_CALL 0xFF9AA7B8u
#define COL_EDGE_READ 0xFF5B8DEFu
#define COL_EDGE_MUT  0xFFE5534Bu
#define COL_EDGE_INIT 0xFFD9A441u
#define COL_EDGE_IND  0xFF8E7CC3u
#define COL_TEXT      0xFFE8EDF2u
#define COL_DIM       0xFF7C8698u
#define COL_ACCENT    0xFFFFC857u
#define COL_BADGE     0xFFB5453Cu
#define COL_DIMNODE   0xFF454E5Eu
#define COL_DIMEDGE   0xFF39424Eu
#define COL_HULL      0xFF2C3547u
#define COL_HULL_LBL  0xFF8FA8C8u
static uint32_t col_dim(uint32_t c) {
    uint32_t r = ((c >> 16) & 0xFF) * 45 / 100, g = ((c >> 8) & 0xFF) * 45 / 100, b = (c & 0xFF) * 45 / 100;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

/* ------------------------------------------------------------------ */
/* Graph layout (sticky, deterministic)                                */
/* ------------------------------------------------------------------ */
#define MAXNODES 8192
typedef struct {
    uint32_t idx;        /* row index in its table */
    int is_struct;
    float x, y;
    int pinned;
} VNode;

typedef struct {
    CodebaseIndex idx;
    VNode nodes[MAXNODES];
    int nnodes;
    /* lookup row->node position */
    int *struct_node;    /* struct_count entries, -1 = none */
    int *func_node;
    /* annotations */
    Annotation annots[256];
    int nannots;
    int sel_node;        /* node index or -1 */
    int sel_edge;        /* edge row index or -1 */
    char note_buf[512];
    int typing_note;
    float zoom;          /* world->screen scale (animated) */
    float pan_x, pan_y;  /* screen offset (animated) */
    float tgt_zoom;      /* camera targets (smooth zoom/pan ease to these) */
    float tgt_pan_x, tgt_pan_y;
    int zoom_level;      /* 1, 2, 3 (forced or derived) */
    int drag_node;
    float drag_dx, drag_dy;
    /* prompt preview */
    char prompt_buf[65536];
    long prompt_len;
    int show_prompt;
    /* --- UX redesign state (design doc §4) --- */
    int mode;                 /* 0=L1 subsystems 1=L2 graph 2=L3 inspector(focus func) */
    int annotate_mode;        /* 1 = click annotates; 0 = click inspects */
    int focus_node;           /* 1-hop focus center node, -1 = none */
    int show_all_edges;       /* 0 = focused/selected edges only (default) */
    int edge_filter_mask;     /* bit per EdgeKind to draw (default all) */
    int hist[64];             /* breadcrumb node history */
    int hist_len, hist_pos;
    int pins[64];             /* pinned node tray indices */
    int npins;
    char search_buf[128];     /* '/'-search query */
    int searching;
    int inspector_open;       /* L3 right pane visible */
    int insp_edge;            /* edge shown in inspector (-1 none) */
    int insp_scroll;          /* tick scroll for long port lists */
    /* per-file cluster rects for L1 hulls */
    uint32_t *file_of_node;   /* nnodes parallel: file_idx */
    int *cluster_file;        /* unique file idxs in clusters */
    int nclusters;
    /* Visible-edge cache: draw and hit-test MUST share this list so
       invisible connections can never be clicked. Rebuilt whenever
       selection/focus/mode/filter changes (see refresh_visible_edges). */
    uint32_t *vis_edges;      /* edge indices currently drawn */
    int nvis_edges;
    int vis_state_hash;       /* fingerprint of state the list was built for */
    int win_w, win_h;         /* live framebuffer size (resize-aware) */
    float cam_ax, cam_ay;     /* zoom anchor screen point (easing-coupled) */
    int cam_anchor;           /* 1 while a zoom ease is anchored */
} Viewer;

static int viewer_node_for_struct(Viewer *v, uint32_t si) {
    if (si >= v->idx.struct_count) return -1;
    return v->struct_node[si];
}
static int viewer_node_for_func(Viewer *v, uint32_t fi) {
    if (fi >= v->idx.function_count) return -1;
    return v->func_node[fi];
}

/* Louvain cluster of a node via its defining file (structs/funcs).
   INDEX_INVALID_IDX for v1 indexes / unclustered files. */
static uint32_t node_cluster(Viewer *v, int node) {
    if (node < 0 || node >= v->nnodes) return INDEX_INVALID_IDX;
    VNode *n = &v->nodes[node];
    if (n->is_struct) return core_file_cluster(&v->idx, v->idx.structs[n->idx].file_idx);
    return core_file_cluster(&v->idx, v->idx.funcs[n->idx].file_idx);
}

/* Deterministic layout: structs on a grid in file order; each function
   near the centroid of structs it touches (or its file's struct zone). */
static void world_to_screen(Viewer *v, float wx, float wy, int *sx, int *sy);
static void screen_to_world(Viewer *v, int sx, int sy, float *wx, float *wy);
static void add_annotation(Viewer *v, int node_i, int edge_i);

static void elide_px(char *dst, size_t cap, const char *src, int max_px, float px);
static void camera_snap(Viewer *v);
static void camera_zoom_at(Viewer *v, float sx, float sy, float factor);

static void node_size(Viewer *v, VNode *n, int *bw, int *bh) {
    /* Uniform node boxes; labels are elided at draw time to fit. */
    (void)v;
    if (n->is_struct) { *bw = 288; *bh = 44; }
    else { *bw = 288; *bh = 48; }
}

/* Screen-space rect of a node (for overlap tests + hit + draw). */
static void node_rect(Viewer *v, VNode *n, int *x0, int *y0, int *x1, int *y1) {
    /* Screen-space rect: world size scaled by zoom. */
    int bw, bh; node_size(v, n, &bw, &bh);
    bw = (int)(bw * v->zoom); bh = (int)(bh * v->zoom);
    int sx, sy; world_to_screen(v, n->x, n->y, &sx, &sy);
    *x0 = sx - bw / 2; *x1 = sx + bw / 2;
    *y0 = sy - bh / 2; *y1 = sy + bh / 2;
}

static int rects_overlap(int ax0, int ay0, int ax1, int ay1,
                         int bx0, int by0, int bx1, int by1, int pad) {
    return ax0 - pad < bx1 && bx0 - pad < ax1 && ay0 - pad < by1 && by0 - pad < ay1;
}

/* Fit all nodes on screen at 1280x800 (leaves header room). Sets zoom/pan
   and derives the zoom level. Called at startup (F re-fits). */
static void fit_view(Viewer *v, int fbw, int fbh) {
    if (v->nnodes == 0) { v->zoom = 1.0f; v->pan_x = v->pan_y = 0;
        v->tgt_zoom = 1.0f; v->tgt_pan_x = 0; v->tgt_pan_y = 0; return; }
    float minx = 1e30f, miny = 1e30f, maxx = -1e30f, maxy = -1e30f;
    for (int i = 0; i < v->nnodes; i++) {
        if (v->mode == 0 && !v->nodes[i].is_struct) continue;
        int bw, bh; node_size(v, &v->nodes[i], &bw, &bh);
        float hw = bw / 2.0f, hh = bh / 2.0f;
        if (v->nodes[i].x - hw < minx) minx = v->nodes[i].x - hw;
        if (v->nodes[i].y - hh < miny) miny = v->nodes[i].y - hh;
        if (v->nodes[i].x + hw > maxx) maxx = v->nodes[i].x + hw;
        if (v->nodes[i].y + hh > maxy) maxy = v->nodes[i].y + hh;
    }
    float gw = (maxx - minx) > 1 ? (maxx - minx) : 1;
    float gh = (maxy - miny) > 1 ? (maxy - miny) : 1;
    float zx = (fbw - 24) / gw;
    float zy = (fbh - 88) / gh;
    v->zoom = zx < zy ? zx : zy;
    if (v->mode == 0) {
        /* L1 overview: readable floor, top-anchored (hulls readable,
           bundles still visible via pan). Values capped. Sets TARGETS. */
        float z = v->zoom;
        if (z > 0.8f) z = 0.8f;
        if (z < 0.30f) z = 0.30f;
        v->tgt_zoom = z;
        v->tgt_pan_x = (fbw - gw * z) / 2.0f - minx * z;
        v->tgt_pan_y = 64.0f - miny * z;
        v->zoom_level = 1;
        return;
    }
    if (v->zoom > 1.0f) v->zoom = 1.0f;
    if (v->zoom < 0.10f) v->zoom = 0.10f;
    /* Center horizontally; vertically bias to the top (structs) when the
       fit zoom was floored (content taller than screen). */
    v->pan_x = (fbw - gw * v->zoom) / 2.0f - minx * v->zoom;
    if (gh * v->zoom <= (float)(fbh - 88))
        v->pan_y = 64.0f + (fbh - 88 - gh * v->zoom) / 2.0f - miny * v->zoom;
    else
        v->pan_y = 64.0f - miny * v->zoom;
    if (v->zoom < 0.30f) v->zoom_level = 1;
    else if (v->zoom < 1.2f) v->zoom_level = 2;
    else v->zoom_level = 3;
    v->tgt_zoom = v->zoom; v->tgt_pan_x = v->pan_x; v->tgt_pan_y = v->pan_y;
    camera_snap(v);
}

/* Advance selection to the next node (Tab). Structs first, then funcs. */
static void cycle_selection(Viewer *v, int dir) {
    if (v->nnodes == 0) return;
    int cur = v->sel_node;
    for (int step = 0; step < v->nnodes; step++) {
        cur += dir;
        if (cur >= v->nnodes) cur = 0;
        if (cur < 0) cur = v->nnodes - 1;
        if (v->nodes[cur].is_struct) { v->sel_node = cur; v->sel_edge = -1; return; }
    }
    v->sel_node = (v->sel_node + dir + v->nnodes) % v->nnodes;
    v->sel_edge = -1;
}

/* Start an annotation draft for a node/edge and open the note box. */
static void begin_annotate(Viewer *v, int node_i, int edge_i) {
    add_annotation(v, node_i, edge_i);
    v->note_buf[0] = '\0';
    v->typing_note = 1;
    v->show_prompt = 1;
}

/* Deterministic, overlap-aware layout.
   - Structs: shelf-packed rows at the top, sorted by name.
   - Functions: each placed near the centroid of structs it touches,
     then pushed out (spiral) until its rect clears all placed nodes.
   - Orphans: appended in a bottom strip, also collision-resolved.
   Ends with fit_view() so everything is on screen. */
static int cmp_u32_by_name(const void *a, const void *b) {
    const CodebaseIndex *idx = (const CodebaseIndex *)0; (void)idx; (void)a; (void)b;
    return 0; /* replaced below with qsort_r-free insertion sort */
}

/* Deterministic, overlap-free layout.
   - Structs: top band(s), shelf-packed by name.
   - Functions: grid cells below the structs, columns grouped by the
     primary struct they touch (functions sharing a struct sit in
     adjacent columns), rows staggered. Cell size is derived from the
     widest node so rects can never overlap.
   - Orphans (no struct touch): bottom strip cells.
   Ends with fit_view(). */
/* Is node i on screen at current zoom/pan? (for edge culling + labels) */
static int node_on_screen(Viewer *v, VNode *n, int fbw, int fbh) {
    int x0, y0, x1, y1; node_rect(v, n, &x0, &y0, &x1, &y1);
    return x1 >= 0 && y1 >= 64 && x0 < fbw && y0 < fbh;
}

/* Deterministic gravity-well layout (design doc §4 L2).
   - Members are clustered by defining file (the Phase-1 stand-in for
     subsystems until Louvain lands in Phase 2).
   - Each file cluster: its structs form a horizontal well row; each
     function slots into the well of the struct it touches most
     (primary), arranged in a ring/grid around it; functions touching
     no struct go to an "orphans" well.
   - Wells are shelf-packed left-to-right, top-to-bottom across a
     wide landscape canvas, then fit_view() (no zoom floor: the
     default framing is L2-readable because focus dimming hides the
     rest; see draw).
   Collision-free by construction: wells never overlap, slots within
   a well are on a uniform sub-grid offset from the struct center. */
static void layout_graph(Viewer *v) {
    const CodebaseIndex *idx = &v->idx;
    v->nnodes = 0;
    free(v->struct_node); free(v->func_node);
    v->struct_node = xmalloc(sizeof(int) * (idx->struct_count ? idx->struct_count : 1));
    v->func_node = xmalloc(sizeof(int) * (idx->function_count ? idx->function_count : 1));
    for (uint32_t i = 0; i < idx->struct_count; i++) v->struct_node[i] = -1;
    for (uint32_t i = 0; i < idx->function_count; i++) v->func_node[i] = -1;

    const float CELLW = 306.0f, CELLH = 56.0f, WELL_GAP = 22.0f;
    const float CANVAS_W = 2520.0f;

    /* Cluster list: persisted Louvain clusters when present (v2),
       else one synthetic cluster per file (v1 fallback). Wells are
       laid out per CLUSTER (all its files' structs together). */
    int use_persisted = idx->cluster_count > 0;
    uint32_t *cfiles = xmalloc(sizeof(uint32_t) * (idx->file_count ? idx->file_count : 1));
    int *cids = xmalloc(sizeof(int) * ((idx->cluster_count ? idx->cluster_count : idx->file_count) + 1));
    int ncf = 0;
    if (use_persisted) {
        for (uint32_t c = 0; c < idx->cluster_count; c++) cids[ncf++] = (int)c;
        /* order clusters by descending file_count (largest first) */
        for (int i = 1; i < ncf; i++) {
            int key = cids[i]; int j = i;
            while (j > 0 && idx->clusters[cids[j-1]].file_count < idx->clusters[key].file_count) {
                cids[j] = cids[j-1]; j--;
            }
            cids[j] = key;
        }
        for (int i = 0; i < ncf; i++) cfiles[i] = INDEX_INVALID_IDX; /* unused sentinel */
    } else {
        for (uint32_t i = 0; i < idx->struct_count; i++) {
            uint32_t f = idx->structs[i].file_idx;
            if (f == INDEX_INVALID_IDX) continue;
            int seen = 0;
            for (int k = 0; k < ncf; k++) if (cfiles[k] == f) { seen = 1; break; }
            if (!seen) { cfiles[ncf] = f; cids[ncf] = (int)f; ncf++; }
        }
        for (int i = 1; i < ncf; i++) {
            uint32_t key = cfiles[i]; int k2 = cids[i]; int j = i;
            while (j > 0 && strcmp(idx->files[cfiles[j-1]].path, idx->files[key].path) > 0) {
                cfiles[j] = cfiles[j-1]; cids[j] = cids[j-1]; j--;
            }
            cfiles[j] = key; cids[j] = k2;
        }
    }
    v->cluster_file = xmalloc(sizeof(int) * (ncf ? ncf : 1));
    for (int i = 0; i < ncf; i++) v->cluster_file[i] = use_persisted ? cids[i] : (int)cfiles[i];
    v->nclusters = ncf;

    uint32_t *primary = xmalloc(sizeof(uint32_t) * (idx->function_count ? idx->function_count : 1));
    for (uint32_t fi = 0; fi < idx->function_count; fi++) {
        uint32_t best = INDEX_INVALID_IDX; int bestscore = -1;
        for (uint32_t e = 0; e < idx->edge_count; e++) {
            const EdgeRow *ed = &idx->edges[e];
            if (ed->from_fn != fi || ed->struct_idx == INDEX_INVALID_IDX) continue;
            int score = (ed->kind == EDGE_MUTATE) ? 3 : (ed->kind == EDGE_INIT || ed->kind == EDGE_DESTROY) ? 2 : 1;
            if (score > bestscore) { bestscore = score; best = ed->struct_idx; }
        }
        primary[fi] = best;
    }

    float wx = 16.0f, wy = 16.0f, shelf_h = 0;
    for (int ci = 0; ci < ncf; ci++) {
        uint32_t cf = cfiles[ci];
        int this_cid = cids[ci];
        uint32_t srows[512]; int ns = 0;
        for (uint32_t i = 0; i < idx->struct_count && ns < 512; i++) {
            uint32_t sc = use_persisted ? core_file_cluster(idx, idx->structs[i].file_idx)
                                        : idx->structs[i].file_idx;
            uint32_t mine = use_persisted ? (uint32_t)this_cid : cf;
            if (sc == mine) srows[ns++] = i;
        }
        for (int i = 1; i < ns; i++) {
            uint32_t key = srows[i]; int j = i;
            while (j > 0 && strcmp(idx->structs[srows[j-1]].name, idx->structs[key].name) > 0) {
                srows[j] = srows[j-1]; j--;
            }
            srows[j] = key;
        }
        uint32_t frows[2048]; int nf = 0;
        for (uint32_t fi = 0; fi < idx->function_count && nf < 2048; fi++) {
            uint32_t pr = primary[fi];
            if (pr != INDEX_INVALID_IDX &&
                (use_persisted ? core_file_cluster(idx, idx->structs[pr].file_idx) == (uint32_t)this_cid
                               : idx->structs[pr].file_idx == cf))
                frows[nf++] = fi;
        }
        for (int i = 1; i < nf; i++) {
            uint32_t key = frows[i]; int j = i;
            while (j > 0 && strcmp(idx->funcs[frows[j-1]].name, idx->funcs[key].name) > 0) {
                frows[j] = frows[j-1]; j--;
            }
            frows[j] = key;
        }
        int ncols = ns > 0 ? ns : 1;
        if (ncols > 8) ncols = 8;
        /* Column of each func + count per column (for exact height). */
        int *fcol = xmalloc(sizeof(int) * (nf ? nf : 1));
        int *colcount = xmalloc(sizeof(int) * 8);
        for (int c = 0; c < 8; c++) colcount[c] = 0;
        for (int k = 0; k < nf; k++) {
            int col = 0;
            uint32_t pr = primary[frows[k]];
            if (pr != INDEX_INVALID_IDX)
                for (int q = 0; q < ns; q++) if (srows[q] == pr) { col = q; break; }
            if (col >= ncols) col = k % ncols;
            if (col >= 8) col = 7;
            fcol[k] = col;
            colcount[col]++;
        }
        int maxstack = 0;
        for (int c = 0; c < ncols; c++) if (colcount[c] > maxstack) maxstack = colcount[c];
        /* Structs beyond 8 columns wrap into extra struct rows. */
        int srows_needed = ns > 0 ? (ns + ncols - 1) / ncols : 1;
        float well_w = ncols * CELLW + WELL_GAP * 2;
        float well_h = WELL_GAP * 2 + srows_needed * (CELLH + 10.0f) + maxstack * (CELLH + 12.0f);
        if (wx + well_w > CANVAS_W && wx > 16.0f) { wx = 16.0f; wy += shelf_h + 24.0f; shelf_h = 0; }
        float base_x = wx, base_y = wy;
        for (int k = 0; k < ns; k++) {
            if (v->nnodes >= MAXNODES) break;
            int col = k % ncols, srow = k / ncols;
            VNode *n = &v->nodes[v->nnodes];
            n->idx = srows[k]; n->is_struct = 1; n->pinned = 0;
            n->x = base_x + WELL_GAP + col * CELLW + CELLW / 2.0f;
            n->y = base_y + WELL_GAP + srow * (CELLH + 10.0f) + CELLH / 2.0f;
            v->struct_node[srows[k]] = v->nnodes++;
        }
        int *stackidx = xmalloc(sizeof(int) * 8);
        for (int c = 0; c < 8; c++) stackidx[c] = 0;
        for (int k = 0; k < nf; k++) {
            if (v->nnodes >= MAXNODES) break;
            uint32_t fi = frows[k];
            int col = fcol[k];
            int stack = stackidx[col]++;
            VNode *n = &v->nodes[v->nnodes];
            n->idx = fi; n->is_struct = 0; n->pinned = 0;
            n->x = base_x + WELL_GAP + col * CELLW + CELLW / 2.0f;
            n->y = base_y + WELL_GAP + srows_needed * (CELLH + 10.0f) + stack * (CELLH + 12.0f) + CELLH / 2.0f;
            v->func_node[fi] = v->nnodes++;
        }
        free(stackidx); free(fcol); free(colcount);
        wx += well_w + 24.0f;
        if (well_h > shelf_h) shelf_h = well_h;
    }

    /* Orphans + unplaced structs: bottom strip. */
    {
        float ox = 16.0f, oy = wy + shelf_h + 32.0f;
        if (idx->struct_count == 0) oy = 16.0f;
        for (uint32_t fi = 0; fi < idx->function_count; fi++) {
            if (v->func_node[fi] >= 0) continue;
            if (v->nnodes >= MAXNODES) break;
            VNode *n = &v->nodes[v->nnodes];
            n->idx = fi; n->is_struct = 0; n->pinned = 0;
            n->x = ox + CELLW / 2.0f;
            n->y = oy + CELLH / 2.0f;
            v->func_node[fi] = v->nnodes++;
            ox += CELLW;
            if (ox > CANVAS_W) { ox = 16.0f; oy += CELLH + 12.0f; }
        }
        for (uint32_t si = 0; si < idx->struct_count; si++) {
            if (v->struct_node[si] >= 0) continue;
            if (v->nnodes >= MAXNODES) break;
            VNode *n = &v->nodes[v->nnodes];
            n->idx = si; n->is_struct = 1; n->pinned = 0;
            n->x = ox + CELLW / 2.0f;
            n->y = oy + CELLH / 2.0f;
            v->struct_node[si] = v->nnodes++;
            ox += CELLW;
            if (ox > CANVAS_W) { ox = 16.0f; oy += CELLH + 12.0f; }
        }
    }

    free(v->file_of_node);
    v->file_of_node = xmalloc(sizeof(uint32_t) * (v->nnodes ? v->nnodes : 1));
    for (int i = 0; i < v->nnodes; i++) {
        VNode *n = &v->nodes[i];
        v->file_of_node[i] = n->is_struct ? idx->structs[n->idx].file_idx
                                          : idx->funcs[n->idx].file_idx;
    }
    free(cfiles); free(cids); free(primary);
    fit_view(v, v->win_w > 0 ? v->win_w : 1280, v->win_h > 0 ? v->win_h : 800);
}

static void world_to_screen(Viewer *v, float wx, float wy, int *sx, int *sy) {
    *sx = (int)(wx * v->zoom + v->pan_x);
    *sy = (int)(wy * v->zoom + v->pan_y);
}
static void screen_to_world(Viewer *v, int sx, int sy, float *wx, float *wy) {
    *wx = (sx - v->pan_x) / v->zoom;
    *wy = (sy - v->pan_y) / v->zoom;
}

static void rebuild_prompt(Viewer *v) {
    v->prompt_len = core_pack_prompt(&v->idx, v->annots, v->nannots,
                                     v->prompt_buf, sizeof(v->prompt_buf));
    if (v->prompt_len < 0) v->prompt_len = 0;
}

/* ------------------------------------------------------------------ */
/* Rendering                                                           */
/* ------------------------------------------------------------------ */

static uint32_t edge_color(uint32_t kind, int selected) {
    if (selected) return COL_ACCENT;
    switch (kind) {
    case EDGE_CALL: return COL_EDGE_CALL;
    case EDGE_READ: return COL_EDGE_READ;
    case EDGE_MUTATE: return COL_EDGE_MUT;
    case EDGE_INIT: case EDGE_DESTROY: return COL_EDGE_INIT;
    case EDGE_INDIRECT: case EDGE_CALLBACK: return COL_EDGE_IND;
    default: return COL_DIM;
    }
}

/* Write the framebuffer as a binary PPM (P6). Used by --screenshot
   so the viewer can dump a frame without a window/display. */
static int fb_write_ppm(FB *fb, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fprintf(f, "P6\n%d %d\n255\n", fb->w, fb->h);
    for (int i = 0; i < fb->w * fb->h; i++) {
        uint32_t c = fb->px[i];
        unsigned char rgb[3] = { (unsigned char)((c >> 16) & 0xFF),
                                 (unsigned char)((c >> 8) & 0xFF),
                                 (unsigned char)(c & 0xFF) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    return 1;
}

/* Clip a segment to start/end at the borders of the two node rects
   (center-to-center lines cross through boxes). Returns 0 if degenerate. */
static int clip_segment(int x0, int y0, int x1, int y1,
                        int aw, int ah, int bw, int bh, int *ox0, int *oy0, int *ox1, int *oy1) {
    /* A: shrink (x0,y0) toward (x1,y1) until on A's border. */
    double dx = x1 - x0, dy = y1 - y0;
    *ox0 = x0; *oy0 = y0; *ox1 = x1; *oy1 = y1;
    if (dx == 0 && dy == 0) return 0;
    double t = 1.0;
    if (dx > 0 && aw > 0) { double tt = (aw / 2.0) / dx; if (tt < t) t = tt; }
    if (dx < 0 && aw > 0) { double tt = (-aw / 2.0) / dx; if (tt < t) t = tt; }
    if (dy > 0 && ah > 0) { double tt = (ah / 2.0) / dy; if (tt < t) t = tt; }
    if (dy < 0 && ah > 0) { double tt = (-ah / 2.0) / dy; if (tt < t) t = tt; }
    if (t < 0) t = 0; if (t > 1) t = 1;
    *ox0 = x0 + (int)(dx * t); *oy0 = y0 + (int)(dy * t);
    /* B: shrink (x1,y1) toward (x0,y0). */
    t = 1.0;
    if (dx > 0 && bw > 0) { double tt = (bw / 2.0) / dx; if (tt < t) t = tt; }
    if (dx < 0 && bw > 0) { double tt = (-bw / 2.0) / dx; if (tt < t) t = tt; }
    if (dy > 0 && bh > 0) { double tt = (bh / 2.0) / dy; if (tt < t) t = tt; }
    if (dy < 0 && bh > 0) { double tt = (-bh / 2.0) / dy; if (tt < t) t = tt; }
    if (t < 0) t = 0; if (t > 1) t = 1;
    *ox1 = x1 - (int)(dx * t); *oy1 = y1 - (int)(dy * t);
    return (*ox0 != *ox1 || *oy0 != *oy1);
}

/* Size the text that fits a screen box: largest atlas size whose
   text fits width AND height; 0 if even the smallest doesn't fit. */
static float fit_text_px_h(const char *s, int max_w, int max_h) {
    static const float cand[] = { 21.0f, 17.0f, 13.0f, 11.0f };
    for (int i = 0; i < 4; i++)
        if (text_width_px(s, cand[i]) <= max_w && text_height_px(cand[i]) <= max_h) return cand[i];
    return 0;
}
static float fit_text_px(const char *s, int max_w) {
    return fit_text_px_h(s, max_w, 1000000);
}

/* Elide to fit max_px at pixel size `px` (measure == draw: no mismatch). */
static void elide_px(char *dst, size_t cap, const char *src, int max_px, float px) {
    if (!src) src = "";
    if (max_px < 12) max_px = 12;
    if (text_width_px(src, px) <= max_px) { snprintf(dst, cap, "%s", src); return; }
    size_t lo = 0, hi = strlen(src);
    while (lo + 1 < hi) {
        size_t mid = (lo + hi) / 2;
        char tmp[1024];
        size_t take = mid;
        if (take >= sizeof(tmp) - 3) take = sizeof(tmp) - 3;
        memcpy(tmp, src, take); tmp[take] = '\0';
        strcat(tmp, "..");
        if (text_width_px(tmp, px) <= max_px) lo = mid; else hi = mid;
    }
    size_t take = lo;
    if (take >= cap) take = cap - 1;
    memcpy(dst, src, take);
    dst[take] = '\0';
    if (take + 2 < cap) strcat(dst, "..");
}

static int edge_incident(Viewer *v, const EdgeRow *ed, int center);
static int edge_highlight(Viewer *v, const EdgeRow *ed, uint32_t eidx);

/* Frame a subset of nodes: fit their bounds, clamp zoom to [0.55, 1.0]. */
static void frame_nodes(Viewer *v, int *nodes, int nn, int fbw, int fbh) {
    if (nn <= 0) return;
    float minx = 1e30f, miny = 1e30f, maxx = -1e30f, maxy = -1e30f;
    for (int i = 0; i < nn; i++) {
        VNode *n = &v->nodes[nodes[i]];
        int bw, bh; node_size(v, n, &bw, &bh);
        if (n->x - bw/2.0f < minx) minx = n->x - bw/2.0f;
        if (n->y - bh/2.0f < miny) miny = n->y - bh/2.0f;
        if (n->x + bw/2.0f > maxx) maxx = n->x + bw/2.0f;
        if (n->y + bh/2.0f > maxy) maxy = n->y + bh/2.0f;
    }
    float gw = (maxx-minx) > 1 ? maxx-minx : 1;
    float gh = (maxy-miny) > 1 ? maxy-miny : 1;
    float zx = (fbw - 24) / gw, zy = (fbh - 120) / gh;
    v->zoom = zx < zy ? zx : zy;
    if (v->zoom > 1.0f) v->zoom = 1.0f;
    if (v->zoom < 0.55f) v->zoom = 0.55f;
    v->tgt_zoom = v->zoom;
    v->tgt_pan_x = (fbw - gw * v->zoom) / 2.0f - minx * v->zoom;
    v->tgt_pan_y = 72.0f - miny * v->zoom;
    camera_snap(v);
    if (v->zoom < 0.30f) v->zoom_level = 1;
    else if (v->zoom < 1.2f) v->zoom_level = 2;
    else v->zoom_level = 3;
}
/* Frame the focus node + its 1-hop neighbors (focus-first framing). */
static void frame_focus(Viewer *v, int fbw, int fbh) {
    int center = v->focus_node >= 0 ? v->focus_node : v->sel_node;
    if (center < 0) { fit_view(v, fbw, fbh); return; }
    int list[512]; int nl = 0;
    list[nl++] = center;
    for (uint32_t e = 0; e < v->idx.edge_count && nl < 512; e++) {
        const EdgeRow *ed = &v->idx.edges[e];
        if (!edge_incident(v, ed, center)) continue;
        int a = viewer_node_for_func(v, ed->from_fn);
        int b = -1;
        if (ed->to_fn != INDEX_INVALID_IDX) b = viewer_node_for_func(v, ed->to_fn);
        if (b < 0 && ed->struct_idx != INDEX_INVALID_IDX) b = viewer_node_for_struct(v, ed->struct_idx);
        if (a >= 0 && a != center) { int dup=0; for(int k=0;k<nl;k++) if(list[k]==a) dup=1; if(!dup) list[nl++]=a; }
        if (b >= 0 && b != center) { int dup=0; for(int k=0;k<nl;k++) if(list[k]==b) dup=1; if(!dup) list[nl++]=b; }
        if (nl >= 64) break;
    }
    /* Keep the focus at center: include ONLY the focus node, centered
       at a readable zoom, neighbors may be off-screen (pan to see). */
    {
        int one[1] = { center };
        /* frame_nodes floors zoom at 0.55; force 0.8 for readability */
        float saved_floor = 0.55f; (void)saved_floor;
        frame_nodes(v, one, 1, fbw, fbh);
        if (v->tgt_zoom < 0.8f) {
            float wx = v->nodes[center].x, wy = v->nodes[center].y;
            v->tgt_zoom = 0.8f;
            if (v->tgt_zoom > 1.0f) v->tgt_zoom = 1.0f;
            v->tgt_pan_x = fbw * 0.5f - wx * v->tgt_zoom;
            v->tgt_pan_y = (fbh + 64) * 0.5f - wy * v->tgt_zoom;
            camera_snap(v);
        }
        (void)list; (void)nl;
    }
}

/* Resolve an edge's endpoint nodes (-1 if unresolvable). Shared by draw
   and hit-testing so both see exactly the same geometry. */
static int edge_endpoints(Viewer *v, const EdgeRow *ed, int *from_node, int *to_node) {
    int fn = viewer_node_for_func(v, ed->from_fn);
    if (fn < 0) return 0;
    *from_node = fn;
    *to_node = -1;
    if (ed->to_fn != INDEX_INVALID_IDX) {
        int tn = viewer_node_for_func(v, ed->to_fn);
        if (tn >= 0) { *to_node = tn; return 1; }
    }
    if (ed->struct_idx != INDEX_INVALID_IDX) {
        int tn = viewer_node_for_struct(v, ed->struct_idx);
        if (tn >= 0) { *to_node = tn; return 1; }
    }
    return 0;
}

/* THE visibility predicate: one place decides "is this edge drawn?".
   Draw renders exactly this set; hit_edge searches exactly this set. */
static int edge_should_draw(Viewer *v, const EdgeRow *ed, uint32_t eidx, int fbw, int fbh) {
    if (ed->to_fn == ed->from_fn && ed->to_fn != INDEX_INVALID_IDX) return 0;
    if (!(v->edge_filter_mask & (1u << (ed->kind < 32 ? ed->kind : 0)))) return 0;
    int hl = edge_highlight(v, ed, eidx);
    int has_focus = (v->focus_node >= 0 || v->sel_node >= 0 || v->sel_edge >= 0);
    /* Ghost edges keep the map connected-looking with no focus;
       show_all/hl are full-strength. L1 (mode 0) handled by bundles. */
    /* Ghost context edges are drawn faint but ARE in the visible set
       (and therefore clickable) — connections never just vanish. */
    int show = hl || ((int)eidx == v->sel_edge) ||
               (v->show_all_edges && v->mode >= 1) ||
               (v->mode >= 1);
    if (!show) return 0;
    if (v->mode == 0 && !hl) return 0;
    int fn, tn;
    if (!edge_endpoints(v, ed, &fn, &tn)) return 0;
    /* Cull edges reaching far off-screen (keeps the fan readable);
       picking uses this same list, so culled = unclickable, always. */
    {
        int x0, y0, x1, y1, ax0, ay0, ax1, ay1;
        node_rect(v, &v->nodes[fn], &ax0, &ay0, &ax1, &ay1);
        node_rect(v, &v->nodes[tn], &x0, &y0, &x1, &y1);
        const int M = 260;
        if (ax1 < -M || ay1 < 64 - M || ax0 > fbw + M || ay0 > fbh + M) return 0;
        if (x1 < -M || y1 < 64 - M || x0 > fbw + M || y0 > fbh + M) return 0;
    }
    (void)has_focus;
    return 1;
}

static int vis_state_fingerprint(Viewer *v) {
    return (v->mode * 1000003) ^ (v->focus_node * 7919) ^ (v->sel_node * 104729) ^
           (v->sel_edge * 1299709) ^ (v->show_all_edges * 15485863) ^
           (int)v->edge_filter_mask ^ (v->zoom_level * 31337) ^
           (int)(v->zoom * 1000.0f) ^ (int)v->pan_x ^ ((int)v->pan_y << 3);
}

static void refresh_visible_edges(Viewer *v, int fbw, int fbh) {
    int fp = vis_state_fingerprint(v);
    if (fp == v->vis_state_hash && v->vis_edges) return;
    free(v->vis_edges);
    v->vis_edges = xmalloc(sizeof(uint32_t) * (v->idx.edge_count ? v->idx.edge_count : 1));
    v->nvis_edges = 0;
    for (uint32_t e = 0; e < v->idx.edge_count; e++) {
        const EdgeRow *ed = &v->idx.edges[e];
        if (!edge_should_draw(v, ed, e, fbw, fbh)) continue;
        int dup = 0;
        for (int k = 0; k < v->nvis_edges; k++) {
            const EdgeRow *o = &v->idx.edges[v->vis_edges[k]];
            if (o->from_fn == ed->from_fn && o->to_fn == ed->to_fn &&
                o->struct_idx == ed->struct_idx && o->field_idx == ed->field_idx &&
                o->kind == ed->kind) { dup = 1; break; }
        }
        if (!dup) v->vis_edges[v->nvis_edges++] = e;
    }
    v->vis_state_hash = fp;
}

/* Is edge e incident to node `center` (func/struct endpoint)? */
static int edge_incident(Viewer *v, const EdgeRow *ed, int center) {
    if (center < 0) return 0;
    int fn = viewer_node_for_func(v, ed->from_fn);
    if (fn == center) return 1;
    if (ed->to_fn != INDEX_INVALID_IDX && viewer_node_for_func(v, ed->to_fn) == center) return 1;
    if (ed->struct_idx != INDEX_INVALID_IDX && viewer_node_for_struct(v, ed->struct_idx) == center) return 1;
    return 0;
}
/* Is node `n` the focus, a 1-hop neighbor of focus, or focused-edge end? */
static int node_highlight(Viewer *v, int n) {
    if (v->focus_node < 0 && v->sel_node < 0 && v->sel_edge < 0) return 1;
    if (n == v->focus_node || n == v->sel_node) return 1;
    int center = v->focus_node >= 0 ? v->focus_node : v->sel_node;
    int insp = v->insp_edge;
    for (uint32_t e = 0; e < v->idx.edge_count; e++) {
        const EdgeRow *ed = &v->idx.edges[e];
        if ((int)e == v->sel_edge || (int)e == insp) {
            if (edge_incident(v, ed, n)) return 1;
        }
        if (center >= 0 && edge_incident(v, ed, center) && edge_incident(v, ed, n)) return 1;
    }
    return 0;
}
static int edge_highlight(Viewer *v, const EdgeRow *ed, uint32_t eidx) {
    if ((int)eidx == v->sel_edge || (int)eidx == v->insp_edge) return 1;
    int center = v->focus_node >= 0 ? v->focus_node : v->sel_node;
    if (center < 0) return 0;
    return edge_incident(v, ed, center);
}
static void hist_push(Viewer *v, int node) {
    if (node < 0) return;
    if (v->hist_len > 0 && v->hist[v->hist_pos] == node) return;
    if (v->hist_pos + 1 < v->hist_len) v->hist_len = v->hist_pos + 1;
    if (v->hist_len >= 64) {
        memmove(v->hist, v->hist + 1, sizeof(int) * 63);
        v->hist_len = 63;
    }
    v->hist[v->hist_len++] = node;
    v->hist_pos = v->hist_len - 1;
}
static void select_node(Viewer *v, int node) {
    v->sel_node = node;
    v->sel_edge = -1;
    v->insp_edge = -1;
    if (node >= 0) {
        v->focus_node = node;
        hist_push(v, node);
        if (!v->nodes[node].is_struct) { v->mode = 2; v->inspector_open = 1; }
        else v->mode = 1;
    }
}
static int is_pinned(Viewer *v, int node) {
    for (int i = 0; i < v->npins; i++) if (v->pins[i] == node) return 1;
    return 0;
}
static void toggle_pin(Viewer *v, int node) {
    if (node < 0) return;
    for (int i = 0; i < v->npins; i++)
        if (v->pins[i] == node) { memmove(v->pins + i, v->pins + i + 1, sizeof(int) * (v->npins - i - 1)); v->npins--; return; }
    if (v->npins < 64) v->pins[v->npins++] = node;
}
static void center_on(Viewer *v, int node, int fbw, int fbh) {
    if (node < 0 || node >= v->nnodes) return;
    int sx = fbw / 2, sy = (fbh + 64) / 2;
    /* Target only; current eases there, so searches animate instead of jumping. */
    v->tgt_zoom = v->zoom;
    v->tgt_pan_x = sx - v->nodes[node].x * v->zoom;
    v->tgt_pan_y = sy - v->nodes[node].y * v->zoom;
    v->cam_anchor = 0;
}
/* Snap camera to targets immediately (fit/frame/search jumps). */
static void camera_snap(Viewer *v) {
    v->zoom = v->tgt_zoom; v->pan_x = v->tgt_pan_x; v->pan_y = v->tgt_pan_y;
    v->cam_anchor = 0;
}
/* Zoom targets about a screen point (cursor anchor). Single source for
   wheel + keyboard zoom; camera_tick eases current toward these. */
static void camera_zoom_at(Viewer *v, float sx, float sy, float factor) {
    if (!(factor > 0)) return;
    float wx = (sx - v->tgt_pan_x) / v->tgt_zoom;
    float wy = (sy - v->tgt_pan_y) / v->tgt_zoom;
    float nz = v->tgt_zoom * factor;
    if (nz < 0.08f) nz = 0.08f;
    if (nz > 8.0f) nz = 8.0f;
    v->tgt_zoom = nz;
    v->tgt_pan_x = sx - wx * nz;
    v->tgt_pan_y = sy - wy * nz;
    v->cam_ax = sx; v->cam_ay = sy; v->cam_anchor = 1;
    if (nz < 0.30f) v->zoom_level = 1;
    else if (nz < 1.2f) v->zoom_level = 2;
    else v->zoom_level = 3;
}

static void file_base(const char *path, char *dst, size_t cap) {
    const char *slash = strrchr(path ? path : "", '/');
    const char *name = slash ? slash + 1 : (path ? path : "");
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", name);
    char *dot = strrchr(tmp, '.');
    if (dot && dot != tmp) *dot = '\0';
    snprintf(dst, cap, "%s", tmp);
}

static void draw_viewer(Viewer *v, FB *fb) {
    const CodebaseIndex *idx = &v->idx;
    int has_focus = (v->focus_node >= 0 || v->sel_node >= 0 || v->sel_edge >= 0);
    fb_rect(fb, 0, 0, fb->w, fb->h, COL_BG);
    int insp_w = (v->inspector_open && v->mode == 2) ? 420 : 0;

    /* ---- L1 subsystem map (screen-space, zoom-independent) ---- */
    if (v->mode == 0) {
        /* One box per cluster/file in a grid; bundles between boxes.
           screen_to_world lets clicks use the usual node-hit path:
           each box is a node-rect proxy (see hit handling in input). */
        int persisted = v->idx.cluster_count > 0;
        int nc = v->nclusters > 0 ? v->nclusters : 1;
        int cols = (int)sqrt((double)nc) + 1;
        int bw2 = (fb->w - 40) / cols;
        int rows = (nc + cols - 1) / cols;
        int bh2 = (fb->h - 110) / (rows > 0 ? rows : 1);
        if (bh2 > 170) bh2 = 170;
        if (bh2 < 110) bh2 = 110;
        int bx0i = 20, by0i = 76;
        /* box centers (pass 1: geometry only, so bundles can draw first) */
        int *bcx = xmalloc(sizeof(int) * nc), *bcy = xmalloc(sizeof(int) * nc);
        for (int ci = 0; ci < nc; ci++) {
            int bx = bx0i + (ci % cols) * (bw2 + 12);
            int by = by0i + (ci / cols) * (bh2 + 16);
            bcx[ci] = bx + bw2 / 2; bcy[ci] = by + bh2 / 2;
        }
        (void)0;
        /* bundles between boxes (drawn first; opaque boxes paint over) */
        for (int a = 0; a < nc; a++) {
            for (int b = a + 1; b < nc; b++) {
                uint32_t fa = (uint32_t)v->cluster_file[a], fb2 = (uint32_t)v->cluster_file[b];
                int cnt_mut = 0, cnt_read = 0, cnt_call = 0;
                for (uint32_t e = 0; e < idx->edge_count; e++) {
                    const EdgeRow *ed = &idx->edges[e];
                    int fn = viewer_node_for_func(v, ed->from_fn);
                    if (fn < 0) continue;
                    uint32_t nca = persisted ? node_cluster(v, fn) : v->file_of_node[fn];
                    int tn = -1;
                    if (ed->to_fn != INDEX_INVALID_IDX) tn = viewer_node_for_func(v, ed->to_fn);
                    if (tn < 0 && ed->struct_idx != INDEX_INVALID_IDX) tn = viewer_node_for_struct(v, ed->struct_idx);
                    if (tn < 0) continue;
                    uint32_t ncb = persisted ? node_cluster(v, tn) : v->file_of_node[tn];
                    int hit = (nca == fa && ncb == fb2) || (nca == fb2 && ncb == fa);
                    if (!hit) continue;
                    if (ed->kind == EDGE_MUTATE) cnt_mut++;
                    else if (ed->kind == EDGE_READ) cnt_read++;
                    else if (ed->kind == EDGE_CALL) cnt_call++;
                }
                int tot = cnt_mut + cnt_read + cnt_call;
                if (!tot) continue;
                uint32_t col = cnt_mut ? COL_EDGE_MUT : (cnt_read ? COL_EDGE_READ : COL_EDGE_CALL);
                /* Edge-to-edge (box borders), not center-to-center:
                   lines stay in the gutters and never cross box text. */
                int ax0 = bx0i + (a % cols) * (bw2 + 12), ay0 = by0i + (a / cols) * (bh2 + 16);
                int bx2 = bx0i + (b % cols) * (bw2 + 12), by2 = by0i + (b / cols) * (bh2 + 16);
                int ex0 = bcx[a], ey0 = bcy[a], ex1 = bcx[b], ey1 = bcy[b];
                int dx = ex1 - ex0, dy = ey1 - ey0;
                if (dx != 0 || dy != 0) {
                    double t = 1.0;
                    if (dx > 0) { double tt = ((ax0 + bw2) - ex0) / (double)dx; if (tt < t) t = tt; }
                    if (dx < 0) { double tt = (ax0 - ex0) / (double)dx; if (tt < t) t = tt; }
                    if (dy > 0) { double tt = ((ay0 + bh2) - ey0) / (double)dy; if (tt < t) t = tt; }
                    if (dy < 0) { double tt = (ay0 - ey0) / (double)dy; if (tt < t) t = tt; }
                    if (t < 0) t = 0; if (t > 1) t = 1;
                    ex0 += (int)(dx * t); ey0 += (int)(dy * t);
                    t = 1.0;
                    if (dx > 0) { double tt = (bx2 - ex1) / (double)dx; if (tt < t) t = tt; }
                    if (dx < 0) { double tt = ((bx2 + bw2) - ex1) / (double)dx; if (tt < t) t = tt; }
                    if (dy > 0) { double tt = (by2 - ey1) / (double)dy; if (tt < t) t = tt; }
                    if (dy < 0) { double tt = ((by2 + bh2) - ey1) / (double)dy; if (tt < t) t = tt; }
                    if (t < 0) t = 0; if (t > 1) t = 1;
                    ex1 -= (int)(dx * t); ey1 -= (int)(dy * t);
                }
                fb_line(fb, ex0, ey0, ex1, ey1, col_dim(col), 0);
                fb_line(fb, ex0, ey0 + 1, ex1, ey1 + 1, col_dim(col), 0);
                int mx = (ex0 + ex1) / 2, my = (ey0 + ey1) / 2;
                if (mx < 44) mx = 44; if (mx > fb->w - 44) mx = fb->w - 44;
                if (my < 70) my = 70; if (my > fb->h - 60) my = fb->h - 60;
                char lbl2[128];
                snprintf(lbl2, sizeof(lbl2), "%dR %dM %dC", cnt_read, cnt_mut, cnt_call);
                fb_rect(fb, mx - 40, my - 8, 80, 16, COL_PANEL);
                fb_text_px(fb, mx - 36, my - 4, lbl2, COL_TEXT, 12.0f);
            }
        }
        for (int ci = 0; ci < nc; ci++) {
            int bx = bx0i + (ci % cols) * (bw2 + 12);
            int by = by0i + (ci / cols) * (bh2 + 16);
            uint32_t want = (uint32_t)v->cluster_file[ci];
            int nstructs = 0, nfuncs = 0;
            for (int i = 0; i < v->nnodes; i++) {
                uint32_t ncl = persisted ? node_cluster(v, i) : v->file_of_node[i];
                if (ncl != want) continue;
                if (v->nodes[i].is_struct) nstructs++; else nfuncs++;
            }
            fb_rect(fb, bx, by, bw2, bh2, COL_HULL);
            fb_border(fb, bx, by, bw2, bh2, COL_HULL_LBL);
            char lbl[256], eb[256];
            if (persisted && want < v->idx.cluster_count) {
                const ClusterRow *cr = &v->idx.clusters[want];
                double Q = cr->modularity_x1000 / 1000.0;
                snprintf(lbl, sizeof(lbl), "%s  %uF %uS in=%u out=%u Q=%.2f",
                         cr->name, cr->file_count, (uint32_t)nstructs,
                         cr->internal_weight, cr->external_weight, Q);
            } else {
                char base[128];
                file_base(idx->files[want].path, base, sizeof(base));
                snprintf(lbl, sizeof(lbl), "%s  %uF %dS %dFn", base, 1u, nstructs, nfuncs);
            }
            elide_px(eb, sizeof(eb), lbl, bw2 - 16, 13.0f);
            fb_text_px(fb, bx + 8, by + 8, eb, COL_HULL_LBL, 13.0f);
            /* member chips: first few struct names */
            int py = by + 28, shown = 0;
            for (int i = 0; i < v->nnodes && shown < 6; i++) {
                if (!v->nodes[i].is_struct) continue;
                uint32_t ncl = persisted ? node_cluster(v, i) : v->file_of_node[i];
                if (ncl != want) continue;
                char eb2[128];
                elide_px(eb2, sizeof(eb2), idx->structs[v->nodes[i].idx].name, bw2 - 16, 12.0f);
                fb_text_px(fb, bx + 8, py, eb2, COL_TEXT, 12.0f);
                py += 15; shown++;
            }
            if (nstructs > shown) {
                char more[32]; snprintf(more, sizeof(more), "+%d more", nstructs - shown);
                fb_text_px(fb, bx + 8, py, more, COL_DIM, 12.0f);
            }
            /* stash box rect in world coords for hit-testing via a^{-1}:
               store screen rect in bcx/bcy arrays encoded in node pan? Simpler:
               recompute in hit path from same formula (see l1_box_at). */
        }
        free(bcx); free(bcy);
        /* L1 done: skip edges+nodes (boxes/bundles only). */
        goto l1_footer;
    }

    /* ---- Edges (exactly the visible set; hit-testing searches it too) ---- */
    refresh_visible_edges(v, fb->w, fb->h);
    for (int vi = 0; vi < v->nvis_edges; vi++) {
        uint32_t e = v->vis_edges[vi];
        const EdgeRow *ed = &idx->edges[e];
        int hl = edge_highlight(v, ed, e);
        int from_node, to_node;
        if (!edge_endpoints(v, ed, &from_node, &to_node)) continue;
        int aw, ah, bw2, bh2;
        node_size(v, &v->nodes[from_node], &aw, &ah);
        node_size(v, &v->nodes[to_node], &bw2, &bh2);
        aw = (int)(aw * v->zoom); ah = (int)(ah * v->zoom);
        bw2 = (int)(bw2 * v->zoom); bh2 = (int)(bh2 * v->zoom);
        int x0, y0, x1, y1;
        world_to_screen(v, v->nodes[from_node].x, v->nodes[from_node].y, &x0, &y0);
        world_to_screen(v, v->nodes[to_node].x, v->nodes[to_node].y, &x1, &y1);
        int cx0, cy0, cx1, cy1;
        if (!clip_segment(x0, y0, x1, y1, aw, ah, bw2, bh2, &cx0, &cy0, &cx1, &cy1)) continue;
        int selected = ((int)e == v->sel_edge || (int)e == v->insp_edge);
        int dashed = (ed->kind == EDGE_INDIRECT || ed->kind == EDGE_CALLBACK);
        uint32_t col = edge_color(ed->kind, selected);
        int alpha = 255, width = 1;
        if (selected) { alpha = 255; width = 2; }
        else if (hl) { alpha = 235; width = 2; }
        else if (has_focus) { alpha = 90; width = 1; col = edge_color(ed->kind, 0); }
        else { alpha = 110; width = 1; col = edge_color(ed->kind, 0); }
        fb_line_a(fb, cx0, cy0, cx1, cy1, col, dashed, alpha, width);
    }

l1_footer:
    if (v->mode != 0) {
    /* ---- Nodes ---- */
    for (int i = 0; i < v->nnodes; i++) {
        VNode *n = &v->nodes[i];
        if (v->mode == 0 && !n->is_struct) continue; /* L1: structs/bundles only */
        int sx, sy; world_to_screen(v, n->x, n->y, &sx, &sy);
        int bw, bh; node_size(v, n, &bw, &bh);
        int sw = (int)(bw * v->zoom), sh = (int)(bh * v->zoom);
        if (sx + sw / 2 < 0 || sy + sh / 2 < 64 || sx - sw / 2 >= fb->w - insp_w || sy - sh / 2 >= fb->h) continue;
        int hl = node_highlight(v, i);
        int is_focus = (i == v->focus_node || i == v->sel_node);
        uint32_t fill, border = COL_TEXT;
        char labelbuf[256];
        if (n->is_struct) {
            const StructRow *sr = &idx->structs[n->idx];
            fill = COL_STRUCT;
            if (!hl && has_focus) fill = col_dim(fill);
            if (is_focus) border = COL_ACCENT;
            if (is_pinned(v, i)) border = COL_BADGE;
            fb_rect(fb, sx - sw / 2, sy - sh / 2, sw, sh, fill);
            fb_border(fb, sx - sw / 2, sy - sh / 2, sw, sh, border);
            {
                char extra[64];
                snprintf(extra, sizeof(extra), "%u fields", sr->field_count);
                /* labelbuf elided to the SCREEN box, then sized to fit */
                /* Pick the largest size fitting the box first, THEN
                   elide at that size (eliding at 12px and upscaling
                   re-overflowed the box and clipped the text). */
                /* Two lines (name + fields): budget each line to half
                   the box height so text never spills outside. */
                float tpx0 = fit_text_px_h(sr->name, sw - 12, (sh - 10) / 2);
                float tpx = tpx0 > 0 ? tpx0 : 11.0f;
                elide_px(labelbuf, sizeof(labelbuf), sr->name, sw - 12, tpx);
                if (tpx0 > 0) {
                    int th = text_height_px(tpx);
                    int lw = text_width_px(labelbuf, tpx);
                    fb_text_px(fb, sx - lw / 2, sy - th - 2, labelbuf, COL_TEXT, tpx);
                    float epx = tpx >= 16 ? 13.0f : 11.0f;
                    if (sh >= 2 * th + 10) {
                        int ew = text_width_px(extra, epx);
                        if (ew <= sw - 12)
                            fb_text_px(fb, sx - ew / 2, sy + 2, extra, COL_DIM, epx);
                    }
                }
            }
            continue;
        } else {
            fill = idx->funcs[n->idx].is_public ? COL_FUNC_PUB : COL_FUNC;
            if (!hl && has_focus) fill = col_dim(fill);
            {
                float tpx0 = fit_text_px_h(idx->funcs[n->idx].name, sw - 12, sh - 8);
                elide_px(labelbuf, sizeof(labelbuf), idx->funcs[n->idx].name, sw - 12, tpx0 > 0 ? tpx0 : 11.0f);
            }
        }
        if (is_focus) border = COL_ACCENT;
        if (is_pinned(v, i)) border = COL_BADGE;
        fb_rect(fb, sx - sw / 2, sy - sh / 2, sw, sh, fill);
        fb_border(fb, sx - sw / 2, sy - sh / 2, sw, sh, border);
        if (v->mode >= 1) {
            float tpx = fit_text_px_h(labelbuf, sw - 12, sh - 8);
            if (tpx > 0) {
                int th = text_height_px(tpx);
                int lw = text_width_px(labelbuf, tpx);
                fb_text_px(fb, sx - lw / 2, sy - th / 2, labelbuf, COL_TEXT, tpx);
            }
        }
    }

    } /* end mode!=0 nodes */
    /* Blast highlight ring on focus (graph modes only). */
    if (v->mode != 0 && v->focus_node >= 0 && v->focus_node < v->nnodes) {
        int sx, sy; world_to_screen(v, v->nodes[v->focus_node].x, v->nodes[v->focus_node].y, &sx, &sy);
        fb_circle(fb, sx, sy, 34, COL_ACCENT);
    }

    /* ---- Header ---- */
    fb_rect(fb, 0, 0, fb->w, 56, COL_PANEL);
    {
        char hdr[512];
        snprintf(hdr, sizeof(hdr), "ManagerC  %s  L%d  %uS %uF %uE  annots=%d tokens~%ld%s",
                 v->mode == 0 ? "SUBSYSTEMS" : (v->mode == 1 ? "GRAPH" : "INSPECTOR"),
                 v->zoom_level, idx->struct_count, idx->function_count, idx->edge_count,
                 v->nannots, core_estimate_tokens(v->prompt_buf),
                 v->show_all_edges ? " [all-edges]" : "");
        char hbuf[512];
        int lx = fb->w - insp_w - 380;
        elide_px(hbuf, sizeof(hbuf), hdr, fb->w - insp_w - 380 - 20, 16.0f);
        fb_text_px(fb, 10, 10, hbuf, COL_TEXT, 16.0f);
        fb_text_px(fb, lx, 10, "READ ", COL_EDGE_READ, 16.0f);
        fb_text_px(fb, lx + 90, 10, "MUTATE ", COL_EDGE_MUT, 16.0f);
        fb_text_px(fb, lx + 230, 10, "CALL ", COL_EDGE_CALL, 16.0f);
        fb_text_px(fb, lx + 320, 10, "INDIR.", COL_EDGE_IND, 16.0f);
    }
    {
        const char *hints = v->typing_note ? "typing note: Enter=save Esc=cancel"
                            : v->searching ? "search: Enter=jump Esc=cancel"
                            : "[1/2/3][F fit][/][Tab][N annot][click insp][drag pan][^C pack][Bksp][Esc]";
        char hb[256];
        elide_px(hb, sizeof(hb), hints, fb->w - insp_w - 24, 12.0f);
        fb_text_px(fb, 10, 30, hb, COL_DIM, 12.0f);
    }

    /* Breadcrumb history (top-left under header). */
    if (v->hist_len > 0) {
        int bx = 10, by = 62;
        fb_text_px(fb, bx, by, "hist:", COL_DIM, 12.0f);
        bx += 40;
        for (int i = 0; i < v->hist_len && bx < fb->w - insp_w - 120; i++) {
            int nd = v->hist[i];
            if (nd < 0 || nd >= v->nnodes) continue;
            const char *nm = v->nodes[nd].is_struct ? idx->structs[v->nodes[nd].idx].name
                                                    : idx->funcs[v->nodes[nd].idx].name;
            char tmp[128]; char eb[128];
            snprintf(tmp, sizeof(tmp), "%s%s", i == v->hist_pos ? ">" : "", nm);
            elide_px(eb, sizeof(eb), tmp, 140, 12.0f);
            uint32_t col = (i == v->hist_pos) ? COL_ACCENT : COL_TEXT;
            fb_text_px(fb, bx, by, eb, col, 12.0f);
            bx += text_width_px(eb, 12.0f) + 14;
            if (i + 1 < v->hist_len) { fb_text_px(fb, bx, by, "/", COL_DIM, 12.0f); bx += 10; }
        }
    }

    /* Pinned tray (top-right under header, click pins to unpin). */
    if (v->npins > 0) {
        int tx = fb->w - insp_w - 10, ty = 62;
        fb_text_px(fb, tx - text_width_px("pinned:", 12.0f), ty, "pinned:", COL_DIM, 12.0f);
        tx -= 8;
        for (int i = v->npins - 1; i >= 0 && tx > fb->w / 2; i--) {
            int nd = v->pins[i];
            if (nd < 0 || nd >= v->nnodes) continue;
            const char *nm = v->nodes[nd].is_struct ? idx->structs[v->nodes[nd].idx].name
                                                    : idx->funcs[v->nodes[nd].idx].name;
            char eb[128]; elide_px(eb, sizeof(eb), nm, 120, 12.0f);
            int w = text_width_px(eb, 12.0f) + 16;
            fb_rect(fb, tx - w, ty - 4, w, 20, COL_BADGE);
            fb_text_px(fb, tx - w + 8, ty, eb, COL_TEXT, 12.0f);
            tx -= w + 6;
        }
    }

    /* ---- L3 Inspector pane (right) ---- */
    if (v->inspector_open && v->mode == 2 && v->focus_node >= 0 && v->focus_node < v->nnodes &&
        !v->nodes[v->focus_node].is_struct) {
        const FuncRow *fr = &idx->funcs[v->focus_node];
        int ix = fb->w - insp_w, iy = 56, iw = insp_w, ih = fb->h - 56;
        fb_rect(fb, ix, iy, iw, ih, COL_PANEL);
        fb_border(fb, ix, iy, iw, ih, COL_ACCENT);
        int py = iy + 12;
        fb_text_px(fb, ix + 12, py, "INSPECTOR", COL_ACCENT, 16.0f); py += 22;
        char eb[256];
        elide_px(eb, sizeof(eb), fr->signature, iw - 28, 16.0f);
        fb_text_px(fb, ix + 12, py, eb, COL_TEXT, 16.0f); py += 22;
        { char tmp[256]; snprintf(tmp, sizeof(tmp), "%s:%u  src=%u rows", fr->file_sid, fr->line, fr->src_count);
          elide_px(eb, sizeof(eb), tmp, iw - 28, 12.0f); }
        fb_text_px(fb, ix + 12, py, eb, COL_DIM, 12.0f); py += 18;
        fb_text_px(fb, ix + 12, py, "port rows (? branch, R loop):", COL_DIM, 12.0f); py += 18;
        int shown = 0;
        for (uint32_t k = 0; k < fr->src_count && py < iy + ih - 90; k++) {
            uint32_t si = fr->src_start + k;
            if (si >= idx->source_count) break;
            if (shown < v->insp_scroll) { shown++; continue; }
            const SourceRow *sr = &idx->sources[si];
            char line[600];
            const char *g = sr->in_loop ? "R" : (sr->in_branch ? "?" : " ");
            snprintf(line, sizeof(line), "%s %u [%s] %s", g, sr->line, source_kind_name(sr->kind), sr->text);
            if (sr->grouped_count > 1) {
                char tmp[640];
                snprintf(tmp, sizeof(tmp), "%s [%u]", line, sr->grouped_count);
                snprintf(line, sizeof(line), "%s", tmp);
            }
            elide_px(eb, sizeof(eb), line, iw - 28, 12.0f);
            fb_text_px(fb, ix + 12, py, eb, COL_TEXT, 12.0f);
            py += 15; shown++;
        }
        if (fr->src_count > 0 && shown < (int)fr->src_count)
            fb_text_px(fb, ix + 12, py, "(PgUp/PgDn scroll)", COL_DIM, 12.0f);
    }

    /* Annotate-mode banner. */
    if (v->annotate_mode) {
        const char *m = "ANNOTATE: click adds a note";
        fb_text_px(fb, fb->w - insp_w - text_width_px(m, 12.0f) - 12, 84, m, COL_ACCENT, 12.0f);
    }

    /* Selection detail (bottom bar, above Pack button row). */
    {
        char detail[1024]; detail[0] = '\0';
        int have = 0;
        if (v->typing_note) {
            snprintf(detail, sizeof(detail), "note: %s_", v->note_buf);
            have = 1;
        } else if (v->searching) {
            snprintf(detail, sizeof(detail), "search: %s_", v->search_buf);
            have = 1;
        } else if (v->sel_node >= 0 && v->sel_node < v->nnodes) {
            VNode *n = &v->nodes[v->sel_node];
            if (n->is_struct) {
                const StructRow *sr = &idx->structs[n->idx];
                snprintf(detail, sizeof(detail), "struct:%s  %s  %uB  fields=%u", sr->name, sr->file_sid, sr->size_bytes, sr->field_count);
            } else {
                const FuncRow *fr = &idx->funcs[n->idx];
                snprintf(detail, sizeof(detail), "%s  %s", fr->signature, fr->file_sid);
            }
            have = 1;
        } else if (v->sel_edge >= 0 && (uint32_t)v->sel_edge < idx->edge_count) {
            const EdgeRow *ed = &idx->edges[v->sel_edge];
            snprintf(detail, sizeof(detail), "%s  %s  line %u  %s", ed->sid, edge_kind_name(ed->kind), ed->line, ed->target_name);
            have = 1;
        }
        if (have) {
            char dbuf[1024];
            elide_px(dbuf, sizeof(dbuf), detail, fb->w - insp_w - 200, 16.0f);
            int dw = text_width_px(dbuf, 16.0f) + 20;
            if (dw > fb->w - insp_w - 190) dw = fb->w - insp_w - 190;
            fb_rect(fb, 8, fb->h - 44, dw, 36, COL_PANEL);
            fb_border(fb, 8, fb->h - 44, dw, 36, COL_DIM);
            fb_text_px(fb, 16, fb->h - 34, dbuf, v->typing_note || v->searching ? COL_ACCENT : COL_TEXT, 16.0f);
        }
    }

    /* Prompt preview (hidden in L1 overview). */
    if (v->show_prompt && v->prompt_len > 0 && v->mode != 0) {
        int pw = 560, ph = 330;
        int px0 = fb->w - insp_w - pw - 10;
        fb_rect(fb, px0, 64, pw, ph, COL_PANEL);
        fb_border(fb, px0, 64, pw, ph, COL_ACCENT);
        fb_text_px(fb, px0 + 8, 72, "PROMPT (Ctrl+C copies)", COL_ACCENT, 16.0f);
        int py = 102;
        const char *p = v->prompt_buf;
        int lines = 0;
        while (*p && lines < 20 && py < 380) {
            const char *e = strchr(p, '\n');
            int len = e ? (int)(e - p) : (int)strlen(p);
            char line[256];
            if (len > 200) len = 200;
            memcpy(line, p, len); line[len] = '\0';
            for (int i2 = 0; line[i2]; i2++) if ((unsigned char)line[i2] >= 128) line[i2] = '?';
            char ebuf[256];
            elide_px(ebuf, sizeof(ebuf), line, pw - 20, 16.0f);
            fb_text_px(fb, px0 + 8, py, ebuf, COL_TEXT, 16.0f);
            py += 19; lines++;
            p = e ? e + 1 : p + strlen(p);
        }
    }

    /* Pack & Copy button. */
    {
        const char *bl = "Pack & Copy";
        int bw2 = text_width_px(bl, 16.0f) + 28;
        fb_rect(fb, fb->w - insp_w - bw2 - 10, fb->h - 44, bw2, 36, COL_STRUCT);
        fb_border(fb, fb->w - bw2 - 10, fb->h - 44, bw2, 36, COL_TEXT);
        fb_text_px(fb, fb->w - insp_w - bw2 - 10 + 14, fb->h - 34, bl, COL_TEXT, 16.0f);
    }
}

static int pack_button_hit(int mx, int my, int fbw, int fbh) {
    int bw2 = text_width_px("Pack & Copy", 16.0f) + 28;
    return mx >= fbw - bw2 - 10 && mx <= fbw - 10 && my >= fbh - 44 && my <= fbh - 8;
}

static int hit_node(Viewer *v, int sx, int sy) {
    for (int i = v->nnodes - 1; i >= 0; i--) {
        VNode *n = &v->nodes[i];
        int x0, y0, x1, y1;
        node_rect(v, n, &x0, &y0, &x1, &y1);
        if (sx >= x0 && sx <= x1 && sy >= y0 && sy <= y1)
            return i;
    }
    return -1;
}

static int hit_edge(Viewer *v, int sx, int sy) {
    /* Search ONLY the currently drawn (visible) edges. Anything not in
       the visible list is not clickable — invisible connections cannot
       be grabbed. */
    refresh_visible_edges(v, v->win_w > 0 ? v->win_w : 1280, v->win_h > 0 ? v->win_h : 800);
    int best = -1; double bestd = 1e18;
    for (int vi = 0; vi < v->nvis_edges; vi++) {
        uint32_t e = v->vis_edges[vi];
        const EdgeRow *ed = &v->idx.edges[e];
        int fn, tn;
        if (!edge_endpoints(v, ed, &fn, &tn)) continue;
        int aw, ah, bw2, bh2;
        node_size(v, &v->nodes[fn], &aw, &ah);
        node_size(v, &v->nodes[tn], &bw2, &bh2);
        aw = (int)(aw * v->zoom); ah = (int)(ah * v->zoom);
        bw2 = (int)(bw2 * v->zoom); bh2 = (int)(bh2 * v->zoom);
        int x0, y0, x1, y1;
        world_to_screen(v, v->nodes[fn].x, v->nodes[fn].y, &x0, &y0);
        world_to_screen(v, v->nodes[tn].x, v->nodes[tn].y, &x1, &y1);
        int cx0, cy0, cx1, cy1;
        if (!clip_segment(x0, y0, x1, y1, aw, ah, bw2, bh2, &cx0, &cy0, &cx1, &cy1)) continue;
        double dx = cx1 - cx0, dy = cy1 - cy0;
        double L2 = dx * dx + dy * dy;
        double t = L2 > 0 ? ((sx - cx0) * dx + (sy - cy0) * dy) / L2 : 0;
        if (t < 0) t = 0; if (t > 1) t = 1;
        double px = cx0 + t * dx - sx, py = cy0 + t * dy - sy;
        double d = sqrt(px * px + py * py);
        if (d < bestd) { bestd = d; best = (int)e; }
    }
    return bestd < 8.0 ? best : -1;
}

static void add_annotation(Viewer *v, int node_i, int edge_i) {
    if (v->nannots >= 256) return;
    Annotation *a = &v->annots[v->nannots++];
    memset(a, 0, sizeof(*a));
    a->fn_idx = INDEX_INVALID_IDX; a->struct_idx = INDEX_INVALID_IDX;
    a->field_idx = INDEX_INVALID_IDX; a->edge_idx = -1; a->level = 1;
    if (edge_i >= 0) a->edge_idx = edge_i;
    if (node_i >= 0 && node_i < v->nnodes) {
        VNode *n = &v->nodes[node_i];
        if (n->is_struct) a->struct_idx = n->idx;
        else a->fn_idx = n->idx;
    }
    a->note[0] = '\0';
    rebuild_prompt(v);
}

/* ------------------------------------------------------------------ */
/* Input handlers (factored out of the SDL loop so --test can drive    */
/* them without a window).                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    int mx, my;
    int mdown;
    int panning;
    int pan_sx, pan_sy;
    float pan0x, pan0y;
    int click_sx, click_sy;
    int down_on_node;
    int quit;
    int pack_requested;
} InputState;

static void input_key(InputState *in, Viewer *v, int sym, int ctrl) {
    /* Typing contexts first. */
    if (v->typing_note) {
        if (sym == SDLK_ESCAPE) { v->typing_note = 0; if (v->nannots > 0) v->nannots--; rebuild_prompt(v); }
        else if (sym == SDLK_RETURN) {
            if (v->nannots > 0) {
                Annotation *a = &v->annots[v->nannots - 1];
                strncpy(a->note, v->note_buf, sizeof(a->note) - 1);
                a->note[sizeof(a->note) - 1] = '\0';
            }
            v->note_buf[0] = '\0'; v->typing_note = 0; rebuild_prompt(v);
        } else if (sym == SDLK_BACKSPACE) {
            size_t L = strlen(v->note_buf);
            if (L) v->note_buf[L - 1] = '\0';
        }
        return;
    }
    if (v->searching) {
        if (sym == SDLK_ESCAPE) { v->searching = 0; v->search_buf[0] = '\0'; }
        else if (sym == SDLK_RETURN) {
            /* Jump to first match (substring, case-sensitive). */
            v->searching = 0;
            if (v->search_buf[0]) {
                for (int i = 0; i < v->nnodes; i++) {
                    const char *nm = v->nodes[i].is_struct ? v->idx.structs[v->nodes[i].idx].name
                                                            : v->idx.funcs[v->nodes[i].idx].name;
                    if (strstr(nm, v->search_buf)) { select_node(v, i); center_on(v, i, v->win_w, v->win_h); break; }
                }
            }
        } else if (sym == SDLK_BACKSPACE) {
            size_t L = strlen(v->search_buf);
            if (L) v->search_buf[L - 1] = '\0';
        }
        return;
    }
    if (sym == SDLK_ESCAPE) {
        if (v->focus_node >= 0 || v->sel_node >= 0 || v->sel_edge >= 0) {
            v->focus_node = -1; v->sel_node = -1; v->sel_edge = -1; v->insp_edge = -1;
            v->inspector_open = 0; v->mode = 1;
        } else in->quit = 1;
    } else if (sym == SDLK_1) { v->mode = 0; fit_view(v, v->win_w, v->win_h); camera_snap(v); }
    else if (sym == SDLK_2) { v->mode = 1; if (v->focus_node >= 0) frame_focus(v, v->win_w, v->win_h); }
    else if (sym == SDLK_3) { v->mode = 2; v->inspector_open = v->focus_node >= 0; }
    else if (ctrl && sym == SDLK_c) {
        rebuild_prompt(v);
        in->pack_requested = 1;
        v->show_prompt = 1;
    } else if (sym == SDLK_f) {
        fit_view(v, v->win_w, v->win_h);
    } else if (sym == SDLK_EQUALS || sym == SDLK_KP_PLUS) {
        camera_zoom_at(v, v->win_w * 0.5f, v->win_h * 0.5f, 1.25f);
    } else if (sym == SDLK_MINUS || sym == SDLK_KP_MINUS) {
        camera_zoom_at(v, v->win_w * 0.5f, v->win_h * 0.5f, 0.8f);
    } else if (sym == SDLK_TAB || sym == SDLK_RIGHT || sym == SDLK_DOWN) {
        cycle_selection(v, +1);
    } else if (sym == SDLK_LEFT || sym == SDLK_UP) {
        cycle_selection(v, -1);
    } else if (sym == SDLK_BACKSPACE) {
        if (v->nannots > 0) { v->nannots--; rebuild_prompt(v); }
    } else if (ctrl && sym == SDLK_a) {
        v->annotate_mode = !v->annotate_mode;
    } else if (sym == SDLK_a) {
        /* 'a' alone toggles annotate mode too (when not typing). */
        v->annotate_mode = !v->annotate_mode;
    } else if (sym == SDLK_n) {
        if (v->sel_node >= 0) begin_annotate(v, v->sel_node, -1);
        else if (v->sel_edge >= 0) begin_annotate(v, -1, v->sel_edge);
        else { v->annotate_mode = 1; }
    } else if (sym == SDLK_p) {
        toggle_pin(v, v->sel_node);
    } else if (sym == SDLK_e) {
        v->show_all_edges = !v->show_all_edges;
    } else if (sym == SDLK_PAGEDOWN) {
        v->insp_scroll += 10;
    } else if (sym == SDLK_PAGEUP) {
        if (v->insp_scroll >= 10) v->insp_scroll -= 10; else v->insp_scroll = 0;
    } else if (sym == SDLK_SLASH) {
        v->searching = 1; v->search_buf[0] = '\0';
    } else if (sym == SDLK_BACKSPACE) {
        if (v->nannots > 0) { v->nannots--; rebuild_prompt(v); }
    }
}

static void input_text(InputState *in, Viewer *v, const char *txt) {
    (void)in;
    if (v->typing_note) {
        size_t L = strlen(v->note_buf);
        strncat(v->note_buf, txt, sizeof(v->note_buf) - L - 1);
    } else if (v->searching) {
        size_t L = strlen(v->search_buf);
        strncat(v->search_buf, txt, sizeof(v->search_buf) - L - 1);
    }
}

static int pack_button_hit(int mx, int my, int fbw, int fbh);

static void input_mouse_down(InputState *in, Viewer *v, int sx, int sy, int fbw, int fbh) {
    in->mx = sx; in->my = sy; in->mdown = 1;
    in->click_sx = sx; in->click_sy = sy;
    in->down_on_node = -1;
    if (pack_button_hit(sx, sy, fbw, fbh)) {
        rebuild_prompt(v);
        in->pack_requested = 1;
        v->show_prompt = 1;
        in->down_on_node = -2; /* pack-click sentinel: never deselects */
        return;
    }
    if (v->mode == 0) {
        /* L1 box click: dive into that cluster in L2. */
        int persisted = v->idx.cluster_count > 0;
        int nc = v->nclusters > 0 ? v->nclusters : 1;
        int cols = (int)sqrt((double)nc) + 1;
        int bw2 = (fbw - 40) / cols, bh2 = 150;
        for (int ci = 0; ci < nc; ci++) {
            int bx = 20 + (ci % cols) * (bw2 + 12);
            int by = 76 + (ci / cols) * (bh2 + 16);
            if (sx >= bx && sx < bx + bw2 && sy >= by && sy < by + bh2) {
                uint32_t want = (uint32_t)v->cluster_file[ci];
                for (int i = 0; i < v->nnodes; i++) {
                    if (!v->nodes[i].is_struct) continue;
                    uint32_t ncl = persisted ? node_cluster(v, i) : v->file_of_node[i];
                    if (ncl == want) { select_node(v, i); break; }
                }
                v->mode = 1;
                frame_focus(v, fbw, fbh);
                in->down_on_node = -1;
                return;
            }
        }
        in->down_on_node = -1;
        return;
    }
    int hn = hit_node(v, sx, sy);
    if (hn >= 0) {
        in->down_on_node = hn;
        /* Positions are algorithmic (layout/clustering) — nodes are
           never dragged. Click inspects; annotation happens on release
           in annotate mode using the down-point node. */
        select_node(v, hn);
    } else {
        int he = v->show_all_edges || v->sel_node >= 0 ? hit_edge(v, sx, sy) : hit_edge(v, sx, sy);
        if (he >= 0) {
            v->sel_edge = he; v->sel_node = -1; v->insp_edge = he;
            if (v->annotate_mode && !v->typing_note) begin_annotate(v, -1, he);
        } else {
            /* empty space: click (no travel) deselects on release;
               drag pans. Record now, decide in mouse_up. */
            in->panning = 1; in->pan_sx = sx; in->pan_sy = sy;
            in->pan0x = v->tgt_pan_x; in->pan0y = v->tgt_pan_y;
        }
    }
}

static void input_mouse_motion(InputState *in, Viewer *v, int sx, int sy) {
    in->mx = sx; in->my = sy;
    /* No node dragging: any left-drag pans the canvas. */
    if (in->mdown) {
        if (!in->panning) {
            in->panning = 1; in->pan_sx = in->click_sx; in->pan_sy = in->click_sy;
            in->pan0x = v->tgt_pan_x; in->pan0y = v->tgt_pan_y;
        }
        v->tgt_pan_x = in->pan0x + (sx - in->pan_sx);
        v->tgt_pan_y = in->pan0y + (sy - in->pan_sy);
        /* no direct current writes: easing in camera_tick follows fast
           enough that drags feel attached without fighting zoom. */
    }
}

static void input_mouse_up(InputState *in, Viewer *v, int sx, int sy) {
    (void)sx; (void)sy;
    int travelled = abs(in->mx - in->click_sx) + abs(in->my - in->click_sy);
    int was_pan_click = in->panning && in->down_on_node == -1;
    in->mdown = 0; in->panning = 0;
    if (v->annotate_mode && travelled <= 6 && !v->typing_note && in->down_on_node >= 0)
        begin_annotate(v, in->down_on_node, -1);
    else if (was_pan_click && travelled <= 6 && !v->typing_note && !v->searching) {
        /* Click on empty space: deselect everything (focus/selection/
           inspector cleared). Dragging from empty space only pans. */
        v->sel_node = -1; v->sel_edge = -1; v->insp_edge = -1;
        v->focus_node = -1; v->inspector_open = 0;
        if (v->mode == 2) v->mode = 1;
        v->vis_state_hash = 0;
    }
    in->down_on_node = -1;
}

/* Wheel with float precision: exp zoom toward cursor. Sets TARGETS;
   the render loop eases current->target each frame (smooth zoom). */
static void input_wheel(InputState *in, Viewer *v, float precise, int mx, int my) {
    float wheel = precise;
    if (wheel == 0) wheel = 1.0f;
    in->mx = mx; in->my = my;
    camera_zoom_at(v, (float)mx, (float)my, expf(wheel * 0.18f));
}

/* Ease current camera toward targets (called once per frame).
   Zoom and pan ease coupled through the anchor point: the world point
   under the anchor screen point stays fixed at every intermediate
   step (no cursor drift while settling). Dragging pans set targets
   directly and are followed exactly (see input_mouse_motion). */
static void camera_tick(Viewer *v, float dt) {
    const float K = 14.0f; /* smoothing rate (1/s) */
    float a = 1.0f - expf(-K * dt);
    if (v->cam_anchor) {
        /* Coupled homothety about the anchor: pan is derived from the
           anchor world point every frame, so the point under the
           cursor never drifts while zoom settles. */
        float wx = (v->cam_ax - v->pan_x) / v->zoom;
        float wy = (v->cam_ay - v->pan_y) / v->zoom;
        float lz = logf(v->zoom > 0 ? v->zoom : 0.001f);
        float ltz = logf(v->tgt_zoom > 0 ? v->tgt_zoom : 0.001f);
        v->zoom = expf(lz + (ltz - lz) * a);
        v->pan_x = v->cam_ax - wx * v->zoom;
        v->pan_y = v->cam_ay - wy * v->zoom;
        if (fabsf(logf(v->zoom) - ltz) < 1e-4f) v->cam_anchor = 0;
    } else {
        float lz = logf(v->zoom > 0 ? v->zoom : 0.001f);
        float ltz = logf(v->tgt_zoom > 0 ? v->tgt_zoom : 0.001f);
        v->zoom = expf(lz + (ltz - lz) * a);
        v->pan_x += (v->tgt_pan_x - v->pan_x) * a;
        v->pan_y += (v->tgt_pan_y - v->pan_y) * a;
    }
    if (v->zoom < 0.30f) v->zoom_level = 1;
    else if (v->zoom < 1.2f) v->zoom_level = 2;
    else v->zoom_level = 3;
}


/* ------------------------------------------------------------------ */
/* Headless self-test (--test): drives the factored input handlers     */
/* through scripted scenarios, renders frames to PPM, and asserts.    */
/* Exit code 0 = all pass. Screenshots land next to the script prefix. */
/* ------------------------------------------------------------------ */

typedef struct { int fails; const char *prefix; } TestCtx;
static void tcheck(TestCtx *tc, int cond, const char *what) {
    if (cond) printf("  ok: %s\n", what);
    else { printf("  FAIL: %s\n", what); tc->fails++; }
}
static int shot(TestCtx *tc, Viewer *v, const char *name) {
    char path[1024];
    snprintf(path, sizeof(path), "%s_%s.ppm", tc->prefix, name);
    FB fb; memset(&fb, 0, sizeof(fb));
    fb.w = v->win_w > 0 ? v->win_w : 1280; fb.h = v->win_h > 0 ? v->win_h : 800;
    fb.px = calloc((size_t)fb.w * fb.h, sizeof(uint32_t));
    if (!fb.px) return 0;
    draw_viewer(v, &fb);
    int ok = fb_write_ppm(&fb, path);
    free(fb.px);
    return ok;
}
/* Count pairwise screen-rect overlaps among placed nodes (at current zoom). */
static int count_overlaps(Viewer *v) {
    int bad = 0;
    for (int i = 0; i < v->nnodes; i++) {
        int ax0, ay0, ax1, ay1; node_rect(v, &v->nodes[i], &ax0, &ay0, &ax1, &ay1);
        for (int j = i + 1; j < v->nnodes; j++) {
            int bx0, by0, bx1, by1; node_rect(v, &v->nodes[j], &bx0, &by0, &bx1, &by1);
            if (rects_overlap(ax0, ay0, ax1, ay1, bx0, by0, bx1, by1, 2)) bad++;
        }
    }
    return bad;
}
/* Screen center of node i (for scripted clicks). */
static void node_screen(Viewer *v, int i, int *sx, int *sy) {
    world_to_screen(v, v->nodes[i].x, v->nodes[i].y, sx, sy);
}

static int viewer_test(Viewer *v, const char *prefix) {
    TestCtx tc = { 0, prefix };
    InputState in; memset(&in, 0, sizeof(in));
    printf("viewer --test (prefix %s)\n", prefix);

    /* Simulated resize to a small window: screenshots and framing
       must follow win_w/win_h, not fixed 1280x800. */
    v->win_w = 900; v->win_h = 600;
    frame_focus(v, v->win_w, v->win_h);
    camera_snap(v);
    tcheck(&tc, shot(&tc, v, "00_startup"), "startup screenshot (900x600)");

    /* T1: startup = focus-first (hub focused, L2, framed). */
    printf("  mode=%d zoom=%.2f focus=%d overlaps=%d win=%dx%d\n", v->mode, v->zoom, v->focus_node, count_overlaps(v), v->win_w, v->win_h);
    tcheck(&tc, v->focus_node >= 0 && v->mode == 1, "startup framed at live window size");
    { refresh_visible_edges(v,1280,800); printf("  vis_edges=%d/%u\n", v->nvis_edges, v->idx.edge_count); }
    tcheck(&tc, v->focus_node >= 0, "startup focuses hub node");
    tcheck(&tc, v->mode == 1, "startup mode is L2 graph");
    tcheck(&tc, count_overlaps(v) == 0, "no overlapping rects at startup");

    /* T2: click inspects (no annotation); N annotates. */
    int snode = -1;
    for (int i = 0; i < v->nnodes; i++) if (v->nodes[i].is_struct) { snode = i; break; }
    int sx, sy; node_screen(v, snode, &sx, &sy);
    input_mouse_down(&in, v, sx, sy, 1280, 800);
    input_mouse_up(&in, v, sx, sy);
    tcheck(&tc, v->sel_node == snode, "click selects/inspects node");
    tcheck(&tc, v->nannots == 0, "click does NOT annotate (inspect-first)");
    input_key(&in, v, SDLK_n, 0);
    tcheck(&tc, v->typing_note == 1, "N opens note box");
    input_text(&in, v, "check ownership");
    tcheck(&tc, shot(&tc, v, "01_notebox"), "notebox screenshot");
    input_key(&in, v, SDLK_RETURN, 0);
    tcheck(&tc, v->typing_note == 0 && v->nannots == 1, "Enter commits annotation");
    tcheck(&tc, v->prompt_len > 0, "prompt rebuilt");

    /* T3: drag pans only — node positions never change (algorithmic). */
    int na = v->nannots;
    float nx0 = v->nodes[snode].x, ny0 = v->nodes[snode].y;
    node_screen(v, snode, &sx, &sy);
    input_mouse_down(&in, v, sx, sy, 1280, 800);
    input_mouse_motion(&in, v, sx + 60, sy + 30);
    input_mouse_up(&in, v, sx + 60, sy + 30);
    tcheck(&tc, v->nannots == na, "drag does not annotate");
    tcheck(&tc, v->nodes[snode].x == nx0 && v->nodes[snode].y == ny0,
           "drag does NOT move node (algorithmic positions)");

    /* T4: annotate mode (Ctrl+A / a): click annotates. */
    na = v->nannots;
    input_key(&in, v, SDLK_a, 0);
    tcheck(&tc, v->annotate_mode == 1, "a toggles annotate mode");
    node_screen(v, snode, &sx, &sy);
    input_mouse_down(&in, v, sx, sy, 1280, 800);
    input_mouse_up(&in, v, sx, sy);
    tcheck(&tc, v->nannots == na + 1 && v->typing_note == 1, "annotate-mode click annotates");
    input_key(&in, v, SDLK_ESCAPE, 0); /* cancel typing (drops draft) */
    input_key(&in, v, SDLK_a, 0);
    tcheck(&tc, v->annotate_mode == 0, "a toggles annotate mode off");

    /* T5: semantic zoom modes. */
    input_key(&in, v, SDLK_1, 0);
    tcheck(&tc, v->mode == 0, "key 1 = L1 subsystems");
    tcheck(&tc, shot(&tc, v, "02_L1"), "L1 screenshot (hulls+bundles)");
    input_key(&in, v, SDLK_2, 0);
    tcheck(&tc, v->mode == 1, "key 2 = L2 graph");
    /* find a func node, select it -> L3 inspector */
    int fnode = -1;
    for (int i = 0; i < v->nnodes; i++) if (!v->nodes[i].is_struct) { fnode = i; break; }
    select_node(v, fnode);
    tcheck(&tc, v->mode == 2 && v->inspector_open == 1, "func select opens L3 inspector");
    tcheck(&tc, shot(&tc, v, "03_L3"), "L3 inspector screenshot");

    /* T6: search (/ + text + Enter jumps). */
    input_key(&in, v, SDLK_SLASH, 0);
    tcheck(&tc, v->searching == 1, "/ opens search");
    input_text(&in, v, "Builder");
    input_key(&in, v, SDLK_RETURN, 0);
    tcheck(&tc, v->searching == 0 && v->sel_node >= 0, "search Enter jumps to match");

    /* T7: pin toggle + Tab cycle + F refit + e all-edges. */
    input_key(&in, v, SDLK_p, 0);
    tcheck(&tc, v->npins == 1, "p pins selection");
    int before = v->sel_node;
    input_key(&in, v, SDLK_TAB, 0);
    tcheck(&tc, v->sel_node != before, "Tab cycles");
    input_key(&in, v, SDLK_e, 0);
    tcheck(&tc, v->show_all_edges == 1, "e shows all edges");
    input_key(&in, v, SDLK_e, 0);
    input_key(&in, v, SDLK_f, 0);
    camera_snap(v);
    tcheck(&tc, shot(&tc, v, "04_refit"), "refit screenshot");

    /* T9: filtered-out edges are not clickable (mask off MUTATE).
       Ghost edges (no focus) ARE drawn and clickable by design. */
    {
        uint32_t saved_mask = v->edge_filter_mask;
        v->edge_filter_mask &= ~(1u << EDGE_MUTATE);
        v->vis_state_hash = 0;
        refresh_visible_edges(v, 1280, 800);
        int tested = 0, bad = 0;
        for (uint32_t e = 0; e < v->idx.edge_count && tested < 40; e++) {
            const EdgeRow *ed = &v->idx.edges[e];
            if (ed->kind != EDGE_MUTATE) continue;
            if (edge_highlight(v, ed, e)) continue;
            int vis = 0;
            for (int vi = 0; vi < v->nvis_edges; vi++) if (v->vis_edges[vi] == e) { vis = 1; break; }
            if (vis) continue;
            int fn, tn;
            if (!edge_endpoints(v, ed, &fn, &tn)) continue;
            int x0, y0, x1, y1;
            world_to_screen(v, v->nodes[fn].x, v->nodes[fn].y, &x0, &y0);
            world_to_screen(v, v->nodes[tn].x, v->nodes[tn].y, &x1, &y1);
            int mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
            if (mx < 0 || my < 0 || mx >= 1280 || my >= 800) continue;
            if (hit_node(v, mx, my) >= 0) continue;
            int he = hit_edge(v, mx, my);
            tested++;
            if (he == (int)e) bad++;
        }
        printf("  invisible-edge probes: %d tested, %d wrongly hit\n", tested, bad);
        tcheck(&tc, bad == 0, "filtered-out edges are not clickable");
        tcheck(&tc, tested > 0, "filtered-edge probes actually ran");
        /* ghost context edges present after mask restore */
        v->edge_filter_mask = saved_mask; v->vis_state_hash = 0;
        refresh_visible_edges(v, 1280, 800);
        tcheck(&tc, v->nvis_edges > 0, "ghost context edges drawn with focus set");
    }

    /* T10: Louvain clusters present (v2) when index provides them. */
    printf("  clusters: %u (v2 persisted=%d)\n", v->idx.cluster_count, v->idx.cluster_count > 0);
    if (v->idx.cluster_count > 0) {
        int styled = 0;
        for (int i = 0; i < v->nnodes; i++)
            if (v->nodes[i].is_struct && node_cluster(v, i) != INDEX_INVALID_IDX) styled++;
        tcheck(&tc, styled > 0, "struct nodes carry Louvain clusters");
    }

    /* T11: L1 box click dives into L2 focused on that cluster. */
    {
        input_key(&in, v, SDLK_1, 0);
        int nc = v->nclusters > 0 ? v->nclusters : 1;
        int cols = (int)sqrt((double)nc) + 1;
        int bw2 = (1280 - 40) / cols;
        int cx = 20 + bw2 / 2, cy = 76 + 75;
        int before_mode = v->mode;
        input_mouse_down(&in, v, cx, cy, 1280, 800);
        input_mouse_up(&in, v, cx, cy);
        tcheck(&tc, before_mode == 0 && v->mode == 1, "L1 box click dives to L2");
        tcheck(&tc, shot(&tc, v, "06_dive"), "dive screenshot");
    }

    /* T12: smooth zoom — wheel sets targets; tick eases current->target. */
    {
        int cxp = 640, cyp = 400;
        in.mx = cxp; in.my = cyp;
        float z0 = v->tgt_zoom;
        input_wheel(&in, v, 1.0f, cxp, cyp);
        tcheck(&tc, v->tgt_zoom > z0, "wheel raises zoom target");
        float zc0 = v->zoom;
        for (int f = 0; f < 60; f++) camera_tick(v, 1.0f/60.0f);
        tcheck(&tc, fabsf(v->zoom - v->tgt_zoom) < 0.02 * v->tgt_zoom,
               "camera eases to target (smooth zoom)");
        float zc1 = v->zoom;
        tcheck(&tc, zc1 > zc0, "zoom actually increased after ticking");
        /* Cursor anchor: the same world point must remain under the
           cursor after zooming in AND easing to the target — checked
           at every intermediate frame, not just the end. (This is the
           check the zoom-drift bug failed: pan and zoom eased
           independently toward a target computed from stale state.) */
        {
            float wx0 = (in.mx - v->pan_x) / v->zoom;
            float wy0 = (in.my - v->pan_y) / v->zoom;
            input_wheel(&in, v, 1.0f, cxp, cyp);
            float maxdrift = 0.0f;
            for (int f = 0; f < 60; f++) {
                camera_tick(v, 1.0f/60.0f);
                int sx2, sy2; world_to_screen(v, wx0, wy0, &sx2, &sy2);
                float drift = sqrtf((float)(sx2 - in.mx) * (sx2 - in.mx) +
                                    (float)(sy2 - in.my) * (sy2 - in.my));
                if (drift > maxdrift) maxdrift = drift;
            }
            printf("  anchor max drift during zoom+ease: %.2f px\n", maxdrift);
            tcheck(&tc, maxdrift < 2.0f, "zoom stays anchored at cursor during easing");
        }
        input_wheel(&in, v, -1.0f, cxp, cyp);
        for (int f = 0; f < 60; f++) camera_tick(v, 1.0f/60.0f);
    }
    /* T13: font atlas loaded (not legacy) when a TTF exists. */
    tcheck(&tc, g_font.ready == 1, "font atlas initialized");
    printf("  font: %s adv17=%.1f\n", g_font.legacy ? "legacy-5x7" : "ttf-atlas",
           g_font.legacy ? 0.0 : g_font.advance[2]);

    /* T14: empty-space click deselects; empty drag pans without deselecting. */
    {
        select_node(v, snode); v->mode = 1;
        int ex = -1, ey = -1;
        for (int yy = 700; yy > 80 && ex < 0; yy -= 17)
            for (int xx = 60; xx < 1220; xx += 17)
                if (hit_node(v, xx, yy) < 0 && hit_edge(v, xx, yy) < 0) { ex = xx; ey = yy; break; }
        tcheck(&tc, ex >= 0, "found an empty point for deselect probe");
        if (ex >= 0) {
            input_mouse_down(&in, v, ex, ey, 1280, 800);
            input_mouse_up(&in, v, ex, ey);
            tcheck(&tc, v->sel_node < 0 && v->focus_node < 0 && v->sel_edge < 0 &&
                        v->insp_edge < 0 && !v->inspector_open,
                   "empty-space click deselects");
            select_node(v, snode);
            input_mouse_down(&in, v, ex, ey, 1280, 800);
            input_mouse_motion(&in, v, ex + 50, ey + 20);
            input_mouse_up(&in, v, ex + 50, ey + 20);
            tcheck(&tc, v->sel_node == snode, "empty drag pans without deselecting");
        }
    }

    /* T15: text budgets — every elide_px result fits its budget at its px. */
    {
        static const char *samples[] = {
            "Builder", "arcane_long_function_name_that_goes_on_and_on",
            "struct:ClusterRow  file:include/schema.h  400B  fields=6",
            "R 529 [LOOP] for (uint32_t e = 0; e < idx->edge_count; e++) { [4]",
            "", "x"
        };
        static const float pxs[] = { 12.0f, 13.0f, 16.0f };
        static const int budgets[] = { 60, 120, 300, 700 };
        int bad = 0;
        for (unsigned si = 0; si < sizeof(samples)/sizeof(samples[0]); si++)
            for (unsigned pi = 0; pi < 3; pi++)
                for (unsigned bi = 0; bi < 4; bi++) {
                    char out[1024];
                    elide_px(out, sizeof(out), samples[si], budgets[bi], pxs[pi]);
                    if (text_width_px(out, pxs[pi]) > budgets[bi]) bad++;
                }
        tcheck(&tc, bad == 0, "elide_px output fits budget at same px");
    }

    /* T8: Ctrl+C packs; Backspace undoes; Esc layers. */
    in.pack_requested = 0;
    input_key(&in, v, SDLK_c, 1);
    tcheck(&tc, in.pack_requested == 1, "Ctrl+C packs");
    tcheck(&tc, shot(&tc, v, "05_prompt"), "prompt screenshot");
    input_key(&in, v, SDLK_BACKSPACE, 0);
    tcheck(&tc, v->nannots >= 0, "Backspace undo (no crash)");
    input_key(&in, v, SDLK_ESCAPE, 0);
    tcheck(&tc, v->focus_node < 0, "Esc clears focus first");
    input_key(&in, v, SDLK_ESCAPE, 0);
    tcheck(&tc, in.quit == 1, "Esc again quits");

    printf("viewer --test: %s (%d failures)\n", tc.fails ? "FAIL" : "PASS", tc.fails);
    return tc.fails ? 1 : 0;
}

int main(int argc, char **argv) {
    const char *path = "codebase_index.marshal";
    const char *screenshot = NULL;
    const char *test_prefix = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) screenshot = argv[++i];
        else if (!strcmp(argv[i], "--test")) test_prefix = (i + 1 < argc && argv[i+1][0] != '-') ? argv[++i] : "/tmp/managerc_viewertest";
        else if (argv[i][0] != '-') path = argv[i];
    }
    Viewer *v = calloc(1, sizeof(Viewer));
    if (!v) { fprintf(stderr, "out of memory\n"); return 1; }
    char err[256];
    if (!core_load_index(path, &v->idx, err, sizeof(err))) {
        fprintf(stderr, "viewer: %s\n", err[0] ? err : "load failed");
        free(v);
        return 1;
    }
    v->struct_node = malloc(sizeof(int) * (v->idx.struct_count ? v->idx.struct_count : 1));
    v->func_node = malloc(sizeof(int) * (v->idx.function_count ? v->idx.function_count : 1));
    v->sel_node = -1; v->sel_edge = -1; v->drag_node = -1;
    v->focus_node = -1; v->insp_edge = -1; v->mode = 1; v->zoom_level = 2;
    v->tgt_zoom = 1.0f; v->zoom = 1.0f;
    v->win_w = 1280; v->win_h = 800;
    v->edge_filter_mask = 0xFFFFFFFFu;
    layout_graph(v);
    /* Focus-first startup: focus first struct of the largest file cluster
       and frame its neighborhood at readable zoom (not whole-canvas fit). */
    {
        int best_ci = -1, best_n = -1;
        for (int ci = 0; ci < v->nclusters; ci++) {
            int cnt = 0;
            for (int i = 0; i < v->nnodes; i++) {
                if (!v->nodes[i].is_struct) continue;
                uint32_t nc = v->idx.cluster_count > 0 ? node_cluster(v, i) : v->file_of_node[i];
                if (nc == (uint32_t)v->cluster_file[ci]) cnt++;
            }
            if (cnt > best_n) { best_n = cnt; best_ci = ci; }
        }
        if (best_ci >= 0) {
            /* hub = struct in that cluster with most incident edges */
            int hub = -1, hubscore = -1;
            for (int i = 0; i < v->nnodes; i++) {
                if (!v->nodes[i].is_struct) continue;
                {
                    uint32_t nc = v->idx.cluster_count > 0 ? node_cluster(v, i) : v->file_of_node[i];
                    if (nc != (uint32_t)v->cluster_file[best_ci]) continue;
                }
                int score = 0;
                for (uint32_t e = 0; e < v->idx.edge_count; e++)
                    if (edge_incident(v, &v->idx.edges[e], i)) score++;
                if (score > hubscore) { hubscore = score; hub = i; }
            }
            if (hub >= 0) select_node(v, hub);
            frame_focus(v, v->win_w, v->win_h);
            v->mode = 1;
        }
    }
    rebuild_prompt(v);

    if (test_prefix) {
        int rc = viewer_test(v, test_prefix);
        return rc;
    }

    if (screenshot) {
        /* Headless one-frame dump: render to a software FB and write PPM.
           No window, no display needed. */
        FB fb2; memset(&fb2, 0, sizeof(fb2));
        fb2.w = 1280; fb2.h = 800;
        fb2.px = calloc((size_t)fb2.w * fb2.h, sizeof(uint32_t));
        if (!fb2.px) { fprintf(stderr, "viewer: out of memory\n"); return 1; }
        draw_viewer(v, &fb2);
        int ok = fb_write_ppm(&fb2, screenshot);
        free(fb2.px);
        if (!ok) { fprintf(stderr, "viewer: cannot write %s\n", screenshot); return 1; }
        printf("viewer: screenshot -> %s (%u structs, %u funcs, %d nodes)\n",
               screenshot, v->idx.struct_count, v->idx.function_count, v->nnodes);
        return 0;
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("ManagerC viewer — Phase 1 (L2 graph + prompt packer)",
                                       SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       1280, 800, SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    if (!win) { fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    FB fb; memset(&fb, 0, sizeof(fb));
    fb.ren = ren; fb.w = 1280; fb.h = 800;
    fb.px = calloc((size_t)fb.w * fb.h, sizeof(uint32_t));
    fb.tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, fb.w, fb.h);

    InputState in; memset(&in, 0, sizeof(in));
    int running = 1;
    Uint32 last_tick = SDL_GetTicks();

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_QUIT: running = 0; break;
            case SDL_WINDOWEVENT:
                if (ev.window.event == SDL_WINDOWEVENT_RESIZED) {
                    int nw = ev.window.data1, nh = ev.window.data2;
                    if (nw >= 480 && nh >= 360 && (nw != fb.w || nh != fb.h)) {
                        /* Keep the world point at the OLD window center
                           fixed at the NEW window center. Both current
                           and target pans shift by the same delta so an
                           in-flight ease stays coherent. */
                        float cxw = (fb.w * 0.5f - v->tgt_pan_x) / v->tgt_zoom;
                        float cyw = (fb.h * 0.5f - v->tgt_pan_y) / v->tgt_zoom;
                        float ccx = (fb.w * 0.5f - v->pan_x) / v->zoom;
                        float ccy = (fb.h * 0.5f - v->pan_y) / v->zoom;
                        free(fb.px);
                        fb.w = nw; fb.h = nh;
                        fb.px = calloc((size_t)fb.w * fb.h, sizeof(uint32_t));
                        if (!fb.px) { running = 0; break; }
                        if (fb.tex) SDL_DestroyTexture(fb.tex);
                        fb.tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, fb.w, fb.h);
                        if (!fb.tex) { running = 0; break; }
                        v->win_w = nw; v->win_h = nh;
                        v->tgt_pan_x = nw * 0.5f - cxw * v->tgt_zoom;
                        v->tgt_pan_y = nh * 0.5f - cyw * v->tgt_zoom;
                        v->pan_x = nw * 0.5f - ccx * v->zoom;
                        v->pan_y = nh * 0.5f - ccy * v->zoom;
                        v->vis_state_hash = 0;
                    }
                }
                break;
            case SDL_KEYDOWN: {
                input_key(&in, v, ev.key.keysym.sym,
                          (SDL_GetModState() & KMOD_CTRL) != 0);
                if (in.pack_requested) {
                    int okc = core_clipboard_copy(v->prompt_buf);
                    printf("viewer: Pack & Copy -> %s (%ld chars, ~%ld tokens)\n",
                           okc ? "clipboard" : "FAILED (no clipboard tool)", v->prompt_len,
                           core_estimate_tokens(v->prompt_buf));
                    in.pack_requested = 0;
                }
                break;
            }
            case SDL_TEXTINPUT:
                input_text(&in, v, ev.text.text);
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    input_mouse_down(&in, v, ev.button.x, ev.button.y, fb.w, fb.h);
                    if (in.pack_requested) {
                        int okc = core_clipboard_copy(v->prompt_buf);
                        printf("viewer: Pack & Copy -> %s (%ld chars)\n", okc ? "clipboard" : "FAILED", v->prompt_len);
                        in.pack_requested = 0;
                    }
                }
                break;
            case SDL_MOUSEBUTTONUP:
                if (ev.button.button == SDL_BUTTON_LEFT)
                    input_mouse_up(&in, v, ev.button.x, ev.button.y);
                break;
            case SDL_MOUSEMOTION:
                input_mouse_motion(&in, v, ev.motion.x, ev.motion.y);
                break;
            case SDL_MOUSEWHEEL: {
                int wmx, wmy; SDL_GetMouseState(&wmx, &wmy);
                float pw = ev.wheel.preciseY != 0 ? ev.wheel.preciseY : (float)ev.wheel.y;
                input_wheel(&in, v, pw, wmx, wmy);
                break;
            }
            }
        }
        if (in.quit) running = 0;
        {
            Uint32 now = SDL_GetTicks();
            float dt = (float)(now - last_tick) / 1000.0f;
            last_tick = now;
            if (dt > 0.1f) dt = 0.1f;
            camera_tick(v, dt);
        }

        draw_viewer(v, &fb);
        void *pixels = NULL; int pitch = 0;
        SDL_LockTexture(fb.tex, NULL, &pixels, &pitch);
        memcpy(pixels, fb.px, (size_t)fb.w * fb.h * sizeof(uint32_t));
        SDL_UnlockTexture(fb.tex);
        SDL_RenderCopy(ren, fb.tex, NULL, NULL);
        SDL_RenderPresent(ren);
        SDL_Delay(16);
    }

    SDL_DestroyTexture(fb.tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    free(fb.px);
    return 0;
}
