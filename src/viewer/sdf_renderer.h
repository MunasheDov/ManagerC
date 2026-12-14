#ifndef MANAGERC_SDF_RENDERER_H
#define MANAGERC_SDF_RENDERER_H

#include "imgui.h"
#include <cstdint>

/*
 * Instanced OpenGL 3.3 Core Signed Distance Field (SDF) Rounded-Rectangle Renderer.
 * - Single 2-triangle quad per card (glDrawArraysInstanced)
 * - Analytic AA rounded corners, crisp borders, and clipped left/top/right accent stripes
 * - Integrates cleanly into Dear ImGui's ImDrawList at exact Z-order via AddCallback().
 */

struct SdfRectInstance {
    float x0, y0, x1, y1;      /* screen-space rect in ImGui coordinates */
    uint32_t fill_col;         /* IM_COL32 (ABGR) */
    uint32_t border_col;       /* IM_COL32 (ABGR) */
    uint32_t left_col;         /* IM_COL32 (ABGR) left language stripe */
    uint32_t top_col;          /* IM_COL32 (ABGR) top role bar */
    uint32_t right_col;        /* IM_COL32 (ABGR) right MOD stripe */
    float radius;              /* corner radius (px) */
    float border_px;           /* border thickness (px) */
    float left_px;             /* left accent stripe width (px) */
    float top_px;              /* top accent bar height (px) */
    float right_px;            /* right accent stripe width (px) */
};

/* Lifecycle (called after GL context creation / before shutdown) */
bool sdf_renderer_init();
void sdf_renderer_shutdown();
bool sdf_renderer_available();

/* Per-frame API */
void sdf_begin_frame(float display_w, float display_h);
void sdf_push_rect(const SdfRectInstance &r);
void sdf_flush_batch(ImDrawList *dl, ImVec2 clip_min, ImVec2 clip_max);

/* Stats for Profiler HUD */
int sdf_last_frame_rects();
int sdf_last_frame_batches();

#endif /* MANAGERC_SDF_RENDERER_H */
