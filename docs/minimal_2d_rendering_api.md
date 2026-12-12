# Minimal 2D Rendering API

A small, data-oriented 2D rendering surface designed for a hot-reloadable C platform. It collapses dozens of shape functions into five core primitives and minimal render state, keeping the `HostAPI` small and backend-agnostic.

---

## 1. Uber-Rect (SDF Quad)

A single instanced quad evaluated with a Signed Distance Field (SDF) in the fragment shader or software rasterizer.

```c
typedef struct {
    float x, y, w, h;
    float u0, v0, u1, v1;    /* UV rect (ignored if tex == 0) */
    uint32_t color[4];       /* per-corner colors (enables gradients) */
    float corner_radius;     /* w/2 == h/2 produces an AA circle */
    float border_thickness;  /* 0 = filled, >0 = outline or ring */
    float edge_softness;     /* 1.0 = AA, larger = drop shadow / glow */
    uint32_t tex;            /* 0 = built-in 1x1 white texture */
} DrawRect;
```

- **Replaces:** `draw_rect`, `draw_rect_lines`, `draw_rounded_rect`, `draw_circle`, `draw_circle_lines`, `draw_ring`, `draw_texture`, `draw_sprite`, `draw_glyph`, and `draw_shadow`.
- **Properties:** Resolution-independent anti-aliasing with no tessellation; zero-initializing the struct and setting `x, y, w, h` + `color` draws a solid rectangle.

---

## 2. Thick Lines & Curves

- **Lines (`draw_line`):** An SDF capsule (`p0, p1, thickness, color`). Avoids `GL_LINES` driver limits and provides arbitrary thickness, anti-aliasing, and round caps.
- **Curves:** Either flatten Béziers into line segments on the frame arena, or add one analytical Quadratic Bézier SDF primitive (`p0, p1, p2, thickness, color`) and split cubics into 2–4 quadratics on the CPU.

---

## 3. Triangle Buffers

An escape hatch for arbitrary 2D geometry (polygons, pie wedges, ribbon trails, custom meshes).

```c
typedef struct {
    float x, y;
    float u, v;
    uint32_t color;
} Vertex;

void draw_triangles(const Vertex *verts, int vert_count,
                    const uint32_t *indices, int idx_count,
                    uint32_t tex);
```

Uses the same `tex == 0` (1x1 white) convention so untextured and textured meshes share one path.

---

## 4. Textures & Direct Pixel Blitting

Unifies textures, CPU framebuffer editing, and `StretchDIBits`-style blits without exposing a raw GPU framebuffer pointer.

```c
uint32_t tex_create(int w, int h, const void *rgba_or_null, TexFlags flags);
void     tex_update(uint32_t tex, int x, int y, int w, int h, const void *rgba);
void     tex_destroy(uint32_t tex);
```

- **Flags:** Nearest or linear filtering.
- **Direct pixel buffers:** Maintain a CPU `uint32_t *pixels` buffer in app memory, upload via `tex_update`, and draw via `DrawRect`. On a software backend this fast-paths to a direct blit; on a GPU backend it is a single sub-image upload and textured quad.

---

## 5. Render State

- **Clipping:** `push_clip(Rect)` / `pop_clip()` for UI and scroll views.
- **Transform:** `set_transform(Mat3)` (or a camera struct with position, zoom, and rotation).
- **Blend Mode:** `ALPHA` (default), `PREMULTIPLIED`, and `ADDITIVE`.
- **Clear:** `clear(uint32_t color)`.

---

## API Surface Summary

| Category | Calls | Covers |
|---|---|---|
| **Shapes & Sprites** | `draw_rect(DrawRect)` | Rects, rounded rects, circles, rings, outlines, shadows, sprites, glyphs |
| **Strokes** | `draw_line`, *(optional)* `draw_bezier_q` | Thick AA lines, capsules, curves, graphs |
| **Geometry** | `draw_triangles` | Arbitrary polygons, custom 2D meshes, rotated/skewed quads |
| **Textures & Blits** | `tex_create`, `tex_update`, `tex_destroy` | Images, font atlases, CPU framebuffers, scaled blits |
| **State** | `push_clip`, `pop_clip`, `set_transform`, `set_blend`, `clear` | UI clipping, cameras, blending |

---

## Fit for a Hot-Reload Platform

- **Small `HostAPI`:** ~10–12 functions total, minimizing surface area and cognitive load.
- **Backend-agnostic:** Supports a software rasterizer and a single-shader GPU backend (OpenGL/D3D11/WebGL) behind the same C interface.
- **Inspectable:** Commands are flat structs in a per-frame list, making headless layout and draw-list audits straightforward.