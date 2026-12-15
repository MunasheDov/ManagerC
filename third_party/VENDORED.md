# Vendored dependencies

## Marshall (`marshal/`)
Copied 2026-12-12 from sibling project `FastC_DevTest/third_party/unravel`
(Eskil Steenberg's Marshall — see license header in `marshal/marshal.h`).
File set = exactly what FastC's Makefile builds into `libunravel.a`:
`marshal_*.c` minus test/demo/deprecated/old/generated/main/micro/orderd,
plus `marshal_generated_{convert,convert2,access_api}.c`,
`marshal_code_gen_test.c`, `f_text.c`, and the headers
`marshal.h`, `marshal_internal.h`, `marshal_transform_internal.h`,
`marshal_generated.h`, `marshal_generated_access_api.h`, `dependable_c.h`, `forge.h`.

Local fix: `marshal_pack_struct.c` consults the built-in type shift table only for IDs below `MARSHAL_TYPE_CUSTOM_ID_START`. Custom IDs (e.g. 72) were indexing past 64 entries while writing the packet fixture under UBSan.

## libclang header (`clang-c/Index.h`)
Official LLVM `clang/include/clang-c/Index.h`, branch `release/14.x`
(https://raw.githubusercontent.com/llvm/llvm-project/release/14.x/clang/include/clang-c/Index.h),
vendored so builds work when only the runtime `libclang.so.1` is installed without
`libclang-14-dev`. Linking uses `-lclang` (found under `/usr/lib/llvm-14/lib/`).

## Dear ImGui (`imgui/`)
Official Dear ImGui `v1.91.8` (MIT license, https://github.com/ocornut/imgui),
including core sources (`imgui.cpp`, `imgui_draw.cpp`, `imgui_tables.cpp`,
`imgui_widgets.cpp`) and SDL2 + OpenGL3 backends (`backends/imgui_impl_sdl2.cpp`,
`backends/imgui_impl_opengl3.cpp`). Used by `src/viewer/` for hardware-accelerated
canvas rendering, multi-size baked TTF typography, inspector panels, and modals.

## stb (`stb/`)
Public-domain stb single-header libraries copied from sibling project
`FastC_DevTest/third_party/stb`:
- `stb_image_write.h`: Used by `src/viewer/main.cpp` for OpenGL PNG screenshot
  capture during `--script` visual verification runs.
- `stb_truetype.h`: Kept for reference / tooling compatibility.
