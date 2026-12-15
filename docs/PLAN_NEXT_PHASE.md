# ManagerC — Next-Phase Roadmap

> **Goal:** Shrink and simplify the codebase first, eliminate confusing modes and UI clutter with a Prospero-inspired overhaul and Tufte visual clarity, make graph analysis and structural diffing 100% trustworthy, unlock huge-codebase and third-party dependency usability for Ramshackle, silo native Linux/Windows platform and rendering layers, and close the live agent supervision loop.
>
> **Aligned with:** [Design Doc](c_codebase_introspection_spatial_prompting_design_doc.md), [Tech Debt Refactor Plan](PLAN_TECH_DEBT_REFACTOR.md), [Unity/C# Roadmap](PLAN_UNITY_CSHARP.md), Prospero (`theme.cpp`, `ui.cpp`, `sidebar.cpp`, `config.cpp`), **RAD Debugger (`raddbg`)** (`TCTX` dual scratch arenas, `LaneCtx` + `Barrier`, `mc_anim` keyed animation table, single `McCmdSpec` command table, `DR_Bucket` deferred draw buckets, embedded icon font, flat POD `RDI`-style tables, opaque sync handles, `GuardedRing`, `stale_out` async queries, `R_Rect2DInst`), **rxi's Simple Undo System** (data-generic diff-snapshot ring buffer, zero Command Pattern), Casey Muratori's **Semantic Compression** & **Designing Reusable Components**, and Edward Tufte's **The Visual Display of Quantitative Information**.

---

## Mandatory Engineering Invariants & Milestone Gate

1. **Semantic Compression First:** Delete dead/redundant modes (`Codepath`, duplicate `Structs`/`Classes` split) and compress real duplication before adding new abstractions. Target shrinking first-party LOC (`21,813` today) while adding capability.
2. **Low Coupling & Single-Source Retention:** One source of truth per concept (no mirrored scene graphs, no duplicate note stores; Unity `.asmdef` & `UnityEvent` map onto existing `ClusterHull` and `EDGE_CALLBACK` primitives with zero Unity-specific branches in `canvas.cpp`).
3. **Caller-Owned Flow Control & Zero UI-Thread Blocking:** `SDL_WaitEventTimeout` owns the loop; zero `popen()`, `system()`, `.join()`, or synchronous `git`/filesystem scans on the UI thread.
4. **Zero Compiler Warnings** (`-Wall -Wextra -Wno-unused-parameter -fno-exceptions -fno-rtti -fno-threadsafe-statics`) and **Refterm Cache Rule** (cache only at slow external API boundaries like `libclang`/`git`).
5. **Milestone Gate (Automated Runtime UI Linter + Stdio Tour Suite + Emery Berger Rigor):**
   - **Hard-Blocking Post-Build Gate (`make test` / `make gate` — exits non-zero on any failure):**
     1. Clean build with **0 compiler warnings** (`-Wall -Wextra -Wno-unused-parameter`).
     2. All multi-frontend, `diff_contracts`, and ASan/UBSan (`make test-stress`) fixtures pass with exact expected graph assertions (`unused` / `MT` / edges).
     3. **Scripted Stdio UI Tour Suite (`tests/tours/*.tour`) + Runtime Layout Linter (`--stdio --lint-strict`):** Post-build launch feeds deterministic stdio scripts into `bin/viewer` driving every view (`Architecture`, `Types`, `Activity`), every lens, continuous zoom sweeps (`0.05x → 1.0x`), timeline scrubbing/stepping, hover/click/right-click interactions, Inspector/Settings/Command Palette toggles, and undo/redo — running the **Runtime Layout Linter** (pure CPU `McDrawBucket` + `ImFont` AABB invariant checker, zero window flicker) on every step and failing the build if `card_overlaps > 0`, `label_overlaps > 0`, `label_overflows > 0`, or headless `frame_ms > 50`.
   - **Soft Warnings & Benchmarks (`scripts/bench_gate.py` / `make bench`):**
     - Report title-truncation ratio at readable zoom (`>= 25%`) and `mc_dump --audit` on real repos without false-positive blocking.
     - Run **1 warmup + 5 measured runs** on ManagerC + Ramshackle, recording **median + IQR spread**, **peak RSS**, and **`perf stat` retired instructions** (immune to CPU turbo/cache-aliasing noise) into [perf_history.txt](perf_history.txt) with a regression verdict.
     - Keep **Spall** (`make prof` / `mc_prof_dump`) for always-on UI frame-spike inspection, and use optional **`make prof-coz`** (`coz` causal profiler with `COZ_PROGRESS` points per TU in `introspect.c` and per frame/layout in `viewer`) when optimizing multi-threaded critical paths. Stay on `-O2`. Commit after each milestone.

---

## Phase 0 — Simplification, View Unification, STL Purge & Test Guardrails

**Objective:** Pay down accumulated complexity, shrink the codebase, and lock in multi-frontend test coverage *before* building new features on top of it.

### Key Deliverables
1. **Multi-Frontend Test Fixtures, Runtime Layout Linter & Stdio UI Tour Suite (`tests/`, `src/mc_dump.c`, `src/viewer/`):**
   - Expand `make test` beyond `packet_demo` with tiny, fast fixtures (~1 s total) for C++ methods, C#/Unity YAML, Python, ASM, and `diff_contracts` so Phases 0–5 are continuously guarded against regressions.
   - **Runtime Layout Linter (`--lint` / `--lint-strict`, ~80 LOC):** Dynamic runtime invariant checker over `McDrawBucket` / `SdfRectInstance` + text calls (each stamped with `__FILE__:__LINE__`, `entity_id`, `kind`), detecting card-on-card overlaps, text-on-text collisions, text-outside-card overflows, and soft title-truncation warnings with exact `file:line` + entity context.
   - **`--stdio` Command REPL (~60 LOC) + Scripted UI Tour Suite (`tests/tours/*.tour`):** Line-oriented `stdin`/`stdout` control interface (`view`, `lens`, `zoom`, `pan`, `fit`, `select`, `hover`, `click`, `timeline`, `toggle`, `lint`, `inspect_rect <id|sid>` returning a **Marshall pretty-print** of emitted rect/text structs, `stats`, `quit`), paired with checked-in tour scripts (`basic_views.tour`, `zoom_sweep.tour`, `timeline_diff.tour`, `ui_elements.tour`) that exercise every view, lens, zoom level, and interactive UI element on every `make test` run so the Runtime Layout Linter catches mistakes early.
   - **Auto-Logged Frame-Spike Watchdog (`~/.local/state/managerc/last_spikes.txt`):** Automatically log any interactive frame > `50 ms` (`timestamp, frame_ms, top_MC_PROF_SCOPE, view, lens, zoom, visible_cards, visible_edges`) alongside `last_run.spall`.
   - **Indexer Fidelity Auditor (`bin/mc_dump --audit`):** Print top `unused` structs/funcs, all `MT` hazards + threads, parse-error counts, and zero-edge files in one command after every `introspect` change.
2. **Remove `Codepath` & Unify `Structs` + `Classes` into `Types` (3 Main Views):**
   - Delete `ViewMode::Codepath`, `codepath_root_fn`/`codepath_max_depth`/`codepath_show_static`, `layout_mode_codepath`, and all `is_codepath` branches across `viewer_state.h`, `graph_layout.cpp`, `canvas.cpp`, `panels.cpp`, `command_palette.cpp`, and `main.cpp`.
   - Merge `ViewMode::StructPrimacy` and `ViewMode::Classes` into a single adaptive **`Types`** view (`ViewMode::Types`):
     - C / POD structs render with the Writers (left) | Struct State & bytes/padding (center) | Readers (right) ownership layout.
     - C# / C++ classes with methods render as cohesive type cards (fields + methods grouped into Mutators vs. Readers/Lifecycle), dropping the awkward "Free Functions" junk drawer (free functions live in `Architecture`).
   - Result: **3 crisp, orthogonal top-level views** — **`Architecture`**, **`Types`**, and **`Activity`** (`1`–`3` hotkeys).
3. **Semantic Compression of `canvas.cpp` (`3,463` LOC) + `mc_anim` & `McDrawBucket`:**
   - **Unified Keyed Animation Table (`mc_anim(u64_key, target, rate)`, `raddbg` `ui_core.h` pattern):** Replace scattered per-field animation state (`file_alpha`, `file_flash`, `edge_anim_t`, camera easing, and Phase 3 node position lerping) with one ~60-line frame-rate-independent exponential-smoothing table (`cur += (target - cur) * (1 - exp(-rate * dt))`) that auto-expires stale keys and drives passive-loop `need_active` cleanly.
   - **Single-Pass Deferred Draw Buckets (`McDrawBucket`, `raddbg` `draw/draw.h` pattern):** Emit visible hulls, background edges, cards, foreground edges, and overlays into named buckets in a single traversal and flush in exact Z-order (eliminating 2–3× redundant passes over `containers` and `agg_edges`).
   - Compress remaining concrete duplication (card dimming/alpha/target-glow across 4 passes, diff-arrow animation math across macro & detail edges, `[commit <hash>]` prefix formatting in `canvas.cpp`/`panels.cpp`) and extract the 5 natural top-level passes (`canvas_update_timeline`, `canvas_draw_overlays`, `canvas_draw_macro_view`, `canvas_draw_detail_containers`, `canvas_draw_detail_nodes`) with minimal flat inputs.
4. **Complete the Viewer STL Purge, `McTctx` Scratch Arenas, Flat POD Tables & Thread Consolidation (Tech Debt Milestone 4):**
   - Add a ~40-line thread-local `McTctx` (`McArena *scratch[2]` + `scratch_begin(&conflict, 1)` / `scratch_end`, modeled on `raddbg/src/base/base_thread_context.h`) to `include/mc_base.h` so every UI and worker function has zero-allocation scratch memory without threading arena pointers through every signature.
   - Move the remaining raw detached `std::thread`s in `git_history.cpp` (history, blame, timeline node diff) onto `WorkPool` so **zero** ad-hoc threads exist in `src/viewer/`.
   - **Flat Offset/POD Tables (`raddbg` `RDI` philosophy):** Reference `CodebaseIndex`'s flat Marshall arrays directly instead of copying strings/vectors into `std::string`/`std::vector` in `ViewerState`, and replace remaining heavy STL headers (`<filesystem>`, `<thread>`, `<map>`, `<unordered_map>`, `<set>`) across `viewer_state.h`, `graph_layout.cpp`, `canvas.cpp`, `panels.cpp`, `command_palette.cpp`, `file_dialog.cpp`, `git_history.cpp`, and `main.cpp` with `mc_base.h` (`McArena`, `Str`, `Slice`, `StrMap`, `os_proc`) and `WorkPool`.
   - **rxi-Style Data-Generic Undo/Redo (`src/viewer/mc_undo.h/.c`, ~100 LOC):** Build a fixed-size arena ring buffer storing compact diff/XOR deltas of user-editable state (annotations/notes, pinned nodes/positions, boundary rules — serialized as flat POD/Marshall bytes) via `mc_undo_commit()` / `mc_undo()` (`Ctrl+Z`) / `mc_redo()` (`Ctrl+Shift+Z` / `Ctrl+Y`). Zero Command Pattern boilerplate, strictly bounded circular memory, and automatically covers every future editable state for free.
   - *Payoff:* Smaller binaries, faster compiles, much faster `bin/introspect` on ManagerC itself (no libstdc++ header storm), and rock-solid undo/redo from day one.

---

## Phase 1 — Prospero-Inspired UI/UX Overhaul, Config System & Tufte Visual Clarity

**Objective:** Eliminate checkbox/mode clutter, adopt Prospero's single-schema config & theme architecture, and apply Tufte's visual principles so card sizes, metrics, and anomalies read effortlessly at a glance.

### Key Deliverables
1. **Single Semantic `Palette` (`src/viewer/theme.h` / `theme.cpp`):**
   - Consolidate scattered `IM_COL32`/`ImVec4` chrome colors into one Prospero-style `Palette` (charcoal `#0F0F10`/`#141417` Dark + Light themes, WCAG AA contrast, flat-off / filled-on `btnon` toggles).
2. **Prospero-Style Config System (`src/viewer/config.h` / `config.cpp`):**
   - Model directly on Prospero's `config.cpp`: `~/.config/managerc/managerc.ini` driven by **one flat schema table** (section, key, type, default, settings-group, description) so a missing/empty file is a complete valid config.
   - Comment-preserving in-place edits (`iniedit`) with atomic write (`.tmp` → rename) and live hot-reload; bad values fall back to defaults with a quiet diagnostic warning.
   - Persists theme, card font scale, preferred editor (`editor`, `editor_line`), default toggles (`hover_edges`, `show_toasts`, `sdf`), window geometry, and future Phase 3/5 settings (`motion_speed`, `diff_cmd`).
   - Persist per-project last camera position/zoom/view/lens + **atomic auto-save** for spatial notes/pins in `pins.marshal` (wired directly to Phase 0's `mc_undo` / `mc_redo`, removing the manual `Save Pins` button).
3. **Clear, Human-Readable Lens Names:**
   - `Role` → **`Structure`**, `DiffStatus` → **`Changes`**, `ActivityHeat` → **`Hotspots`**, `AgeSediment` → **`Recency`**, `BlameAuthor` → **`Author`**, `Language` → **`Language`**.
4. **Single Declarative Command Table (`McCmdSpec`, `raddbg` pattern) + Kill the Checkbox Mess:**
   - Declare every user action (`Open`, `Re-index`, `Architecture`/`Types`/`Activity`, `Toggle Timeline`, `Pack & Copy`, `Open Diff`, `Open in Editor`, `Fit View`, `Lint`, filters, settings) **once** in a flat `McCmdSpec[]` table `(id, name, menu_path, hotkey, description, flags)` that drives **4 surfaces from one dispatcher**:
     1. The **Main Menu Bar** (`File | View | Lens | Filters | Tools`)
     2. **Global Keyboard Shortcuts** (eliminating the duplicated `SDLK_*` switch in `main.cpp`)
     3. The **Command Palette (`Ctrl+K`)**
     4. Phase 0's **`--stdio` Command REPL & UI Tour Suite** (unifying every interactive and scripted action through one table).
   - Move low-frequency toggles (`Hide Static`, `Hide Unused`, `Show All Edges`, `Hover Edges`, `SDF Renderer`, `+/- Toasts`, `Re-index`, `Theme`) into the **Main Menu Bar** and a tidy **`View → Settings...`** modal generated directly from the config schema table.
   - Keep the primary header strip calm: **3 View Tabs** (`Architecture`, `Types`, `Activity`), **Lens** selector, **Active Filter Chips** (only shown when active, with `×` to clear + `+ Filter` popover), **`Timeline`** toggle, **`Pack & Copy`** primary button, and **`Inspector`** collapse toggle.
   - **Embedded Portable Fonts + Icon Glyph Font (`raddbg.mdesk` pattern):** Embed 1 compressed UI TTF, 1 mono TTF (`JetBrainsMono`), and 1 tiny vector **icon font** (pins, arrows, warnings, threads, files, search) via `AddFontFromMemoryCompressedTTF` so Linux and Windows share crisp, DPI-independent typography and icons with zero `/usr/share/fonts/...` probing or manual vector icon hacks.
5. **Unify Timeline & `Changes` Lens Semantics + Live Spatial Search (`/`):**
   - Keep the timeline scrubber and `(+/- Author)` floating toasts working cleanly across **all 3 views** (`Architecture`, `Types`, `Activity`).
   - Remove the conflicting `DiffScope` mental model when Timeline is open: in `Changes` lens, show a single clear badge of what is being compared (`Working Tree` when timeline is closed; `Commit <hash>` or `Range A..B` when timeline is open).
   - Pressing **`/`** highlights all matching cards **spatially across the entire canvas** (dimming non-matches) rather than only jumping to one result.
6. **Tufte Data Presentation & Visual Clarity:**
   - **Proportional Ink / Fix the ~17× Area Lie Factor:** Scale macro card area faithfully to true LOC (shrinking minimum-box inflation on tiny files) **and** draw a quiet **2px proportional LOC bar** along each card's bottom edge normalized against the largest file/module so relative size is felt instantaneously.
   - **Data-Ink Ratio & Smallest Effective Difference:** Replace heavy borders and solid pill rectangles (`MOD`, `DOC`, `MT`, `NEW +14`) with 1px hairlines, quiet neutral surfaces, and direct typographic indicators (`+42 -8` in green/red text), reserving saturated color strictly for active signals (changes, hotspots, hazards, focus).
   - **Micro/Macro Readings (Sparklines & Tabular Numerals):** Embed compact 24×8px commit-activity sparklines on macro cards in `Hotspots` / `Activity` modes and align numeric metrics (`LOC`, `bytes`, `+add/-del`, `usage`) in crisp tabular columns for effortless vertical scanning.
   - **Small Multiples (Shared Scale in `Types` View):** Render struct byte/padding bars to a shared scale across cards so a 1,565-byte `VesselBrain` visibly towers over a 16-byte `Value`.
   - **Direct Labeling:** Place key quantities directly on cards and edges (`3.4k LOC`, `+14 -3`) rather than forcing repeated glances at a distant legend.
   - **Card Font Scale Covers Comments Too:** Ensure `A-` / `100%` / `A+` (`st.ui_font_scale`) scales **all** card typography including macro/detail doc comments and card annotations.
7. **Bottom Status Strip, Wrapped Tooltips & Open in Editor (`O`):**
   - Quiet bottom **Status & Liveness Strip** showing project, git status, counts, zoom %, card text %, and live background spinner; wrap all tooltips at `TIP_EMS = 32`.
   - **`Open in Editor` (`O` / right-click):** Launch configured `editor` at exact `file:line` off-thread via `os_proc`.

---

## Phase 2 — Indexer Trustworthiness & True Structural Diff (`diff_contracts`)

**Objective:** Make the graph 100% trustworthy (eliminating false-positive `unused` and `MT` warnings) and replace text-only diff heuristics with true AST structural diffing.

### Key Deliverables
1. **Indexer Accuracy & Unity/C# Semantics (`src/introspect.c`, `src/frontends/fe_csharp.c`):**
   - Fix remaining C++ false-positive `unused` structs/functions (lambdas, template instantiations, nested types, `void *` callback payloads).
   - **Unity/C# Dead-Code & Wiring:** Suppress false-positive `unused` on Unity lifecycle methods (`Awake`, `Start`, `Update`, `FixedUpdate`, `LateUpdate`, `OnEnable`, `OnDisable`, `OnDestroy`, `OnCollision*`, `OnTrigger*`), `[SerializeField]`, `[ContextMenu]`, `[MenuItem]`, `[RuntimeInitializeOnLoadMethod]`, `Invoke`/`StartCoroutine`, and YAML `UnityEvent` (`m_PersistentCalls.m_Calls`) targets. Flag `MonoBehaviour` scripts with 0 prefab/scene refs and 0 `AddComponent<T>()` calls as true orphans.
   - Promote YAML `UnityEvent`s into real `EDGE_CALLBACK` edges, tag `ScriptableObject` event channels with `SO`, and flag per-frame hot-path allocation hazards inside `Update`/`FixedUpdate` (`GetComponent`, `FindObjectOfType`, `Camera.main`, `new `, LINQ, `SendMessage`) as `TICK` / `HOT`.
   - Surface a quiet **Index Health** indicator in the bottom status strip whenever `libclang` or a frontend hits parse/include errors (`"3 files had parse warnings — click to inspect"`).
2. **True 4-Event Structural Diff (`src/diff_contracts.c` + `src/viewer/git_diff.cpp`):**
   - Wire `diff_contracts` into the viewer for exact **`HEAD` vs. Working Tree** (and on-demand **`A..B`**) structural comparison (diffing only the small set of changed files via `git cat-file --batch` + `introspect`, < 0.3–1.0 s):
     1. **New / Removed Mutators** (function gained/lost write access to a struct/field).
     2. **Layout / Wire Changes** (exact struct byte-size and padding deltas, e.g. `+16B / +8B pad`, added/removed fields).
     3. **Public Signature Changes** (`.h` / `public` parameter or return-type changes).
     4. **Exact Added / Deleted Symbols & Connections** (including translucent red ghost cards/edges for deleted functions/structs that text-diffing `HEAD` cannot represent, plus wall/layer crossing flags).
   - **Stale-While-Revalidate (`stale_out`, `raddbg` `artifact_cache` pattern):** Keep the last valid `timeline_node_diff` / `diff_contracts` result visible (with `stale_out = true`) while the background worker computes the new generation (~15–100 ms) so cards/edges never flicker blank during stepping or live updates.

---

## Phase 3 — Ramshackle Usability: Dependency X-Ray & Huge-Codebase Scale

**Objective:** Make 1,000+ file codebases like Ramshackle genuinely fast and clear to navigate, and expose third-party/plugin bloat visually.

### Key Deliverables
1. **Third-Party / Vendored Dependency X-Ray (`src/introspect.c`, `src/frontends/`, `src/viewer/`):**
   - *Single-Source Retention:* During normal first-party indexing, count cross-boundary `CALL`/`READ`/`MUTATE`/type references landing in vendored/third-party dirs (`third_party/`, `vendor/`, Unity `Packages/*` & `Assets/Plugins/*`) without parsing third-party function bodies.
   - Fast `mmap` line-count scan (~5 ms) per dependency root (parallelized via `WorkPool` **`lane_dispatch` + `McBarrier`** — `raddbg`'s `LaneCtx` data-parallel pattern, zero per-file mutex contention); store flat `DepRow` + `DepUsageRow` in `codebase_index.marshal`.
   - Render a toggleable **Dependencies** shelf in `Architecture` view sized proportionally to LOC (on the same Tufte scale as first-party code), tinted by a **usage heatmap**, directly labeled with `LOC · symbols · usage sites`. Hovering highlights first-party callers; zooming in displays a clean **sorted usage list** (most-used functions & data first).
2. **Huge-Codebase Scale: Nested LOC Treemap, LOD-0 Subsystem Cards, Unity `.asmdef` & Spatial Minimap:**
   - **Nested Squarified LOC Treemap (`Layout: Graph | Treemap` inside `Architecture`):**
     - Hierarchical filesystem-style nesting (**Subsystem / Directory (or Unity `.asmdef`) → File → Inner Functions & Structs**) where every tile's area is **strictly proportional to LOC** (Tufte Lie Factor ≈ 1.0 — making bloated subsystems, god-files, and monster functions unmistakable at a glance; optionally includes third-party dependency roots on the same scale).
     - Inner function tiles display their name and **full/elided signature** directly when space permits, and show full signature, exact LOC, and active git/diff stats on hover; works seamlessly with all Lenses (`Structure`, `Changes`, `Hotspots`, `Recency`, `Author`, `Language`) and `Timeline`.
   - **LOD-0 Subsystem Summary Cards (Graph Layout):** Pure immediate-mode projection over `cluster_hulls`/`containers`/`cluster_edges` — when zoomed out on large repos (`containers > 250` and zoom `< 12%`), collapse each subsystem into a crisp summary card sized proportionally to total subsystem LOC (direct label: name, file count, total LOC, active lens summary, bundled cross-subsystem edges only).
   - **Unity `.asmdef` Grouping:** Parse Unity `*.asmdef` files so Unity Assembly Definitions drive both LOD-0 grouping and Treemap top-level nesting, highlighting cyclic/illegal cross-assembly references.
   - **Spatial Minimap & Isolation:** Add a toggleable corner **Spatial Minimap** (reusing the SDF rect pass at ~180×120px, showing viewport rectangle + bright dots for changed/noted cards, click/drag to pan) and **Isolate Neighborhood (1–2 hops)** in right-click menu / `Ctrl+K`.
3. **Zero-Retention Position Lerping + Motion Speed Setting:**
   - Drive card/node position lerping directly through Phase 0's `mc_anim(sid_hash, target_x/y, motion_rate)` table — zero extra fields on `GraphNode`/`ContainerBox`, zero mirrored scene graph. Wire the `motion_speed` slider (`0.5x .. 3.0x .. Instant`) in `View → Settings...`.

---

## Phase 4 — Handmade Hero Platform Layer (`Linux + Windows`) & Renderer Silo

**Objective:** Support native **Linux + Windows** cleanly (no web/WASM target) and isolate rendering so OpenGL 3.3 can be swapped for a CPU software rasterizer without touching core viewer code.

### Key Deliverables
1. **Platform Layer (`include/mc_platform.h` + `src/platform/platform_linux.c` & `platform_win32.c`):**
   - Core app exports `app_init()`, `app_frame(McPlatform *, float dt)`, `app_shutdown()` with zero POSIX/Win32/SDL includes.
   - Thin OS service table (`raddbg` `base_threads.h` / `base_ring.h` style): `os_mem_*`, `os_file_*`, `os_proc_*`, **opaque 1-word sync handles** (`McMutex`, `McRWMutex`, `McCondVar`, `McBarrier`, `McThread`) + arena-backed **`McGuardedRing`** with explicit **`endt_us` microsecond deadlines** (no forever-hangs, zero `<pthread.h>`/`<mutex>`/`<windows.h>` in headers), `os_watch_*` (`inotify` on Linux, `ReadDirectoryChangesW` on Windows), `os_diag_init`, `os_clipboard_*`, `os_time_ns`, plus **HiDPI / fractional display scaling** (`SDL_WINDOW_ALLOW_HIGHDPI` + DPI-aware framebuffer/font scaling on Windows `125%/150%/200%`).
   - Windows `introspect.c` support for `C:\...` paths, MSVC flags (`/I`, `/D`, `/std:c++17`), and `libclang.dll`.
2. **Renderer Silo (`include/mc_render.h`):**
   - Extend `SdfRectInstance` toward `raddbg`'s unified **`R_Rect2DInst`** (`dst`, `src` UV, texture handle, corner colors/radii, border thickness, edge softness) so solid cards, rounded borders, gradients, and textured glyph quads share one flat primitive fed directly from Phase 0's `McDrawBucket`s.
   - Silo all OpenGL calls behind `render_gl3.cpp` consuming flat `ImDrawData + SdfRectInstance` (zero `GL/` or `imgui_impl_opengl3` includes in core app/canvas), enabling a clean ~400-line CPU software rasterizer (`render_soft.cpp` → `platform_present_pixels`) later if desired.

---

## Phase 5 — Diff Inspection Polish, Live Watching & Agent Tooling

**Objective:** Complete the daily review & agent supervision workflow with fast diff navigation, real-time graph updates, and token-lean agent query tools.

### Key Deliverables
1. **Affected Node Lister, External Diff & Commit Hash Picker:**
   - Clickable **Affected Symbols** list in Inspector (`n`/`N` stepping) for working tree or active timeline commit/range.
   - Atomic `git_diff_extract_hunks` + `git_extract_blob_tmp` primitives powering both an Inspector **Inline Hunk Box** and a configurable **External Diff Tool** (`Open Diff` / `D` hotkey via `os_proc`, wired to `diff_cmd` in `managerc.ini`).
   - `Ctrl+K` / timeline **Commit Picker** supporting short/full commit hash prefix, subject/author search, and `A..B` range syntax.
2. **Live `os_watch_*` Updates & Staged vs. Unstaged State:**
   - Event-driven incremental TU re-index on file save or `.git/index` change, with distinct `STAGED` (green) vs. `UNSTAGED` (amber) badges and zero camera reset.
3. **Structural CLI Queries (`bin/mc_dump`) & Optional Thin MCP Bridge (`scripts/managerc_mcp.py`):**
   - Expose paginated, freshness-checked structural queries in `bin/mc_dump` (usable directly by any agent via shell with **zero** upfront MCP schema token overhead):
     - `--unused [functions|structs|classes|all]`, `--mutators <target>`, `--blast-radius <symbol>`, `--mt-hazards`, `--deps`, `--unity-hotpaths`
     - `--notes` / `--resolve-notes <ids>` / `--add-note <target> <text>` / `--clear-notes` (with stable `#id` per `Annotation` in `pins.marshal` / `notes.marshal`).
   - Optional 4-tool stdio MCP bridge (`managerc_notes`, `managerc_query`, `managerc_symbol`, `managerc_diff`) + `managerc://notes` / `managerc://overview` resources + `resolve_spatial_notes` prompt (since agent harnesses don't auto-wake on MCP push notifications, the user triggers the agent with a brief prompt like `"check notes"`, or continues using `Pack & Copy`).
