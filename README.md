# ManagerC — C Codebase Introspection & Spatial Prompting

Native, zero-token codebase X-ray per
[docs/c_codebase_introspection_spatial_prompting_design_doc.md](docs/c_codebase_introspection_spatial_prompting_design_doc.md):
libclang-based `introspect` writes `codebase_index.marshal`; a lean
SDL2 `viewer` renders the struct-centric graph and packs click
annotations into a clipboard-ready Markdown prompt. All interchange is
Eskil Steenberg's Marshall binary (vendored, see
[third_party/VENDORED.md](third_party/VENDORED.md)).

## Build

    make            # bin/introspect, bin/viewer, bin/mc_dump
    make test       # introspect samples/packet_demo + dump checks

Needs: clang + libclang 14 runtime (`/usr/lib/llvm-14/lib/libclang.so.1`;
headers are vendored in `third_party/clang-c/`), SDL2 (`pkg-config sdl2`).

## Use

    # From a build dir with compile_commands.json:
    ./bin/introspect <path/to/compile_commands.json> codebase_index.marshal
    # Or ad-hoc files:
    ./bin/introspect --files a.c b.c --out codebase_index.marshal [--src-root DIR] [--cluster-resolution G] [--no-cluster]

    ./bin/mc_dump codebase_index.marshal [--fn NAME]
    ./bin/viewer codebase_index.marshal   # click inspect, N annotate, Ctrl+C pack

## Phase 1 status

Done: vendored Marshall + libclang headers; `introspect` (structs/fields
with offsets+sizes, functions decl/def merged by USR, CALL/READ/MUTATE/
INDIRECT/CALLBACK edges from body walks, port-row source lines with
`?`/`↻` context, assert rows); `viewer` (deterministic struct-centric
layout, L1/L2/L3 zoom labels, click/drag/pan/zoom, annotate + Pack &
Copy via `core_pack_prompt`); `mc_dump` headless audit tool;
`samples/packet_demo` fixture with `make test` checks.

Not yet (Phase 2/3 per design doc): `diff_contracts` + 4-event diff
overlay, Louvain subsystems + thread/process boundary colouring,
`pins.marshal` UI pinning (forbidden edges, Sync/Channel boundaries,
orphaned-pin rebind), compound-assign READ+MUTATE refinement, OUT-edge
out-param analysis, Personalized PageRank context ranking (1-hop
neighbours ship), multi-config platform merging.

### Known Phase-1 limits

- Marshal TEXT buffers cap at 256 bytes in this build: paths, signatures
  and evidence lines truncate at 256 (C-side twins keep room for more).
- `assert(x)` shows as a CALL edge to `assert`; port rows mark it ASSERT.
- System headers (`/usr/include`, clang's own) are excluded from the index.
- Function-pointer *calls* (`panel->draw(...)`) record a CALLBACK edge to
  the field; target resolution needs points-to analysis (Phase 2).
- Louvain runs on the file graph (CALL=1 READ=1 MUTATE=3 INIT/DESTROY=2);
  gamma auto-sweeps 1..3 for 2..8 communities (override with
  `--cluster-resolution G`, disable with `--no-cluster`).
- Index v1 files load unchanged (viewer falls back to per-file wells).
