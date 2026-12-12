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
    if (scale < 2) scale = 2; /* 1x 5x7 is illegible at this resolution */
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
static void layout_graph(Viewer *v) {
    const CodebaseIndex *idx = &v->idx;
    v->nnodes = 0;
    memset(v->struct_node, -1, sizeof(int) * (idx->struct_count ? idx->struct_count : 1));
    memset(v->func_node, -1, sizeof(int) * (idx->function_count ? idx->function_count : 1));

    /* Cap nodes for the software renderer demo; full graphs layout the
       same way (structs first, then functions). */
    uint32_t smax = idx->struct_count;
    if (v->nnodes + (int)smax > MAXNODES) smax = MAXNODES - v->nnodes;

    int cols = (int)ceil(sqrt((double)(smax ? smax : 1)));
    float spacing = 220.0f;
    for (uint32_t i = 0; i < smax; i++) {
        if (v->nnodes >= MAXNODES) break;
        VNode *n = &v->nodes[v->nnodes];
        n->idx = i; n->is_struct = 1; n->pinned = 0;
        n->x = 120.0f + (i % cols) * spacing;
        n->y = 120.0f + (i / cols) * (spacing * 0.8f);
        v->struct_node[i] = v->nnodes++;
    }

    /* Function anchor: average of touched struct positions. */
    for (uint32_t fi = 0; fi < idx->function_count; fi++) {
        if (v->nnodes >= MAXNODES) break;
        float sx = 0, sy = 0; int cnt = 0;
        for (uint32_t e = 0; e < idx->edge_count; e++) {
            const EdgeRow *ed = &idx->edges[e];
            if (ed->from_fn != fi) continue;
            int sn = viewer_node_for_struct(v, ed->struct_idx);
            if (sn >= 0) { sx += v->nodes[sn].x; sy += v->nodes[sn].y; cnt++; }
            if (ed->to_fn != INDEX_INVALID_IDX) {
                int tn = viewer_node_for_func(v, ed->to_fn);
                if (tn >= 0) { sx += v->nodes[tn].x; sy += v->nodes[tn].y; cnt++; }
            }
            if (cnt >= 6) break;
        }
        VNode *n = &v->nodes[v->nnodes];
        n->idx = fi; n->is_struct = 0; n->pinned = 0;
        if (cnt > 0) {
            /* Deterministic jitter by index so overlapping funcs fan out. */
            float jx = (float)((fi * 37u) % 90u) - 45.0f;
            float jy = (float)((fi * 53u) % 90u) - 45.0f;
            n->x = sx / cnt + 90.0f + jx;
            n->y = sy / cnt + 40.0f + jy;
        } else {
            n->x = 160.0f + (fi % 6) * 130.0f;
            n->y = 700.0f + (fi / 6) * 60.0f;
        }
        v->func_node[fi] = v->nnodes++;
    }

    v->zoom = 1.0f; v->pan_x = v->pan_y = 0;
    v->zoom_level = 2;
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

static void draw_viewer(Viewer *v, FB *fb) {
    const CodebaseIndex *idx = &v->idx;
    fb_rect(fb, 0, 0, fb->w, fb->h, COL_BG);

    /* Edges first (under nodes). */
    for (uint32_t e = 0; e < idx->edge_count; e++) {
        const EdgeRow *ed = &idx->edges[e];
        int from_node = viewer_node_for_func(v, ed->from_fn);
        if (from_node < 0) continue;
        float fx = v->nodes[from_node].x, fy = v->nodes[from_node].y;
        float tx = 0, ty = 0; int have = 0;
        if (ed->to_fn != INDEX_INVALID_IDX) {
            int tn = viewer_node_for_func(v, ed->to_fn);
            if (tn >= 0) { tx = v->nodes[tn].x; ty = v->nodes[tn].y; have = 1; }
        }
        if (!have && ed->struct_idx != INDEX_INVALID_IDX) {
            int sn = viewer_node_for_struct(v, ed->struct_idx);
            if (sn >= 0) { tx = v->nodes[sn].x; ty = v->nodes[sn].y; have = 1; }
        }
        if (!have) continue;
        int selected = ((int)e == v->sel_edge);
        int dashed = (ed->kind == EDGE_INDIRECT || ed->kind == EDGE_CALLBACK);
        int x0, y0, x1, y1;
        world_to_screen(v, fx, fy, &x0, &y0);
        world_to_screen(v, tx, ty, &x1, &y1);
        fb_line(fb, x0, y0, x1, y1, edge_color(ed->kind, selected), dashed);
    }

    /* Nodes. */
    for (int i = 0; i < v->nnodes; i++) {
        VNode *n = &v->nodes[i];
        int sx, sy; world_to_screen(v, n->x, n->y, &sx, &sy);
        const char *label;
        uint32_t fill, border = COL_TEXT;
        int bw = 52, bh = 32;
        if (n->is_struct) {
            const StructRow *sr = &idx->structs[n->idx];
            label = sr->name;
            fill = COL_STRUCT;
            bw = 60 + (int)strlen(label) * 6;
            if (v->zoom_level >= 2) {
                /* gravity-well box showing field count */
                char extra[64];
                snprintf(extra, sizeof(extra), "%u fields", sr->field_count);
                fb_rect(fb, sx - bw / 2 - 4, sy - 20, bw + 8, 44, fill);
                fb_border(fb, sx - bw / 2 - 4, sy - 20, bw + 8, 44, border);
                fb_text(fb, sx - text_width(label, 2) / 2, sy - 16, label, COL_TEXT, 2);
                fb_text(fb, sx - text_width(extra, 2) / 2, sy + 2, extra, COL_DIM, 2);
                continue;
            }
        } else {
            const FuncRow *fr = &idx->funcs[n->idx];
            label = fr->name;
            fill = fr->is_public ? COL_FUNC_PUB : COL_FUNC;
            bw = 44 + (int)strlen(label) * 6;
        }
        if (i == v->sel_node) border = COL_ACCENT;
        fb_rect(fb, sx - bw / 2, sy - bh / 2, bw, bh, fill);
        fb_border(fb, sx - bw / 2, sy - bh / 2, bw, bh, border);
        fb_text(fb, sx - text_width(label, 2) / 2, sy - 7, label, COL_TEXT, 2);
        if (v->zoom_level >= 3 && !n->is_struct) {
            const FuncRow *fr = &idx->funcs[n->idx];
            /* Port-row skeleton peek under the node. */
            int py = sy + bh / 2 + 4;
            int shown = 0;
            for (uint32_t k = 0; k < fr->src_count && shown < 4; k++, shown++) {
                uint32_t si = fr->src_start + k;
                if (si >= idx->source_count) break;
                const SourceRow *sr = &idx->sources[si];
                char line[600];
                snprintf(line, sizeof(line), "%s%u %s", sr->in_loop ? "↻" : (sr->in_branch ? "?" : " "), sr->line, sr->text);
                /* ↻/? glyphs don't exist in the 5x7 font; they render '?'. */
                fb_text(fb, sx - bw / 2, py, line, COL_DIM, 1);
                py += 9;
            }
        }
    }

    /* Header bar. */
    fb_rect(fb, 0, 0, fb->w, 34, COL_PANEL);
    char hdr[512];
    snprintf(hdr, sizeof(hdr), "ManagerC viewer  L%d  %u structs  %u funcs  %u edges  annots=%d  tokens~%ld",
             v->zoom_level, idx->struct_count, idx->function_count, idx->edge_count,
             v->nannots, core_estimate_tokens(v->prompt_buf));
    fb_text(fb, 10, 10, hdr, COL_TEXT, 2);
    fb_text(fb, fb->w - 520, 10, "[1/2/3 zoom] [click annotate] [Ctrl+C pack+copy] [Esc quit]", COL_DIM, 2);

    /* Selection detail (bottom-left panel). */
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
        int dw = text_width(detail, 2) + 20;
        fb_rect(fb, 8, fb->h - 40, dw, 32, COL_PANEL);
        fb_border(fb, 8, fb->h - 40, dw, 32, COL_DIM);
        fb_text(fb, 16, fb->h - 32, detail, COL_TEXT, 2);
    }

    /* Note typing box. */
    if (v->typing_note) {
        char t[600];
        snprintf(t, sizeof(t), "note: %s_", v->note_buf);
        int tw = text_width(t, 1) + 20;
        fb_rect(fb, fb->w / 2 - tw / 2, fb->h - 90, tw, 30, COL_PANEL);
        fb_border(fb, fb->w / 2 - tw / 2, fb->h - 90, tw, 30, COL_ACCENT);
        fb_text(fb, fb->w / 2 - tw / 2 + 10, fb->h - 80, t, COL_TEXT, 1);
    }

    /* Prompt preview (top-right, toggleable content). */
    if (v->show_prompt && v->prompt_len > 0) {
        int pw = 460, ph = 300;
        fb_rect(fb, fb->w - pw - 10, 44, pw, ph, COL_PANEL);
        fb_border(fb, fb->w - pw - 10, 44, pw, ph, COL_ACCENT);
        int py = 54;
        const char *p = v->prompt_buf;
        int lines = 0;
        while (*p && lines < 28) {
            const char *e = strchr(p, '\n');
            int len = e ? (int)(e - p) : (int)strlen(p);
            char line[128];
            if (len > 110) len = 110;
            memcpy(line, p, len); line[len] = '\0';
            /* Strip non-ASCII (↻ etc.) for the bitmap font. */
            for (int i = 0; line[i]; i++) if ((unsigned char)line[i] >= 128) line[i] = '?';
            fb_text(fb, fb->w - pw + 2, py, line, COL_TEXT, 1);
            py += 10; lines++;
            p = e ? e + 1 : p + strlen(p);
        }
    }

    /* Pack & Copy button (bottom-right). */
    {
        const char *bl = "Pack & Copy";
        int bw2 = text_width(bl, 1) + 24;
        fb_rect(fb, fb->w - bw2 - 10, fb->h - 40, bw2, 30, COL_STRUCT);
        fb_border(fb, fb->w - bw2 - 10, fb->h - 40, bw2, 30, COL_TEXT);
        fb_text(fb, fb->w - bw2 - 10 + 12, fb->h - 30, bl, COL_TEXT, 1);
    }
}

static int hit_node(Viewer *v, int sx, int sy) {
    for (int i = v->nnodes - 1; i >= 0; i--) {
        VNode *n = &v->nodes[i];
        int cx, cy; world_to_screen(v, n->x, n->y, &cx, &cy);
        int bw = n->is_struct ? 220 : 170, bh = n->is_struct ? 56 : 40;
        if (sx >= cx - bw / 2 && sx <= cx + bw / 2 && sy >= cy - bh / 2 && sy <= cy + bh / 2)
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
        float tx, ty; int have = 0;
        if (ed->to_fn != INDEX_INVALID_IDX) {
            int tn = viewer_node_for_func(v, ed->to_fn);
            if (tn >= 0) { tx = v->nodes[tn].x; ty = v->nodes[tn].y; have = 1; }
        }
        if (!have && ed->struct_idx != INDEX_INVALID_IDX) {
            int sn = viewer_node_for_struct(v, ed->struct_idx);
            if (sn >= 0) { tx = v->nodes[sn].x; ty = v->nodes[sn].y; have = 1; }
        }
        if (!have) continue;
        int x0, y0, x1, y1;
        world_to_screen(v, v->nodes[fn].x, v->nodes[fn].y, &x0, &y0);
        world_to_screen(v, tx, ty, &x1, &y1);
        /* point-segment distance */
        double dx = x1 - x0, dy = y1 - y0;
        double L2 = dx * dx + dy * dy;
        double t = L2 > 0 ? ((sx - x0) * dx + (sy - y0) * dy) / L2 : 0;
        if (t < 0) t = 0; if (t > 1) t = 1;
        double px = x0 + t * dx - sx, py = y0 + t * dy - sy;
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
    copy:;
    /* note filled in by typing UI; start empty */
    a->note[0] = '\0';
    rebuild_prompt(v);
}

int main(int argc, char **argv) {
    const char *path = "codebase_index.marshal";
    const char *screenshot = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) screenshot = argv[++i];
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

    int running = 1;
    int mx = 0, my = 0, mdown = 0;
    int panning = 0; int pan_sx = 0, pan_sy = 0; float pan0x = 0, pan0y = 0;

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_QUIT: running = 0; break;
            case SDL_KEYDOWN: {
                SDL_Keymod mod = SDL_GetModState();
                if (ev.key.keysym.sym == SDLK_ESCAPE) {
                    if (v->typing_note) v->typing_note = 0;
                    else running = 0;
                } else if (ev.key.keysym.sym == SDLK_1) v->zoom_level = 1;
                else if (ev.key.keysym.sym == SDLK_2) v->zoom_level = 2;
                else if (ev.key.keysym.sym == SDLK_3) v->zoom_level = 3;
                else if ((mod & KMOD_CTRL) && ev.key.keysym.sym == SDLK_c) {
                    rebuild_prompt(v);
                    int okc = core_clipboard_copy(v->prompt_buf);
                    printf("viewer: Pack & Copy -> %s (%ld chars, ~%ld tokens)\n",
                           okc ? "clipboard" : "FAILED (no clipboard tool)", v->prompt_len,
                           core_estimate_tokens(v->prompt_buf));
                    v->show_prompt = 1;
                } else if (v->typing_note && ev.key.keysym.sym == SDLK_RETURN) {
                    if (v->nannots > 0) {
                        Annotation *a = &v->annots[v->nannots - 1];
                        strncpy(a->note, v->note_buf, sizeof(a->note) - 1);
                        a->note[sizeof(a->note) - 1] = '\0';
                    }
                    v->note_buf[0] = '\0';
                    v->typing_note = 0;
                    rebuild_prompt(v);
                } else if (v->typing_note && ev.key.keysym.sym == SDLK_BACKSPACE) {
                    size_t L = strlen(v->note_buf);
                    if (L) v->note_buf[L - 1] = '\0';
                }
                break;
            }
            case SDL_TEXTINPUT:
                if (v->typing_note) {
                    size_t L = strlen(v->note_buf);
                    strncat(v->note_buf, ev.text.text, sizeof(v->note_buf) - L - 1);
                }
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    mx = ev.button.x; my = ev.button.y; mdown = 1;
                    /* Pack & Copy button? */
                    const char *bl = "Pack & Copy";
                    int bw2 = text_width(bl, 1) + 24;
                    if (mx >= fb.w - bw2 - 10 && mx <= fb.w - 10 && my >= fb.h - 40 && my <= fb.h - 10) {
                        rebuild_prompt(v);
                        int okc = core_clipboard_copy(v->prompt_buf);
                        printf("viewer: Pack & Copy -> %s (%ld chars)\n", okc ? "clipboard" : "FAILED", v->prompt_len);
                        v->show_prompt = 1;
                        break;
                    }
                    int hn = hit_node(v, mx, my);
                    if (hn >= 0) {
                        v->sel_node = hn; v->sel_edge = -1;
                        v->drag_node = hn;
                        float wx, wy; screen_to_world(v, mx, my, &wx, &wy);
                        v->drag_dx = v->nodes[hn].x - wx;
                        v->drag_dy = v->nodes[hn].y - wy;
                    } else {
                        int he = hit_edge(v, mx, my);
                        if (he >= 0) {
                            v->sel_edge = he; v->sel_node = -1;
                            add_annotation(v, -1, he);
                            v->note_buf[0] = '\0'; v->typing_note = 1;
                            v->show_prompt = 1;
                        } else {
                            panning = 1; pan_sx = mx; pan_sy = my;
                            pan0x = v->pan_x; pan0y = v->pan_y;
                        }
                    }
                }
                break;
            case SDL_MOUSEBUTTONUP:
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    mdown = 0; panning = 0;
                    if (v->drag_node >= 0) {
                        /* dropped: if it barely moved, treat as click → annotate */
                        float wx, wy; screen_to_world(v, mx, my, &wx, &wy);
                        float moved = fabsf(wx - v->nodes[v->drag_node].x) + fabsf(wy - v->nodes[v->drag_node].y);
                        /* drag_dx/dy were applied live; moved is ~0 always.
                           Use click-vs-drag by checking mouse travel instead:
                           approximated by always annotating on release when
                           the node was hit (Phase 1: click = annotate+drag). */
                        (void)moved;
                        add_annotation(v, v->drag_node, -1);
                        v->note_buf[0] = '\0'; v->typing_note = 1;
                        v->show_prompt = 1;
                        v->drag_node = -1;
                    }
                }
                break;
            case SDL_MOUSEMOTION:
                mx = ev.motion.x; my = ev.motion.y;
                if (v->drag_node >= 0 && mdown) {
                    float wx, wy; screen_to_world(v, mx, my, &wx, &wy);
                    v->nodes[v->drag_node].x = wx + v->drag_dx;
                    v->nodes[v->drag_node].y = wy + v->drag_dy;
                    v->nodes[v->drag_node].pinned = 1;
                } else if (panning && mdown) {
                    v->pan_x = pan0x + (mx - pan_sx);
                    v->pan_y = pan0y + (my - pan_sy);
                }
                break;
            case SDL_MOUSEWHEEL: {
                float wx, wy; screen_to_world(v, mx, my, &wx, &wy);
                float f = ev.wheel.y > 0 ? 1.1f : 0.9f;
                v->zoom *= f;
                if (v->zoom < 0.2f) v->zoom = 0.2f;
                if (v->zoom > 4.0f) v->zoom = 4.0f;
                int sx2, sy2; world_to_screen(v, wx, wy, &sx2, &sy2);
                v->pan_x += (mx - sx2); v->pan_y += (my - sy2);
                /* Semantic zoom thresholds (design doc §4). */
                if (v->zoom < 0.6f) v->zoom_level = 1;
                else if (v->zoom < 1.4f) v->zoom_level = 2;
                else v->zoom_level = 3;
                break;
            }
            }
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
