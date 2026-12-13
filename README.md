# ManagerC — C Codebase Introspection & Spatial Prompting

Native, zero-token C/C++ codebase X-ray and spatial prompt compiler based on
[docs/c_codebase_introspection_spatial_prompting_design_doc.md](docs/c_codebase_introspection_spatial_prompting_design_doc.md).
`introspect` parses C/C++ translation units with `libclang` into a compact binary
`codebase_index.marshal` (Eskil Steenberg's Marshall format — see
[third_party/VENDORED.md](third_party/VENDORED.md)); `viewer` renders an interactive,
GPU-accelerated spatial canvas with Dear ImGui + SDL2/OpenGL3 and packs spatial
annotations into token-lean Markdown prompts.

## Build

```sh
make            # bin/introspect, bin/viewer, bin/mc_dump, bin/diff_contracts
make test       # introspect samples/packet_demo + mc_dump + viewer headless check
```

Needs: `clang`/`gcc`/`g++`, `libclang` runtime (`/usr/lib/llvm-14/lib/libclang.so.1`;
headers are vendored in `third_party/clang-c/`), SDL2 (`pkg-config sdl2`), and OpenGL (`-lGL`).
Dear ImGui (`v1.91.8`), Marshall, and `stb` headers are vendored in `third_party/`.

## Use

```sh
# Open a project directory directly (auto-indexes via compile_commands.json or recursive C/C++ scan):
./bin/viewer /path/to/c_project

# Open an existing .marshal index (or launch with no args to open the project picker):
./bin/viewer codebase_index.marshal [--diff contracts.diff] [--script test.script]

# Index manually from compile_commands.json or explicit source files:
./bin/introspect <path/to/compile_commands.json> codebase_index.marshal [--src-root DIR]
./bin/introspect --files a.c b.c --out codebase_index.marshal [--src-root DIR] [-I...]

# Inspect an index or diff two snapshots from the CLI:
./bin/mc_dump codebase_index.marshal [--fn NAME]
./bin/diff_contracts old.marshal new.marshal [--out diff.txt]
```

## Viewer Features

- **Unified Continuous World-Space Zoom:** One continuous coordinate space from macro
  overview (`<30%`, clean file/struct summary cards) to mid-level structure cards (`30%–55%`)
  to full detail (`>=55%`), anchored smoothly under the mouse cursor.
- **Two Composable Views (`1` / `2`):**
  - **File / TU View:** Files grouped with `#include` headers, multi-column structs on a
    top shelf, and functions masonry-packed below by LOC.
  - **Struct Primacy View:** Structs as primary containers with their mutating/reading
    functions clustered directly underneath, plus per-file standalone utility buckets.
- **Full-Field Struct Memory Cards:** Structs sized by byte size (auto-formatted `B`/`KB`)
  with a top memory-layout ribbon and automatic 1/2/3-column field tables displaying every
  field offset, size, and alignment padding hole at LOD 2 with zero truncation.
- **Inline Real C Source & Inspector:** Zooming into a function card reveals its real C
  body inline; clicking any node opens its live C source, callers/callees, struct readers/mutators,
  and field table in the Inspector panel.
- **Build Target Filtering:** Automatically parses the project's `Makefile` (falling back
  to `main()` call-graph reachability) to populate a **Target** dropdown that dims or hides
  files, structs, and functions excluded from the selected build target.
- **Signal Highlighting & Noise Controls:** Entry points (green), I/O gateways (amber),
  single-use static helper structs (muted slate-violet), unused `static` functions & unused
  structs (dimmed), multi-thread mutation hazard detection, `Hide unused` / `Hide static` /
  `All Edges` toggles, and calm unselected default canvas.
- **Prospero-Style Open Dialog & Recent Projects (`Ctrl+O`):** Keyboard-first modal path
  picker with live directory completion, ranked case-insensitive substring matching,
  character-level highlight, `Tab`/`Up`/`Down`/`Enter`/`Esc` navigation, and a persistent
  Recent Projects list saved to `~/.config/managerc/recent.txt` (also accessible from the
  toolbar **Recent** menu).
- **Spatial Prompt Compiler (`Pack & Copy` / `Ctrl+C`):** Annotate structs, fields, or
  functions, compute shortest paths (`Shift+Click`), rank related context via Personalized
  PageRank, and copy crisp deduplicated Markdown + C slices directly via SDL clipboard.
- **Sticky Pins & Contract Diff Overlay:** Save/load node positions and pins in
  `pins.marshal` (with orphaned-pin detection), and overlay structural diffs from
  `diff_contracts` (`--diff`).
- **Scripted Visual Verification (`--script`):** Play line-separated camera/UI/target/dialog
  commands, dump structured state (`dump_state`), and export OpenGL PNG screenshots.

## Architecture

- `include/schema.h`, `include/core.h`, `src/core.c`: Marshall binary schema (`Index v2`),
  loader/writer, Personalized PageRank, and `core_pack_prompt()` Markdown compiler.
- `src/introspect.c`: `libclang` AST indexer (structs, field offsets/sizes/padding,
  USR-merged functions, CALL/READ/MUTATE/INIT/DESTROY/INDIRECT/CALLBACK edges, source
  rows, and Louvain file clustering).
- `src/viewer/`: Modular C++17 Dear ImGui + SDL2/OpenGL3 viewer (`main.cpp`,
  `viewer_state.h`, `graph_layout.cpp`, `canvas.cpp`, `panels.cpp`, `targets.cpp`,
  `pins.cpp`, `file_dialog.cpp`).
- `src/mc_dump.c`, `src/diff_contracts.c`: Headless CLI index inspector and 4-event
  architectural contract differ.
