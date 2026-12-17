#include "sdf_renderer.h"
#include "imgui_impl_opengl3_loader.h"
#include <SDL.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

#ifndef GL_TRIANGLE_STRIP
#define GL_TRIANGLE_STRIP 0x0005
#endif

typedef void (APIENTRY *PFN_glUniform2f)(GLint, GLfloat, GLfloat);
typedef void (APIENTRY *PFN_glDrawArraysInstanced)(GLenum, GLint, GLsizei, GLsizei);
typedef void (APIENTRY *PFN_glVertexAttribDivisor)(GLuint, GLuint);

static PFN_glUniform2f           s_glUniform2f = nullptr;
static PFN_glDrawArraysInstanced s_glDrawArraysInstanced = nullptr;
static PFN_glVertexAttribDivisor s_glVertexAttribDivisor = nullptr;

namespace {

struct SdfBatch {
    int offset = 0;
    int count = 0;
    float clip_x0 = 0.0f, clip_y0 = 0.0f, clip_x1 = 0.0f, clip_y1 = 0.0f;
};

struct SdfState {
    bool initialized = false;
    bool ok = false;
    GLuint prog = 0;
    GLuint vao = 0;
    GLuint vbo = 0;
    GLint u_viewport = -1;
    size_t vbo_cap = 0;

    float disp_w = 1280.0f;
    float disp_h = 800.0f;
    bool uploaded_this_frame = false;

    std::vector<SdfRectInstance> rects;
    std::vector<SdfBatch> batches;
    int batch_start = 0;

    int prev_rects = 0;
    int prev_batches = 0;
};

SdfState g_sdf;

static const char *k_vert_src = R"GLSL(#version 330 core
layout(location = 0) in vec4 a_rect;       // x0, y0, x1, y1
layout(location = 1) in vec4 a_fill;       // normalized RGBA
layout(location = 2) in vec4 a_border;     // normalized RGBA
layout(location = 3) in vec4 a_left_col;   // normalized RGBA
layout(location = 4) in vec4 a_top_col;    // normalized RGBA
layout(location = 5) in vec4 a_right_col;  // normalized RGBA
layout(location = 6) in vec4 a_params0;    // radius, border_px, left_px, top_px
layout(location = 7) in float a_right_px;  // right_px

uniform vec2 u_viewport;

out vec2 v_pos;        // pixel pos relative to rect center
out vec2 v_half_sz;    // rect half-size in px
out vec4 v_fill;
out vec4 v_border;
out vec4 v_left_col;
out vec4 v_top_col;
out vec4 v_right_col;
out vec4 v_params0;
out float v_right_px;

void main() {
    // 4-vertex triangle strip covering rect + 1.5px AA pad
    vec2 corner = vec2((gl_VertexID & 1) != 0 ? 1.0 : 0.0,
                       (gl_VertexID & 2) != 0 ? 1.0 : 0.0);
    vec2 p0 = a_rect.xy - vec2(1.5);
    vec2 p1 = a_rect.zw + vec2(1.5);
    vec2 px = mix(p0, p1, corner);

    vec2 center = 0.5 * (a_rect.xy + a_rect.zw);
    v_half_sz = max(vec2(0.5), 0.5 * (a_rect.zw - a_rect.xy));
    v_pos = px - center;

    v_fill = a_fill;
    v_border = a_border;
    v_left_col = a_left_col;
    v_top_col = a_top_col;
    v_right_col = a_right_col;
    v_params0 = a_params0;
    v_right_px = a_right_px;

    vec2 ndc = (px / u_viewport) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)GLSL";

static const char *k_frag_src = R"GLSL(#version 330 core
in vec2 v_pos;
in vec2 v_half_sz;
in vec4 v_fill;
in vec4 v_border;
in vec4 v_left_col;
in vec4 v_top_col;
in vec4 v_right_col;
in vec4 v_params0;    // radius, border_px, left_px, top_px
in float v_right_px;

out vec4 o_col;

float sd_rounded_box(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + vec2(r);
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

void main() {
    float r = clamp(v_params0.x, 0.0, min(v_half_sz.x, v_half_sz.y));
    float border_px = v_params0.y;
    float left_px   = v_params0.z;
    float top_px    = v_params0.w;

    float d = sd_rounded_box(v_pos, v_half_sz, r);
    // Analytic 1-physical-pixel AA coverage (automatically crisp at 1x and HiDPI 2x)
    float aa = max(0.25, abs(dFdx(v_pos.x)));
    float outer_cov = clamp(0.5 - d / aa, 0.0, 1.0);
    if (outer_cov <= 0.001) discard;

    // Base fill + clipped inner accent stripes
    vec4 inner = v_fill;
    if (top_px > 0.0) {
        float t = clamp((top_px - (v_pos.y + v_half_sz.y)) / aa, 0.0, 1.0);
        inner = mix(inner, v_top_col, t * v_top_col.a);
    }
    if (left_px > 0.0) {
        float t = clamp((left_px - (v_pos.x + v_half_sz.x)) / aa, 0.0, 1.0);
        inner = mix(inner, v_left_col, t * v_left_col.a);
    }
    if (v_right_px > 0.0) {
        float t = clamp((v_right_px - (v_half_sz.x - v_pos.x)) / aa, 0.0, 1.0);
        inner = mix(inner, v_right_col, t * v_right_col.a);
    }

    // Crisp analytic inner border
    vec4 col = inner;
    if (border_px > 0.0 && v_border.a > 0.001) {
        float b_cov = clamp((d + border_px) / aa + 0.5, 0.0, 1.0);
        col = mix(inner, v_border, b_cov * v_border.a);
    }

    o_col = vec4(col.rgb, col.a * outer_cov);
}
)GLSL";

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        fprintf(stderr, "sdf_renderer: shader compile failed: %s\n", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static void sdf_draw_callback(const ImDrawList * /*parent_list*/, const ImDrawCmd *cmd) {
    if (!g_sdf.ok || !cmd || !cmd->UserCallbackData) return;
    size_t batch_idx = (size_t)(uintptr_t)cmd->UserCallbackData - 1;
    if (batch_idx >= g_sdf.batches.size()) return;
    const SdfBatch &b = g_sdf.batches[batch_idx];
    if (b.count <= 0) return;

    /* Upload all rects for this frame once on the first batch callback */
    if (!g_sdf.uploaded_this_frame && !g_sdf.rects.empty()) {
        glBindBuffer(GL_ARRAY_BUFFER, g_sdf.vbo);
        size_t bytes = g_sdf.rects.size() * sizeof(SdfRectInstance);
        if (bytes > g_sdf.vbo_cap) {
            g_sdf.vbo_cap = std::max(bytes, g_sdf.vbo_cap * 2 + 65536);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)g_sdf.vbo_cap, nullptr, GL_STREAM_DRAW);
        }
        glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)bytes, g_sdf.rects.data());
        g_sdf.uploaded_this_frame = true;
    }

    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_SCISSOR_TEST);

    ImDrawData *dd = ImGui::GetDrawData();
    float fb_scale_x = dd ? dd->FramebufferScale.x : 1.0f;
    float fb_scale_y = dd ? dd->FramebufferScale.y : 1.0f;
    float disp_x = dd ? dd->DisplayPos.x : 0.0f;
    float disp_y = dd ? dd->DisplayPos.y : 0.0f;
    int fb_h = (int)(g_sdf.disp_h * fb_scale_y);

    int sx0 = std::max(0, (int)((b.clip_x0 - disp_x) * fb_scale_x));
    int sy0 = std::max(0, (int)((b.clip_y0 - disp_y) * fb_scale_y));
    int sx1 = std::max(sx0, (int)((b.clip_x1 - disp_x) * fb_scale_x));
    int sy1 = std::max(sy0, (int)((b.clip_y1 - disp_y) * fb_scale_y));
    glScissor(sx0, fb_h - sy1, sx1 - sx0, sy1 - sy0);

    glUseProgram(g_sdf.prog);
    s_glUniform2f(g_sdf.u_viewport, g_sdf.disp_w, g_sdf.disp_h);
    glBindVertexArray(g_sdf.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_sdf.vbo);

    /* Point instanced attributes at batch offset */
    const size_t stride = sizeof(SdfRectInstance);
    const uintptr_t base = (uintptr_t)b.offset * stride;
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, (GLsizei)stride, (const void *)(base + offsetof(SdfRectInstance, x0)));
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, (GLsizei)stride, (const void *)(base + offsetof(SdfRectInstance, fill_col)));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, (GLsizei)stride, (const void *)(base + offsetof(SdfRectInstance, border_col)));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, (GLsizei)stride, (const void *)(base + offsetof(SdfRectInstance, left_col)));
    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, (GLsizei)stride, (const void *)(base + offsetof(SdfRectInstance, top_col)));
    glVertexAttribPointer(5, 4, GL_UNSIGNED_BYTE, GL_TRUE, (GLsizei)stride, (const void *)(base + offsetof(SdfRectInstance, right_col)));
    glVertexAttribPointer(6, 4, GL_FLOAT, GL_FALSE, (GLsizei)stride, (const void *)(base + offsetof(SdfRectInstance, radius)));
    glVertexAttribPointer(7, 1, GL_FLOAT, GL_FALSE, (GLsizei)stride, (const void *)(base + offsetof(SdfRectInstance, right_px)));

    s_glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, b.count);

    glBindVertexArray(0);
    glUseProgram(0);
}

} /* anonymous namespace */

bool sdf_renderer_init() {
    if (g_sdf.initialized) return g_sdf.ok;
    g_sdf.initialized = true;

    s_glUniform2f           = (PFN_glUniform2f)SDL_GL_GetProcAddress("glUniform2f");
    s_glDrawArraysInstanced = (PFN_glDrawArraysInstanced)SDL_GL_GetProcAddress("glDrawArraysInstanced");
    s_glVertexAttribDivisor = (PFN_glVertexAttribDivisor)SDL_GL_GetProcAddress("glVertexAttribDivisor");
    if (!s_glUniform2f || !s_glDrawArraysInstanced || !s_glVertexAttribDivisor) {
        fprintf(stderr, "sdf_renderer: required GL 3.3 instancing entry points unavailable\n");
        return false;
    }

    GLuint vs = compile_shader(GL_VERTEX_SHADER, k_vert_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, k_frag_src);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }

    g_sdf.prog = glCreateProgram();
    glAttachShader(g_sdf.prog, vs);
    glAttachShader(g_sdf.prog, fs);
    glLinkProgram(g_sdf.prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = 0;
    glGetProgramiv(g_sdf.prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(g_sdf.prog, sizeof(log), nullptr, log);
        fprintf(stderr, "sdf_renderer: program link failed: %s\n", log);
        glDeleteProgram(g_sdf.prog);
        g_sdf.prog = 0;
        return false;
    }

    g_sdf.u_viewport = glGetUniformLocation(g_sdf.prog, "u_viewport");
    glGenVertexArrays(1, &g_sdf.vao);
    glGenBuffers(1, &g_sdf.vbo);

    glBindVertexArray(g_sdf.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_sdf.vbo);
    for (GLuint loc = 0; loc <= 7; loc++) {
        glEnableVertexAttribArray(loc);
        s_glVertexAttribDivisor(loc, 1);
    }
    glBindVertexArray(0);

    g_sdf.ok = true;
    return true;
}

void sdf_renderer_shutdown() {
    if (!g_sdf.initialized) return;
    if (g_sdf.vbo) glDeleteBuffers(1, &g_sdf.vbo);
    if (g_sdf.vao) glDeleteVertexArrays(1, &g_sdf.vao);
    if (g_sdf.prog) glDeleteProgram(g_sdf.prog);
    g_sdf = SdfState{};
}

bool sdf_renderer_available() {
    return g_sdf.ok;
}

void sdf_begin_frame(float display_w, float display_h) {
    g_sdf.prev_rects = (int)g_sdf.rects.size();
    g_sdf.prev_batches = (int)g_sdf.batches.size();
    g_sdf.disp_w = display_w > 1.0f ? display_w : 1280.0f;
    g_sdf.disp_h = display_h > 1.0f ? display_h : 800.0f;
    g_sdf.rects.clear();
    g_sdf.batches.clear();
    g_sdf.batch_start = 0;
    g_sdf.uploaded_this_frame = false;
}

void sdf_push_rect(const SdfRectInstance &r) {
    g_sdf.rects.push_back(r);
}

void sdf_flush_batch(ImDrawList *dl, ImVec2 clip_min, ImVec2 clip_max) {
    int count = (int)g_sdf.rects.size() - g_sdf.batch_start;
    if (count <= 0 || !dl || !g_sdf.ok) {
        g_sdf.batch_start = (int)g_sdf.rects.size();
        return;
    }
    SdfBatch b;
    b.offset = g_sdf.batch_start;
    b.count = count;
    b.clip_x0 = clip_min.x;
    b.clip_y0 = clip_min.y;
    b.clip_x1 = clip_max.x;
    b.clip_y1 = clip_max.y;
    g_sdf.batches.push_back(b);
    g_sdf.batch_start = (int)g_sdf.rects.size();

    dl->AddCallback(sdf_draw_callback, (void *)(uintptr_t)g_sdf.batches.size());
    dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
}

int sdf_last_frame_rects()   { return g_sdf.prev_rects; }
int sdf_last_frame_batches() { return g_sdf.prev_batches; }
