/*
 * scripts/gen_icon.c — Supersampled SDF icon generator for ManagerC.
 *
 * Produces:
 *   assets/icon/managerc_256.png  (256x256 RGBA PNG)
 *   assets/icon/managerc.ico      (multi-res Win32 ICO: 256 PNG + 64/48/32/16 BGRA)
 *   assets/icon/managerc_64.rgba  (raw 64x64 RGBA8888 for SDL_SetWindowIcon)
 *
 * Build & run:
 *   cc -O2 -Ithird_party/stb scripts/gen_icon.c -lm -o build/gen_icon && ./build/gen_icon
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

static float clampf(float x, float a, float b) {
    return x < a ? a : (x > b ? b : x);
}

static float smoothstep(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static float sd_rounded_box(float px, float py, float bx, float by, float r) {
    float qx = fabsf(px) - bx + r;
    float qy = fabsf(py) - by + r;
    float mx = qx > 0.0f ? qx : 0.0f;
    float my = qy > 0.0f ? qy : 0.0f;
    float outside = sqrtf(mx * mx + my * my);
    float inside = qx > qy ? qx : qy;
    if (inside > 0.0f) inside = 0.0f;
    return outside + inside - r;
}

static float sd_segment(float px, float py, float ax, float ay, float bx, float by) {
    float pax = px - ax, pay = py - ay;
    float bax = bx - ax, bay = by - ay;
    float denom = bax * bax + bay * bay;
    float h = denom > 1e-8f ? clampf((pax * bax + pay * bay) / denom, 0.0f, 1.0f) : 0.0f;
    float dx = pax - bax * h;
    float dy = pay - bay * h;
    return sqrtf(dx * dx + dy * dy);
}

static void blend_over(float *dr, float *dg, float *db, float *da,
                       float sr, float sg, float sb, float sa) {
    float inv = 1.0f - sa;
    float out_a = sa + (*da) * inv;
    if (out_a > 1e-6f) {
        *dr = (sr * sa + (*dr) * (*da) * inv) / out_a;
        *dg = (sg * sa + (*dg) * (*da) * inv) / out_a;
        *db = (sb * sa + (*db) * (*da) * inv) / out_a;
    }
    *da = out_a;
}

static void eval_icon_sample(float x, float y, float px_size,
                             float *or_, float *og, float *ob, float *oa) {
    /* Coordinates in [-1, 1] with y down */
    float aa = px_size * 1.15f;
    float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;

    /* 1. Rounded-square obsidian tile */
    float d_tile = sd_rounded_box(x, y, 0.90f, 0.90f, 0.24f);
    float tile_mask = 1.0f - smoothstep(-aa, aa, d_tile);
    if (tile_mask <= 0.0f) {
        *or_ = *og = *ob = *oa = 0.0f;
        return;
    }

    /* Deep slate gradient with subtle cyan top-left & amber center ambiance */
    float grad = clampf(0.5f + 0.35f * x + 0.45f * y, 0.0f, 1.0f);
    float bg_r = 0.082f + (0.045f - 0.082f) * grad;
    float bg_g = 0.115f + (0.065f - 0.115f) * grad;
    float bg_b = 0.168f + (0.105f - 0.168f) * grad;

    /* Subtle architectural X-ray grid (fade out at tiny icon sizes) */
    if (px_size < 0.05f) {
        float gx = fabsf(fmodf(x + 2.0f + 0.125f, 0.25f) - 0.125f);
        float gy = fabsf(fmodf(y + 2.0f + 0.125f, 0.25f) - 0.125f);
        float gl = 1.0f - smoothstep(0.004f, 0.004f + aa, gx < gy ? gx : gy);
        float fade = 1.0f - clampf(sqrtf(x * x + y * y) * 0.85f, 0.0f, 1.0f);
        bg_r += 0.035f * gl * fade;
        bg_g += 0.070f * gl * fade;
        bg_b += 0.105f * gl * fade;
    }

    /* Soft atmospheric cyan glow behind the graph */
    float glow_c = expf(-((x * x + (y + 0.05f) * (y + 0.05f)) * 2.4f));
    bg_r += 0.025f * glow_c;
    bg_g += 0.120f * glow_c;
    bg_b += 0.175f * glow_c;

    /* Subtle warm amber glow at center hub */
    float dx_h = x, dy_h = y - 0.12f;
    float glow_a = expf(-(dx_h * dx_h + dy_h * dy_h) * 5.0f);
    bg_r += 0.130f * glow_a;
    bg_g += 0.075f * glow_a;
    bg_b += 0.015f * glow_a;

    blend_over(&r, &g, &b, &a, bg_r, bg_g, bg_b, tile_mask);

    /* Crisp inner bevel border */
    float border_w = px_size > 0.08f ? 0.045f : 0.028f;
    float d_rim = fabsf(d_tile + border_w * 0.65f) - border_w * 0.5f;
    float rim_mask = (1.0f - smoothstep(-aa, aa, d_rim)) * tile_mask;
    float top_hl = clampf(0.65f - 0.45f * y - 0.20f * x, 0.25f, 1.0f);
    blend_over(&r, &g, &b, &a,
               0.19f + 0.14f * top_hl,
               0.31f + 0.20f * top_hl,
               0.44f + 0.24f * top_hl,
               rim_mask * 0.72f);

    /* 2. Geometric "M" dependency graph vertices */
    const float vx[5] = { -0.50f, -0.46f,  0.00f,  0.46f,  0.50f };
    const float vy[5] = {  0.48f, -0.44f,  0.14f, -0.44f,  0.48f };

    /* Subtle secondary cross-link behind main M strokes (suggests dependency mesh) */
    float d_cross = sd_segment(x, y, vx[1], vy[1], vx[3], vy[3]);
    float cross_w = 0.024f;
    float cross_mask = (1.0f - smoothstep(cross_w - aa, cross_w + aa, d_cross)) * tile_mask;
    blend_over(&r, &g, &b, &a, 0.20f, 0.52f, 0.68f, cross_mask * 0.34f);

    /* Main M edges (4 segments) */
    float d_edge = 1e9f;
    for (int i = 0; i < 4; i++) {
        float ds = sd_segment(x, y, vx[i], vy[i], vx[i + 1], vy[i + 1]);
        if (ds < d_edge) d_edge = ds;
    }

    /* Slightly bolder strokes at tiny 16x16 size so it stays unmistakable */
    float stroke = px_size > 0.08f ? 0.105f : 0.084f;

    /* Outer edge bloom */
    float bloom = expf(-(d_edge * d_edge) / (0.042f)) * 0.30f * tile_mask;
    blend_over(&r, &g, &b, &a, 0.14f, 0.78f, 0.96f, bloom);

    /* Dark shadow halo around strokes for crisp depth */
    float shadow_m = (1.0f - smoothstep(stroke + 0.02f - aa, stroke + 0.055f + aa, d_edge)) * tile_mask;
    blend_over(&r, &g, &b, &a, 0.02f, 0.04f, 0.07f, shadow_m * 0.55f);

    /* Bright cyan-teal gradient stroke */
    float edge_m = (1.0f - smoothstep(stroke - aa, stroke + aa, d_edge)) * tile_mask;
    float eg = clampf(0.5f - 0.55f * y, 0.0f, 1.0f);
    float er = 0.12f + 0.18f * eg;
    float egg = 0.68f + 0.24f * eg;
    float eb = 0.88f + 0.10f * eg;
    blend_over(&r, &g, &b, &a, er, egg, eb, edge_m);

    /* Specular centerline along edges */
    float core_w = stroke * 0.36f;
    float core_m = (1.0f - smoothstep(core_w - aa, core_w + aa, d_edge)) * tile_mask;
    blend_over(&r, &g, &b, &a, 0.78f, 0.96f, 1.00f, core_m * 0.45f);

    /* 3. Graph nodes at the 5 M vertices */
    for (int i = 0; i < 5; i++) {
        float dx = x - vx[i], dy = y - vy[i];
        float dn = sqrtf(dx * dx + dy * dy);
        int is_hub = (i == 2);
        float nr = is_hub ? (px_size > 0.08f ? 0.195f : 0.175f)
                          : (px_size > 0.08f ? 0.165f : 0.145f);
        /* Dark collar separating node from stroke */
        float col_m = (1.0f - smoothstep(nr + 0.032f - aa, nr + 0.042f + aa, dn)) * tile_mask;
        blend_over(&r, &g, &b, &a, 0.05f, 0.08f, 0.12f, col_m * 0.90f);

        /* Node outer ring */
        float ring_m = (1.0f - smoothstep(nr - aa, nr + aa, dn)) * tile_mask;
        if (is_hub) {
            /* Warm amber hub node (ManagerC Struct/Data accent) */
            blend_over(&r, &g, &b, &a, 0.98f, 0.67f, 0.12f, ring_m);
            float ir = nr * 0.50f;
            float in_m = (1.0f - smoothstep(ir - aa, ir + aa, dn)) * tile_mask;
            blend_over(&r, &g, &b, &a, 1.00f, 0.94f, 0.72f, in_m);
        } else {
            /* Cyan architectural nodes */
            blend_over(&r, &g, &b, &a, 0.22f, 0.80f, 0.98f, ring_m);
            float ir = nr * 0.48f;
            float in_m = (1.0f - smoothstep(ir - aa, ir + aa, dn)) * tile_mask;
            blend_over(&r, &g, &b, &a, 0.90f, 0.98f, 1.00f, in_m);
        }
    }

    *or_ = clampf(r, 0.0f, 1.0f);
    *og  = clampf(g, 0.0f, 1.0f);
    *ob  = clampf(b, 0.0f, 1.0f);
    *oa  = clampf(a, 0.0f, 1.0f);
}

static unsigned char *render_icon(int size) {
    unsigned char *img = (unsigned char *)calloc((size_t)size * (size_t)size, 4);
    if (!img) { fprintf(stderr, "gen_icon: OOM\n"); exit(1); }
    int ss = (size <= 32) ? 8 : 4;
    float px_size = 2.0f / (float)size;
    float inv_ss = 1.0f / (float)(ss * ss);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float sr = 0.0f, sg = 0.0f, sb = 0.0f, sa = 0.0f;
            for (int sy = 0; sy < ss; sy++) {
                float fy = ((float)y + ((float)sy + 0.5f) / (float)ss) / (float)size * 2.0f - 1.0f;
                for (int sx = 0; sx < ss; sx++) {
                    float fx = ((float)x + ((float)sx + 0.5f) / (float)ss) / (float)size * 2.0f - 1.0f;
                    float pr, pg, pb, pa;
                    eval_icon_sample(fx, fy, px_size, &pr, &pg, &pb, &pa);
                    /* Premultiplied accumulation for clean alpha AA */
                    sr += pr * pa;
                    sg += pg * pa;
                    sb += pb * pa;
                    sa += pa;
                }
            }
            sa *= inv_ss;
            sr *= inv_ss;
            sg *= inv_ss;
            sb *= inv_ss;
            float ur = sa > 1e-6f ? clampf(sr / sa, 0.0f, 1.0f) : 0.0f;
            float ug = sa > 1e-6f ? clampf(sg / sa, 0.0f, 1.0f) : 0.0f;
            float ub = sa > 1e-6f ? clampf(sb / sa, 0.0f, 1.0f) : 0.0f;
            size_t idx = ((size_t)y * (size_t)size + (size_t)x) * 4;
            img[idx + 0] = (unsigned char)(ur * 255.0f + 0.5f);
            img[idx + 1] = (unsigned char)(ug * 255.0f + 0.5f);
            img[idx + 2] = (unsigned char)(ub * 255.0f + 0.5f);
            img[idx + 3] = (unsigned char)(clampf(sa, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
    }
    return img;
}

typedef struct {
    unsigned char *data;
    size_t len, cap;
} MemBuf;

static void mem_write_cb(void *ctx, void *data, int size) {
    MemBuf *m = (MemBuf *)ctx;
    if (size <= 0) return;
    if (m->len + (size_t)size > m->cap) {
        size_t nc = m->cap ? m->cap * 2 : 16384;
        while (nc < m->len + (size_t)size) nc *= 2;
        m->data = (unsigned char *)realloc(m->data, nc);
        if (!m->data) exit(1);
        m->cap = nc;
    }
    memcpy(m->data + m->len, data, (size_t)size);
    m->len += (size_t)size;
}

static void put_u16(FILE *f, uint16_t v) {
    unsigned char b[2] = { (unsigned char)(v & 0xFF), (unsigned char)((v >> 8) & 0xFF) };
    fwrite(b, 1, 2, f);
}

static void put_u32(FILE *f, uint32_t v) {
    unsigned char b[4] = {
        (unsigned char)(v & 0xFF),
        (unsigned char)((v >> 8) & 0xFF),
        (unsigned char)((v >> 16) & 0xFF),
        (unsigned char)((v >> 24) & 0xFF)
    };
    fwrite(b, 1, 4, f);
}

static unsigned char *build_ico_dib(const unsigned char *rgba, int size, size_t *out_len) {
    size_t xor_bytes = (size_t)size * (size_t)size * 4;
    size_t and_stride = (((size_t)size + 31u) / 32u) * 4u;
    size_t and_bytes = and_stride * (size_t)size;
    size_t total = 40 + xor_bytes + and_bytes;
    unsigned char *buf = (unsigned char *)calloc(1, total);
    if (!buf) exit(1);

    /* BITMAPINFOHEADER (40 bytes) */
    uint32_t biSize = 40;
    int32_t  biWidth = size;
    int32_t  biHeight = size * 2; /* XOR + AND */
    uint16_t biPlanes = 1;
    uint16_t biBitCount = 32;
    uint32_t biSizeImage = (uint32_t)(xor_bytes + and_bytes);
    memcpy(buf + 0,  &biSize, 4);
    memcpy(buf + 4,  &biWidth, 4);
    memcpy(buf + 8,  &biHeight, 4);
    memcpy(buf + 12, &biPlanes, 2);
    memcpy(buf + 14, &biBitCount, 2);
    memcpy(buf + 20, &biSizeImage, 4);

    /* Bottom-up BGRA pixels + 1-bit AND mask */
    unsigned char *xor_p = buf + 40;
    unsigned char *and_p = xor_p + xor_bytes;
    for (int y = 0; y < size; y++) {
        int src_y = size - 1 - y;
        for (int x = 0; x < size; x++) {
            const unsigned char *s = rgba + ((size_t)src_y * (size_t)size + (size_t)x) * 4;
            unsigned char *d = xor_p + ((size_t)y * (size_t)size + (size_t)x) * 4;
            d[0] = s[2];
            d[1] = s[1];
            d[2] = s[0];
            d[3] = s[3];
            if (s[3] < 16) {
                and_p[(size_t)y * and_stride + (size_t)(x >> 3)] |= (unsigned char)(0x80u >> (x & 7));
            }
        }
    }
    *out_len = total;
    return buf;
}

int main(void) {
    const int sizes[5] = { 256, 64, 48, 32, 16 };
    unsigned char *imgs[5];
    unsigned char *blobs[5];
    size_t blob_lens[5];

    for (int i = 0; i < 5; i++) {
        imgs[i] = render_icon(sizes[i]);
    }

    /* 1. Write assets/icon/managerc_256.png */
    if (!stbi_write_png("assets/icon/managerc_256.png", 256, 256, 4, imgs[0], 256 * 4)) {
        fprintf(stderr, "gen_icon: failed to write assets/icon/managerc_256.png\n");
        return 1;
    }

    /* 2. Write assets/icon/managerc_64.rgba (for SDL_SetWindowIcon) */
    FILE *rf = fopen("assets/icon/managerc_64.rgba", "wb");
    if (!rf || fwrite(imgs[1], 1, 64 * 64 * 4, rf) != 64 * 64 * 4) {
        fprintf(stderr, "gen_icon: failed to write assets/icon/managerc_64.rgba\n");
        return 1;
    }
    fclose(rf);

    /* 3. Build ICO blobs: 256 as PNG, 64/48/32/16 as 32-bit DIB */
    MemBuf png256 = {0};
    stbi_write_png_to_func(mem_write_cb, &png256, 256, 256, 4, imgs[0], 256 * 4);
    blobs[0] = png256.data;
    blob_lens[0] = png256.len;
    for (int i = 1; i < 5; i++) {
        blobs[i] = build_ico_dib(imgs[i], sizes[i], &blob_lens[i]);
    }

    FILE *f = fopen("assets/icon/managerc.ico", "wb");
    if (!f) {
        fprintf(stderr, "gen_icon: failed to write assets/icon/managerc.ico\n");
        return 1;
    }
    put_u16(f, 0); /* reserved */
    put_u16(f, 1); /* type: icon */
    put_u16(f, 5); /* count */

    uint32_t offset = 6 + 5 * 16;
    for (int i = 0; i < 5; i++) {
        unsigned char wh = (sizes[i] >= 256) ? 0 : (unsigned char)sizes[i];
        fputc(wh, f);
        fputc(wh, f);
        fputc(0, f);  /* color count */
        fputc(0, f);  /* reserved */
        put_u16(f, 1);  /* planes */
        put_u16(f, 32); /* bpp */
        put_u32(f, (uint32_t)blob_lens[i]);
        put_u32(f, offset);
        offset += (uint32_t)blob_lens[i];
    }
    for (int i = 0; i < 5; i++) {
        fwrite(blobs[i], 1, blob_lens[i], f);
        free(blobs[i]);
        free(imgs[i]);
    }
    fclose(f);

    printf("gen_icon: generated managerc_256.png, managerc_64.rgba, managerc.ico (%u bytes)\n", offset);
    return 0;
}
