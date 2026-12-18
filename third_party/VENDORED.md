# Vendored dependencies

## libclang header (`clang-c/Index.h`)
Official LLVM `clang/include/clang-c/Index.h`, branch `release/14.x`
(https://raw.githubusercontent.com/llvm/llvm-project/release/14.x/clang/include/clang-c/Index.h),
vendored so builds work when only the runtime `libclang.so.1` is installed without
`libclang-14-dev`.

## Dear ImGui (`imgui/`)
Official Dear ImGui `v1.91.8` (MIT license, https://github.com/ocornut/imgui),
including core sources (`imgui.cpp`, `imgui_draw.cpp`, `imgui_tables.cpp`,
`imgui_widgets.cpp`), SDL2 + OpenGL3 backends (`backends/imgui_impl_sdl2.cpp`,
`backends/imgui_impl_opengl3.cpp`), and the FreeType font builder
(`misc/freetype/imgui_freetype.h`, `misc/freetype/imgui_freetype.cpp`). Used by
`src/viewer/` for hardware-accelerated canvas rendering, hinted TrueType
typography, inspector panels, and modals.

## Bundled Fonts (`assets/fonts/`)
Embedded into the `ManagerC` binary at build time so Linux and Windows builds
share crisp, consistent hinted TrueType typography:
- `Roboto-Regular.ttf` (Apache License 2.0, Google Fonts)
- `JetBrainsMono-Regular.ttf` (SIL Open Font License 1.1, JetBrains)

## stb (`stb/`)
Public-domain stb single-header library:
- `stb_image_write.h`: Used by `src/viewer/main.cpp` for OpenGL PNG screenshot
  capture during `--script` visual verification runs.

## Spall (`spall.h`)
Public-domain binary tracing header (https://github.com/colrdavidson/spall) used
by `src/mc_prof.c` and `src/mc_prof_dump.c`.
