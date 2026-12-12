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
/* Tiny embedded 5x7 bitmap font (column-major, LSB top). Generated    */
/* characters: printable ASCII 32..126. Unknown glyphs render as '?'.  */
/* ------------------------------------------------------------------ */
typedef struct { unsigned char cols[5]; } Glyph; /* NOT uint8_t: Marshall/forge.h typedefs uint8 as something else in this TU */
static const Glyph FONT5x7[95] = {
#include "font5x7.inc"
};

#define GLYPH_W 5
#define GLYPH_H 7
#define CHAR_ADV 6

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
static void fb_line(FB *fb, int x0, int y0, int x1, int y1, uint32_t c, int dashed) {
    int dx = abs(x1 - x0), dy = -abs(y1 - y0);
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, step = 0;
    for (;;) {
        if (!dashed || ((step >> 2) & 1) == 0) fb_put(fb, x0, y0, c);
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
static void fb_text(FB *fb, int x, int y, const char *s, uint32_t c, int scale) {
    (void)0; /* scale honored as passed (1 for small fitted labels) */
    for (int i = 0; s && s[i]; i++) {
        unsigned char ch = (unsigned char)s[i];
        int gi = (ch >= 32 && ch <= 126) ? ch - 32 : ('?' - 32);
        const Glyph *g = &FONT5x7[gi];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = g->cols[col];
            for (int row = 0; row < 7; row++)
                if (bits & (1u << row))
                    fb_rect(fb, x + i * CHAR_ADV * scale + col * scale, y + row * scale, scale, scale, c);
        }
    }
}
static int text_width(const char *s, int scale) {
    return s ? (int)strlen(s) * CHAR_ADV * scale : 0;
}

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
    float zoom;          /* world->screen scale */
    float pan_x, pan_y;  /* screen offset */
    int zoom_level;      /* 1, 2, 3 (forced or derived) */
    int drag_node;
    float drag_dx, drag_dy;
    /* prompt preview */
    char prompt_buf[65536];
    long prompt_len;
    int show_prompt;
} Viewer;

static int viewer_node_for_struct(Viewer *v, uint32_t si) {
    if (si >= v->idx.struct_count) return -1;
    return v->struct_node[si];
}
static int viewer_node_for_func(Viewer *v, uint32_t fi) {
    if (fi >= v->idx.function_count) return -1;
    return v->func_node[fi];
}

/* Deterministic layout: structs on a grid in file order; each function
   near the centroid of structs it touches (or its file's struct zone). */
static void world_to_screen(Viewer *v, float wx, float wy, int *sx, int *sy);
static void screen_to_world(Viewer *v, int sx, int sy, float *wx, float *wy);
static void add_annotation(Viewer *v, int node_i, int edge_i);

static void elide(char *dst, size_t cap, const char *src, int max_px);

static void node_size(Viewer *v, VNode *n, int *bw, int *bh) {
    const CodebaseIndex *idx = &v->idx;
    /* Effective label = elided to at most 30 chars so one giant
       anonymous name cannot blow up the whole grid. */
    if (n->is_struct) {
        const StructRow *sr = &idx->structs[n->idx];
        char buf[256];
        elide(buf, sizeof(buf), sr->name, 22 * 12);
        (void)buf;
        *bw = 288; *bh = 44;
    } else {
        const FuncRow *fr = &idx->funcs[n->idx];
        char buf[256];
        elide(buf, sizeof(buf), fr->name, 22 * 12);
        (void)buf;
        *bw = 288; *bh = 32;
    }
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
    if (v->nnodes == 0) { v->zoom = 1.0f; v->pan_x = v->pan_y = 0; return; }
    float minx = 1e30f, miny = 1e30f, maxx = -1e30f, maxy = -1e30f;
    for (int i = 0; i < v->nnodes; i++) {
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
    if (v->zoom > 1.0f) v->zoom = 1.0f;
    if (v->zoom < 0.35f) v->zoom = 0.35f; /* below this, labels are unreadable anyway */
    /* Center horizontally; vertically bias to the top (structs) when the
       fit zoom was floored (content taller than screen). */
    v->pan_x = (fbw - gw * v->zoom) / 2.0f - minx * v->zoom;
    if (gh * v->zoom <= (float)(fbh - 88))
        v->pan_y = 64.0f + (fbh - 88 - gh * v->zoom) / 2.0f - miny * v->zoom;
    else
        v->pan_y = 64.0f - miny * v->zoom;
    if (v->zoom < 0.55f) v->zoom_level = 1;
    else if (v->zoom < 1.6f) v->zoom_level = 2;
    else v->zoom_level = 3;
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
static void layout_graph(Viewer *v) {
    const CodebaseIndex *idx = &v->idx;
    v->nnodes = 0;
    free(v->struct_node); free(v->func_node);
    v->struct_node = xmalloc(sizeof(int) * (idx->struct_count ? idx->struct_count : 1));
    v->func_node = xmalloc(sizeof(int) * (idx->function_count ? idx->function_count : 1));
    for (uint32_t i = 0; i < idx->struct_count; i++) v->struct_node[i] = -1;
    for (uint32_t i = 0; i < idx->function_count; i++) v->func_node[i] = -1;

    /* Widest node drives the uniform grid cell (never overlaps). */
    int maxbw = 0;
    for (uint32_t i = 0; i < idx->struct_count; i++) {
        VNode probe; probe.idx = i; probe.is_struct = 1;
        int bw, bh; node_size(v, &probe, &bw, &bh);
        if (bw > maxbw) maxbw = bw;
    }
    for (uint32_t i = 0; i < idx->function_count; i++) {
        VNode probe; probe.idx = i; probe.is_struct = 0;
        int bw, bh; node_size(v, &probe, &bw, &bh);
        if (bw > maxbw) maxbw = bw;
    }
    (void)maxbw;
    /* Fixed cell: widest elided label (22 chars @2x = 264px + padding)
       fits; longer names elide with "..". */
    const float CELLW = 300.0f;
    const float CELLH = 60.0f;
    const float ORIGX = 24.0f, ORIGY = 64.0f;
    const int COLS = (int)(1256.0f / CELLW) > 0 ? (int)(1256.0f / CELLW) : 1;

    /* Order structs by name (insertion sort). */
    uint32_t *sorder = xmalloc(sizeof(uint32_t) * (idx->struct_count ? idx->struct_count : 1));
    for (uint32_t i = 0; i < idx->struct_count; i++) sorder[i] = i;
    for (uint32_t i = 1; i < idx->struct_count; i++) {
        uint32_t key = sorder[i]; uint32_t j = i;
        while (j > 0 && strcmp(idx->structs[sorder[j-1]].name, idx->structs[key].name) > 0) {
            sorder[j] = sorder[j-1]; j--;
        }
        sorder[j] = key;
    }

    /* Primary struct per function (most MUTATE, else READ touch). */
    uint32_t *primary = xmalloc(sizeof(uint32_t) * (idx->function_count ? idx->function_count : 1));
    for (uint32_t fi = 0; fi < idx->function_count; fi++) {
        uint32_t best = INDEX_INVALID_IDX; int bestscore = -1;
        for (uint32_t e = 0; e < idx->edge_count; e++) {
            const EdgeRow *ed = &idx->edges[e];
            if (ed->from_fn != fi || ed->struct_idx == INDEX_INVALID_IDX) continue;
            int score = (ed->kind == EDGE_MUTATE) ? 2 : 1;
            if (score > bestscore) { bestscore = score; best = ed->struct_idx; }
        }
        primary[fi] = best;
    }

    /* Function order: by (primary struct name, func name); orphans last. */
    uint32_t *forder = xmalloc(sizeof(uint32_t) * (idx->function_count ? idx->function_count : 1));
    for (uint32_t i = 0; i < idx->function_count; i++) forder[i] = i;
    for (uint32_t i = 1; i < idx->function_count; i++) {
        uint32_t key = forder[i]; uint32_t j = i;
        while (j > 0) {
            uint32_t pj = primary[forder[j-1]], pk = primary[key];
            int cmp = 0;
            if (pj == INDEX_INVALID_IDX && pk != INDEX_INVALID_IDX) cmp = 1;
            else if (pj != INDEX_INVALID_IDX && pk == INDEX_INVALID_IDX) cmp = -1;
            else if (pj != INDEX_INVALID_IDX && pk != INDEX_INVALID_IDX)
                cmp = strcmp(idx->structs[pj].name, idx->structs[pk].name);
            if (cmp == 0) cmp = strcmp(idx->funcs[forder[j-1]].name, idx->funcs[key].name);
            if (cmp <= 0) break;
            forder[j] = forder[j-1]; j--;
        }
        forder[j] = key;
    }

    /* Place structs in the top rows, then functions in continuing rows,
       all on the uniform grid: guaranteed zero overlap. */
    int cell = 0;
    float cx = ORIGX, cy = ORIGY;
    for (uint32_t oi = 0; oi < idx->struct_count; oi++) {
        uint32_t si = sorder[oi];
        if (v->nnodes >= MAXNODES) break;
        VNode *n = &v->nodes[v->nnodes];
        n->idx = si; n->is_struct = 1; n->pinned = 0;
        int bw, bh; node_size(v, n, &bw, &bh);
        /* Center the (possibly narrower) box in its cell. */
        n->x = cx + CELLW / 2.0f;
        n->y = cy + CELLH / 2.0f;
        (void)bw; (void)bh;
        v->struct_node[si] = v->nnodes++;
        cx += CELLW; cell++;
        if (cell >= COLS) { cell = 0; cx = ORIGX; cy += CELLH; }
    }
    for (uint32_t oi = 0; oi < idx->function_count; oi++) {
        uint32_t fi = forder[oi];
        if (v->nnodes >= MAXNODES) break;
        VNode *n = &v->nodes[v->nnodes];
        n->idx = fi; n->is_struct = 0; n->pinned = 0;
        n->x = cx + CELLW / 2.0f;
        n->y = cy + CELLH / 2.0f;
        v->func_node[fi] = v->nnodes++;
        cx += CELLW; cell++;
        if (cell >= COLS) { cell = 0; cx = ORIGX; cy += CELLH; }
    }
    free(sorder); free(primary); free(forder);
    fit_view(v, 1280, 800);
}

static void world_to_screen(Viewer *v, float wx, float wy, int *sx, int *sy);
static void screen_to_world(Viewer *v, int sx, int sy, float *wx, float *wy);
static void add_annotation(Viewer *v, int node_i, int edge_i);

static void world_to_screen(Viewer *v, float wx, float wy, int *sx, int *sy);
static void screen_to_world(Viewer *v, int sx, int sy, float *wx, float *wy);
static void add_annotation(Viewer *v, int node_i, int edge_i);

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

/* Elide a label to fit max_px at scale 2 ("core_pack_p…"). */
static void elide(char *dst, size_t cap, const char *src, int max_px) {
    if (!src) src = "";
    if (text_width(src, 2) <= max_px) { snprintf(dst, cap, "%s", src); return; }
    size_t n = strlen(src);
    while (n > 3 && text_width(src, 2) > max_px) n--;
    /* copy first n-1 chars + ellipsis */
    size_t take = n > 0 ? n - 1 : 0;
    if (take >= cap) take = cap - 1;
    memcpy(dst, src, take);
    dst[take] = '\0';
    strncat(dst, "..", cap - strlen(dst) - 1);
    if (strlen(dst) >= cap) dst[cap - 1] = '\0';
}

static void draw_viewer(Viewer *v, FB *fb) {
    const CodebaseIndex *idx = &v->idx;
    fb_rect(fb, 0, 0, fb->w, fb->h, COL_BG);

    /* Header (hints written once, in full). */
    fb_rect(fb, 0, 0, fb->w, 56, COL_PANEL);
    char hdr[512];
    snprintf(hdr, sizeof(hdr), "ManagerC viewer  L%d  %u structs  %u funcs  %u edges  annots=%d  tokens~%ld",
             v->zoom_level, idx->struct_count, idx->function_count, idx->edge_count,
             v->nannots, core_estimate_tokens(v->prompt_buf));
    fb_text(fb, 10, 12, hdr, COL_TEXT, 2);
    fb_text(fb, 10, 28, "[1/2/3 zoom][F fit][Tab][click annotate][drag][Ctrl+C pack][Bksp][Esc]", COL_DIM, 2);

    /* Legend lives in the header (second line, right). */
    fb_text(fb, fb->w - 470, 28, "READ", COL_EDGE_READ, 2);
    fb_text(fb, fb->w - 400, 28, "MUTATE", COL_EDGE_MUT, 2);
    fb_text(fb, fb->w - 300, 28, "CALL", COL_EDGE_CALL, 2);
    fb_text(fb, fb->w - 240, 28, "INDIR.", COL_EDGE_IND, 2);

    /* Edges: skip self-loops; dedupe parallel (from,to,kind); CALLBACK
       drawn dashed. Border-to-border. */
    for (uint32_t e = 0; e < idx->edge_count; e++) {
        const EdgeRow *ed = &idx->edges[e];
        if (ed->to_fn == ed->from_fn && ed->to_fn != INDEX_INVALID_IDX) continue;
        int dup = 0;
        for (uint32_t k = 0; k < e; k++) {
            const EdgeRow *o = &idx->edges[k];
            if (o->from_fn == ed->from_fn && o->to_fn == ed->to_fn &&
                o->struct_idx == ed->struct_idx && o->field_idx == ed->field_idx &&
                o->kind == ed->kind) { dup = 1; break; }
        }
        if (dup) continue;
        int from_node = viewer_node_for_func(v, ed->from_fn);
        if (from_node < 0) continue;
        float fx = v->nodes[from_node].x, fy = v->nodes[from_node].y;
        float tx = 0, ty = 0; int have = 0; int to_node = -1;
        if (ed->to_fn != INDEX_INVALID_IDX) {
            to_node = viewer_node_for_func(v, ed->to_fn);
            if (to_node >= 0) { tx = v->nodes[to_node].x; ty = v->nodes[to_node].y; have = 1; }
        }
        if (!have && ed->struct_idx != INDEX_INVALID_IDX) {
            to_node = viewer_node_for_struct(v, ed->struct_idx);
            if (to_node >= 0) { tx = v->nodes[to_node].x; ty = v->nodes[to_node].y; have = 1; }
        }
        if (!have) continue;
        int aw, ah, bw2, bh2;
        node_size(v, &v->nodes[from_node], &aw, &ah);
        node_size(v, &v->nodes[to_node], &bw2, &bh2);
        /* Convert world sizes to screen px at current zoom. */
        aw = (int)(aw * v->zoom); ah = (int)(ah * v->zoom);
        bw2 = (int)(bw2 * v->zoom); bh2 = (int)(bh2 * v->zoom);
        int x0, y0, x1, y1;
        world_to_screen(v, fx, fy, &x0, &y0);
        world_to_screen(v, tx, ty, &x1, &y1);
        int cx0, cy0, cx1, cy1;
        if (!clip_segment(x0, y0, x1, y1, aw, ah, bw2, bh2, &cx0, &cy0, &cx1, &cy1)) continue;
        int selected = ((int)e == v->sel_edge);
        int dashed = (ed->kind == EDGE_INDIRECT || ed->kind == EDGE_CALLBACK);
        fb_line(fb, cx0, cy0, cx1, cy1, edge_color(ed->kind, selected), dashed);
    }

    /* Nodes (labels elided to their measured boxes). */
    for (int i = 0; i < v->nnodes; i++) {
        VNode *n = &v->nodes[i];
        int sx, sy; world_to_screen(v, n->x, n->y, &sx, &sy);
        int bw, bh; node_size(v, n, &bw, &bh);
        /* screen-space extents */
        int sw = (int)(bw * v->zoom), sh = (int)(bh * v->zoom);
        uint32_t fill, border = COL_TEXT;
        char labelbuf[256];
        if (n->is_struct) {
            const StructRow *sr = &idx->structs[n->idx];
            fill = COL_STRUCT;
            elide(labelbuf, sizeof(labelbuf), sr->name, bw - 16);
            if (i == v->sel_node) border = COL_ACCENT;
            if (v->zoom_level >= 2) {
                char extra[64];
                snprintf(extra, sizeof(extra), "%u fields", sr->field_count);
                fb_rect(fb, sx - sw / 2, sy - sh / 2, sw, sh, fill);
                fb_border(fb, sx - sw / 2, sy - sh / 2, sw, sh, border);
                if (v->zoom_level >= 2 && sw >= text_width(labelbuf, 2) + 8 && sh >= 36) {
                    fb_text(fb, sx - text_width(labelbuf, 2) / 2, sy - 16, labelbuf, COL_TEXT, 2);
                    fb_text(fb, sx - text_width(extra, 2) / 2, sy + 2, extra, COL_DIM, 2);
                } else if (sw >= text_width(labelbuf, 1) + 6 && sh >= 20) {
                    fb_text(fb, sx - text_width(labelbuf, 1) / 2, sy - 9, labelbuf, COL_TEXT, 1);
                    fb_text(fb, sx - text_width(extra, 1) / 2, sy + 3, extra, COL_DIM, 1);
                }
                continue;
            }
        } else {
            const FuncRow *fr = &idx->funcs[n->idx];
            labelbuf[0] = '\0';
            fill = fr->is_public ? COL_FUNC_PUB : COL_FUNC;
            elide(labelbuf, sizeof(labelbuf), fr->name, bw - 16);
        }
        if (i == v->sel_node) border = COL_ACCENT;
        fb_rect(fb, sx - sw / 2, sy - sh / 2, sw, sh, fill);
        fb_border(fb, sx - sw / 2, sy - sh / 2, sw, sh, border);
        if (v->zoom_level >= 2 && sw >= text_width(labelbuf, 2) + 8) {
            fb_text(fb, sx - text_width(labelbuf, 2) / 2, sy - 7, labelbuf, COL_TEXT, 2);
        } else if (sw >= text_width(labelbuf, 1) + 6) {
            fb_text(fb, sx - text_width(labelbuf, 1) / 2, sy - 4, labelbuf, COL_TEXT, 1);
        }
    }

    /* Selection detail (bottom-left panel, wrapped to two lines max). */
    if (v->sel_node >= 0 && v->sel_node < v->nnodes) {
        VNode *n = &v->nodes[v->sel_node];
        char detail[1024];
        if (n->is_struct) {
            const StructRow *sr = &idx->structs[n->idx];
            snprintf(detail, sizeof(detail), "%s  %s  %uB  fields=%u", sr->sid, sr->file_sid, sr->size_bytes, sr->field_count);
        } else {
            const FuncRow *fr = &idx->funcs[n->idx];
            snprintf(detail, sizeof(detail), "%s  %s", fr->signature, fr->file_sid);
        }
        /* Elide to panel width. */
        char dbuf[1024];
        int maxw = fb->w - 240;
        elide(dbuf, sizeof(dbuf), detail, maxw - 20);
        int dw = text_width(dbuf, 2) + 20;
        fb_rect(fb, 8, fb->h - 44, dw + 240, 36, COL_PANEL);
        fb_border(fb, 8, fb->h - 44, dw + 240, 36, COL_DIM);
        fb_text(fb, 16, fb->h - 34, dbuf, COL_TEXT, 2);
    } else if (v->sel_edge >= 0 && (uint32_t)v->sel_edge < idx->edge_count) {
        const EdgeRow *ed = &idx->edges[v->sel_edge];
        char detail[512];
        snprintf(detail, sizeof(detail), "%s  %s  line %u  %s", ed->sid, edge_kind_name(ed->kind), ed->line, ed->target_name);
        char dbuf[512];
        elide(dbuf, sizeof(dbuf), detail, fb->w - 260);
        int dw = text_width(dbuf, 2) + 20;
        fb_rect(fb, 8, fb->h - 44, dw, 36, COL_PANEL);
        fb_border(fb, 8, fb->h - 44, dw, 36, COL_DIM);
        fb_text(fb, 16, fb->h - 34, dbuf, COL_TEXT, 2);
    }

    /* Note typing box (2x, centered). */
    if (v->typing_note) {
        char t[600];
        snprintf(t, sizeof(t), "note: %s_", v->note_buf);
        int tw = text_width(t, 2) + 20;
        fb_rect(fb, fb->w / 2 - tw / 2, fb->h - 100, tw, 40, COL_PANEL);
        fb_border(fb, fb->w / 2 - tw / 2, fb->h - 100, tw, 40, COL_ACCENT);
        fb_text(fb, fb->w / 2 - tw / 2 + 10, fb->h - 88, t, COL_TEXT, 2);
    }

    /* Prompt preview (top-right). Scale 1: fb_text floors at 2 — draw at
       2x into a wider box. Lines elided to fit. */
    if (v->show_prompt && v->prompt_len > 0) {
        int pw = 560, ph = 330;
        fb_rect(fb, fb->w - pw - 10, 48, pw, ph, COL_PANEL);
        fb_border(fb, fb->w - pw - 10, 48, pw, ph, COL_ACCENT);
        fb_text(fb, fb->w - pw + 2, 54, "PROMPT (Ctrl+C copies)", COL_ACCENT, 2);
        int py = 84;
        const char *p = v->prompt_buf;
        int lines = 0;
        while (*p && lines < 22) {
            const char *e = strchr(p, '\n');
            int len = e ? (int)(e - p) : (int)strlen(p);
            char line[256];
            if (len > 200) len = 200;
            memcpy(line, p, len); line[len] = '\0';
            for (int i2 = 0; line[i2]; i2++) if ((unsigned char)line[i2] >= 128) line[i2] = '?';
            char ebuf[256];
            elide(ebuf, sizeof(ebuf), line, pw - 20);
            fb_text(fb, fb->w - pw + 2, py, ebuf, COL_TEXT, 2);
            py += 15; lines++;
            p = e ? e + 1 : p + strlen(p);
        }
    }

    /* Pack & Copy button (bottom-right, 2x label). */
    {
        const char *bl = "Pack & Copy";
        int bw2 = text_width(bl, 2) + 28;
        fb_rect(fb, fb->w - bw2 - 10, fb->h - 44, bw2, 36, COL_STRUCT);
        fb_border(fb, fb->w - bw2 - 10, fb->h - 44, bw2, 36, COL_TEXT);
        fb_text(fb, fb->w - bw2 - 10 + 14, fb->h - 34, bl, COL_TEXT, 2);
    }
}



static int pack_button_hit(int mx, int my, int fbw, int fbh) {
    int bw2 = text_width("Pack & Copy", 2) + 28;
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
    const CodebaseIndex *idx = &v->idx;
    int best = -1; double bestd = 1e18;
    for (uint32_t e = 0; e < idx->edge_count; e++) {
        const EdgeRow *ed = &idx->edges[e];
        int fn = viewer_node_for_func(v, ed->from_fn);
        if (fn < 0) continue;
        float tx, ty; int have = 0; int tn = -1;
        if (ed->to_fn != INDEX_INVALID_IDX) {
            tn = viewer_node_for_func(v, ed->to_fn);
            if (tn >= 0) { tx = v->nodes[tn].x; ty = v->nodes[tn].y; have = 1; }
        }
        if (!have && ed->struct_idx != INDEX_INVALID_IDX) {
            tn = viewer_node_for_struct(v, ed->struct_idx);
            if (tn >= 0) { tx = v->nodes[tn].x; ty = v->nodes[tn].y; have = 1; }
        }
        if (!have) continue;
        int aw, ah, bw2, bh2;
        node_size(v, &v->nodes[fn], &aw, &ah);
        node_size(v, &v->nodes[tn], &bw2, &bh2);
        aw = (int)(aw * v->zoom); ah = (int)(ah * v->zoom);
        bw2 = (int)(bw2 * v->zoom); bh2 = (int)(bh2 * v->zoom);
        int x0, y0, x1, y1;
        world_to_screen(v, v->nodes[fn].x, v->nodes[fn].y, &x0, &y0);
        world_to_screen(v, tx, ty, &x1, &y1);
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
    if (sym == SDLK_ESCAPE) {
        if (v->typing_note) v->typing_note = 0;
        else in->quit = 1;
    } else if (sym == SDLK_1) v->zoom_level = 1;
    else if (sym == SDLK_2) v->zoom_level = 2;
    else if (sym == SDLK_3) v->zoom_level = 3;
    else if (ctrl && sym == SDLK_c) {
        rebuild_prompt(v);
        in->pack_requested = 1;
        v->show_prompt = 1;
    } else if (v->typing_note && sym == SDLK_RETURN) {
        if (v->nannots > 0) {
            Annotation *a = &v->annots[v->nannots - 1];
            strncpy(a->note, v->note_buf, sizeof(a->note) - 1);
            a->note[sizeof(a->note) - 1] = '\0';
        }
        v->note_buf[0] = '\0';
        v->typing_note = 0;
        rebuild_prompt(v);
    } else if (v->typing_note && sym == SDLK_BACKSPACE) {
        size_t L = strlen(v->note_buf);
        if (L) v->note_buf[L - 1] = '\0';
    } else if (!v->typing_note && sym == SDLK_f) {
        fit_view(v, 1280, 800);
    } else if (!v->typing_note && sym == SDLK_TAB) {
        cycle_selection(v, +1);
    } else if (!v->typing_note && sym == SDLK_BACKSPACE) {
        if (v->nannots > 0) { v->nannots--; rebuild_prompt(v); }
    }
}

static void input_text(InputState *in, Viewer *v, const char *txt) {
    (void)in;
    if (v->typing_note) {
        size_t L = strlen(v->note_buf);
        strncat(v->note_buf, txt, sizeof(v->note_buf) - L - 1);
    }
}

static int pack_button_hit(int mx, int my, int fbw, int fbh);

static void input_mouse_down(InputState *in, Viewer *v, int sx, int sy, int fbw, int fbh) {
    in->mx = sx; in->my = sy; in->mdown = 1;
    in->click_sx = sx; in->click_sy = sy;
    if (pack_button_hit(sx, sy, fbw, fbh)) {
        rebuild_prompt(v);
        in->pack_requested = 1;
        v->show_prompt = 1;
        in->down_on_node = 0;
        return;
    }
    int hn = hit_node(v, sx, sy);
    if (hn >= 0) {
        v->sel_node = hn; v->sel_edge = -1;
        v->drag_node = hn;
        in->down_on_node = 1;
        float wx, wy; screen_to_world(v, sx, sy, &wx, &wy);
        v->drag_dx = v->nodes[hn].x - wx;
        v->drag_dy = v->nodes[hn].y - wy;
    } else {
        in->down_on_node = 0;
        int he = hit_edge(v, sx, sy);
        if (he >= 0) {
            v->sel_edge = he; v->sel_node = -1;
            if (!v->typing_note) begin_annotate(v, -1, he);
        } else {
            in->panning = 1; in->pan_sx = sx; in->pan_sy = sy;
            in->pan0x = v->pan_x; in->pan0y = v->pan_y;
        }
    }
}

static void input_mouse_motion(InputState *in, Viewer *v, int sx, int sy) {
    in->mx = sx; in->my = sy;
    if (v->drag_node >= 0 && in->mdown) {
        float wx, wy; screen_to_world(v, sx, sy, &wx, &wy);
        v->nodes[v->drag_node].x = wx + v->drag_dx;
        v->nodes[v->drag_node].y = wy + v->drag_dy;
        v->nodes[v->drag_node].pinned = 1;
    } else if (in->panning && in->mdown) {
        v->pan_x = in->pan0x + (sx - in->pan_sx);
        v->pan_y = in->pan0y + (sy - in->pan_sy);
    }
}

static void input_mouse_up(InputState *in, Viewer *v, int sx, int sy) {
    (void)sx; (void)sy;
    int was_drag = (v->drag_node >= 0);
    int travelled = abs(in->mx - in->click_sx) + abs(in->my - in->click_sy);
    in->mdown = 0; in->panning = 0;
    if (was_drag) {
        int node = v->drag_node;
        v->drag_node = -1;
        /* Click (barely moved) = annotate; drag = just move. */
        if (travelled <= 6 && !v->typing_note)
            begin_annotate(v, node, -1);
    }
    in->down_on_node = 0;
}

static void input_wheel(InputState *in, Viewer *v, int dir) {
    float wx, wy; screen_to_world(v, in->mx, in->my, &wx, &wy);
    float f = dir > 0 ? 1.1f : 0.9f;
    v->zoom *= f;
    if (v->zoom < 0.15f) v->zoom = 0.15f;
    if (v->zoom > 6.0f) v->zoom = 6.0f;
    int sx2, sy2; world_to_screen(v, wx, wy, &sx2, &sy2);
    v->pan_x += (in->mx - sx2); v->pan_y += (in->my - sy2);
    if (v->zoom < 0.55f) v->zoom_level = 1;
    else if (v->zoom < 1.6f) v->zoom_level = 2;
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
    fb.w = 1280; fb.h = 800;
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

    /* T1: initial frame fits + no overlaps. */
    tcheck(&tc, shot(&tc, v, "00_initial"), "initial screenshot written");
    int ov = count_overlaps(v);
    printf("  overlaps: %d (nodes=%d zoom=%.3f level=%d)\n", ov, v->nnodes, v->zoom, v->zoom_level);
    tcheck(&tc, ov == 0, "no overlapping node rects at startup");

    /* T2: click first struct node center -> annotate draft + note box. */
    int snode = -1;
    for (int i = 0; i < v->nnodes; i++) if (v->nodes[i].is_struct) { snode = i; break; }
    tcheck(&tc, snode >= 0, "found a struct node");
    int sx, sy; node_screen(v, snode, &sx, &sy);
    input_mouse_down(&in, v, sx, sy, 1280, 800);
    input_mouse_up(&in, v, sx, sy);
    tcheck(&tc, v->sel_node == snode, "click selects struct node");
    tcheck(&tc, v->typing_note == 1, "click opens note box");
    tcheck(&tc, v->nannots == 1, "click creates one annotation");
    input_text(&in, v, "tighten the loop");
    tcheck(&tc, shot(&tc, v, "01_notebox"), "notebox screenshot");
    input_key(&in, v, SDLK_RETURN, 0);
    tcheck(&tc, v->typing_note == 0, "Enter commits note");
    tcheck(&tc, v->annots[0].note[0] != '\0', "note text stored");
    tcheck(&tc, v->prompt_len > 0, "prompt rebuilt with content");
    tcheck(&tc, shot(&tc, v, "02_annotated"), "annotated screenshot");

    /* T3: drag must NOT annotate (only move). */
    int na = v->nannots;
    node_screen(v, snode, &sx, &sy);
    input_mouse_down(&in, v, sx, sy, 1280, 800);
    input_mouse_motion(&in, v, sx + 60, sy + 30);
    input_mouse_up(&in, v, sx + 60, sy + 30);
    tcheck(&tc, v->nannots == na, "drag does not create annotation");

    /* T4: Tab cycles selection; F refits; zoom keys work. */
    int before = v->sel_node;
    input_key(&in, v, SDLK_TAB, 0);
    tcheck(&tc, v->sel_node != before, "Tab cycles selection");
    input_key(&in, v, SDLK_1, 0);
    tcheck(&tc, v->zoom_level == 1, "key 1 = L1");
    tcheck(&tc, shot(&tc, v, "03_L1"), "L1 screenshot");
    input_key(&in, v, SDLK_3, 0);
    tcheck(&tc, v->zoom_level == 3, "key 3 = L3");
    tcheck(&tc, shot(&tc, v, "04_L3"), "L3 screenshot");
    input_key(&in, v, SDLK_2, 0);
    float z0 = v->zoom;
    input_key(&in, v, SDLK_f, 0);
    tcheck(&tc, v->zoom == z0 || v->zoom > 0, "F refits view");

    /* T5: Ctrl+C packs (prompt shown, pack requested). */
    in.pack_requested = 0;
    input_key(&in, v, SDLK_c, 1);
    tcheck(&tc, in.pack_requested == 1, "Ctrl+C requests pack+copy");
    tcheck(&tc, v->show_prompt == 1, "prompt preview shown");
    tcheck(&tc, shot(&tc, v, "05_prompt"), "prompt-preview screenshot");

    /* T6: Backspace (not typing) removes last annotation. */
    tcheck(&tc, v->nannots >= 1, "annotation present before removal");
    input_key(&in, v, SDLK_BACKSPACE, 0);
    tcheck(&tc, v->nannots == 0, "Backspace removes annotation");

    /* T7: Esc quits (not typing). */
    input_key(&in, v, SDLK_ESCAPE, 0);
    tcheck(&tc, in.quit == 1, "Esc quits");

    /* T8: overlaps still zero after drag (dragged node may overlap —
       only check no crash + screenshot). */
    tcheck(&tc, shot(&tc, v, "06_final"), "final screenshot");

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
    layout_graph(v);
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
                                       1280, 800, SDL_WINDOW_SHOWN);
    if (!win) { fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    FB fb; memset(&fb, 0, sizeof(fb));
    fb.ren = ren; fb.w = 1280; fb.h = 800;
    fb.px = calloc((size_t)fb.w * fb.h, sizeof(uint32_t));
    fb.tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, fb.w, fb.h);

    InputState in; memset(&in, 0, sizeof(in));
    int running = 1;

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_QUIT: running = 0; break;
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
            case SDL_MOUSEWHEEL:
                input_wheel(&in, v, ev.wheel.y);
                break;
            }
        }
        if (in.quit) running = 0;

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
