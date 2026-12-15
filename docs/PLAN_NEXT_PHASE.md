# ManagerC — Next-Phase Roadmap

> **The graph is replaceable. The user's review is not.** Explore unfamiliar code, attach precise requests, review an agent's changes, and reindex without losing work or silently moving a note to a different target.

This is a roadmap, not a list of shipped features. The static audit at `e8574a3` identified risks to reproduce, not measured performance or crash rates. Start with simplification and verification (0A–0F), then Prospero-inspired UI (1), analysis and structural review (2), Ramshackle scale and dependencies (3), Linux/Windows isolation (4), and live supervision (5). Phase 3 work may advance independently once its specific prerequisites are met.

**References:** [Design](c_codebase_introspection_spatial_prompting_design_doc.md), [technical debt](PLAN_TECH_DEBT_REFACTOR.md), [temporal review](PLAN_TEMPORAL_DIFF_HISTORY.md), [Unity](PLAN_UNITY_CSHARP.md), [rendering](minimal_2d_rendering_api.md). Apply Casey Muratori's semantic compression: remove duplication before introducing reusable machinery. Adapt RAD Debugger and Prospero patterns to concrete call sites rather than importing whole systems.

## Working style

- As you touch functions and structs, add short doc comments where they help the next reader. Explain intent, ownership, lifetime or a surprising constraint; skip the obvious. Follow *Simple and Direct*: use plain words unless a technical term says it more clearly and briefly.
- Prefer C for tools. Run frequently edited helpers with `tcc -run`; let Make build stable or repeatedly invoked utilities once. Favor Chris Wellons’ simple C idioms: caller-owned storage, explicit lengths, checked errors and direct argument vectors instead of shell strings or a shared formatting buffer. Justify Python exceptions with a concrete benefit.
- Commit as you go. Group a meaningful change with its tests and evidence. Prefer a larger coherent commit to a string of tiny ones, but keep unrelated work separate.
- Challenge the plan. If measurements or experience suggest a simpler approach, a feature worth dropping or a better project goal, bring the evidence and trade-offs to the user rather than blindly finishing a task. Agree on major shifts before adopting them.

## Engineering invariants and milestone gate

- Keep the deterministic C core, flat Marshall interchange, C++ ImGui viewer, algorithmic positions and continuous world coordinates. No mirrored scene graph, second review store or speculative caches. Permit narrow, validated caches for expensive external APIs (libclang and Git).
- The passive SDL event loop owns interaction. No blocking scans, index decoding, layout rebuilds, subprocess calls or worker joins on the UI thread. Never check out historical files or implicitly fetch missing blobs.
- **Progressive hard gate:** `make test` / `make gate` must run the checks delivered so far after a successful build, including up-to-date builds. Starting in 0A, fail nonzero for first-party warnings, fixture mismatches, sanitizer findings, missing required checks or timeouts. Add each milestone's regression cases permanently. From 0E, include strict headless tours on every gate. Never treat a skipped check as a pass.
- **Performance:** stay on `-O2`. Establish `scripts/bench_gate.py` / `make bench`: one warmup + five measured runs per workload on ManagerC and locally available Ramshackle. Separate cold, warm and incremental indexing, decode, layout by view, first useful frame and input-to-visible-result latency. Before each implementation milestone commit, append timestamp, revision/build settings, workload, median/IQR, peak RSS, active-frame tails/worst frame and `perf stat` retired instructions where available to [perf_history.txt](perf_history.txt). Mark unavailable data; compare like-for-like. Investigate >15% wall/instructions, >2 ms frame or >15% / 50 MB RSS regressions and record a verdict. Counters supplement elapsed time; they don't prove causality.
- Commit completed implementation milestones individually. Track production LOC (`src` + `include`: 21,813 at audit), build cost, memory and duplicated action paths separately from test growth. Aim to shrink without trading clarity for line count.

## Phase 0 — Simplification with regression protection

Replace heavy STL incrementally as each lifetime becomes explicit. Do not start with a blanket allocator rewrite. Each subphase has an exit check.

### 0A — Prove the gate and establish a baseline

- `Makefile`, `tests/`, `src/mc_dump.c`: make missing `--fn` fail. Replace output-only smoke checks with exact expected entities, edges, unused/MT findings and diff events on `packet_demo` and tiny C++, Unity/C# + YAML, Python, ASM and paired-index fixtures. Add failing reproducers with their fixes. Enforce clean first-party `-Wall -Wextra -Wno-unused-parameter` builds, retaining viewer `-fno-exceptions -fno-rtti -fno-threadsafe-statics`.
- Extend `make test-stress` beyond selected harness objects to ASan/UBSan product paths. Run TSan separately for concurrency tests. Negative controls must prove that missing symbols, wrong edges and sanitizer failures propagate a nonzero result.
- `src/mc_prof.c`, `mc_prof_dump.c`, `mc_diag.c`, `scripts/view_prof.py`: verify thread slot recycling and trace completeness with 100 sequential worker lifetimes, symbolize the original executable after exec, test a known SIGUSR1 stack and remove developer-specific path assumptions. Keep full-run Spall and `make prof`. Log interactive frames over 50 ms to `~/.local/state/managerc/last_spikes.txt` with timestamp, duration, dominant scope, view, lens, zoom and visible counts. Exclude deliberate idle waits. Optional `make prof-coz` with TU/frame/layout progress points for critical-path experiments.
- **Exit:** demonstrate the negative controls, recover an injected hitch from trace and spike log, and record the pre-refactor benchmark baseline.

### 0A.1 — Marshal storage and source-on-demand

**Keep source as the compact representation of local detail. Index what is expensive to recover or needed across files.** Preserve compiler-resolved identity, layouts, ownership, calls and field accesses; don't keep an expanded syntax tree or duplicate bodies to render a map. Use adjacency and contiguous ranges where possible. Keep hot numeric relationships separate from cold text. Review state is authoritative in its own document, not recoverable from source.

- `src/core.c`, `include/core.h`: let the viewer skip `SourceRow` materialization. Preserve full reads for `mc_dump` and existing files. Start with verified read-only mappings and selective loading. Evaluate Marshal's transform API against validating each table layout once and bulk copying compatible rows. Check types, sizes, offsets, counts, text bounds and byte order; retain portable conversion. No borrowed views without explicit mapping lifetime and safe atomic replacement (0B). Do not change the schema or discard evidence just to hit a timing target.
- `src/introspect.c`, `src/frontends/`, `src/viewer/{canvas,panels,graph_layout}.cpp`: evaluate file-relative byte spans for bodies, comments and evidence. Expand only the requested ranges for visible detail, inspection or queries. Avoid full-file line tables per function and retained per-node string copies. Batch requests by file off the UI thread; never parse a TU on hover. Check source revision before applying offsets, distinguish stale or missing source from empty content, and never show working-tree text as a historical revision.
- Contract tests: mapped and converted reads agree with legacy reads, including empty tables, long text, older schemas, replacement while mapped and invalid inputs. Confirm `mc_dump --fn` evidence and prompt output remain intact. Compare Marshal whole-document snapshots with reversible deltas for bounded review undo before choosing complexity in 0C. Verify pretty-printing on small diagnostic subsets, not entire frames.
- **Exit:** compare with 0A on identical inputs: file and decoded bytes by table, peak RSS, decode and first frame, first zoom into a dense file, repeated pan/zoom and source edits. Count bytes scanned and copied so deferring work doesn't just move a startup hitch onto interaction. Include a source-unavailable case and a large Unity workload when available.

### 0B — Make asynchronous work safe and nonblocking

- `src/viewer/main.cpp`, `viewer_state.h`, `work_pool.*`: separate project session, immutable index, derived layout and frame lifetimes. Replace the shared staging slot and mutable result type with typed completions carrying project, input generation and request identity. Pin borrowed arrays until workers retire. Reject stale results on disk as well as in memory; isolate temporary outputs. Publish only produced fields. A layout must not clear diffs or reset the camera. Keep the previous project intact until a new open succeeds; never transfer file-indexed stats by row into another snapshot.
- Consolidate detached history, blame and timeline jobs in `git_history.cpp` onto WorkPool. Use real atomic cancellation, stop submissions and retire work before releasing index, SDL wake target and profiler. In `src/os_proc.c` enforce deadlines through child exit even after pipe EOF. Check Git exit status, truncation and revision freshness; invalidate stale blame.
- Route interactive direct-index opens, file picker enumeration, layout and Git refreshes from `file_dialog.cpp`, `panels.cpp`, `command_palette.cpp`, `graph_layout.cpp`, `canvas.cpp` and hotkeys through the same asynchronous request paths. Scripted opens must exercise that pipeline too.
- **Exit:** barrier-controlled reversed completions, failed switch, equal-size projects, relayout during Changes, quit mid-layout, delayed directory, truncated Git and child closing stdout before sleeping. Verify no stale publication, UI stall or lifetime error under appropriate sanitizers.

### 0C — Stable identity, index health and durable review state

- `include/schema.h`, `frontend.h`, `src/introspect.c`, `src/frontends/`: distinguish **entity** (owner, linkage, overload, project-relative scope), **relationship** (typed endpoints) and **evidence site** (source location). Neither row number nor line is semantic identity. Never collapse distinct Clang USRs through name fallback. Preserve `sb_*`. Record compiler-resolved, explicit, inferred and unresolved evidence separately from analysis completeness. Collect diagnostics even on non-null TUs and preserve them across cache hits.
- `src/core.c`, `include/core.h`: validate required tables, counts, ranges and references before publication; define explicit long-path/signature overflow handling. Version schema and TU cache changes; retain v1/v2 readers. Add `mc_dump --audit` for diagnostics, unreferenced candidates, MT evidence and zero-edge files. Real-project findings inform review, not automatic failure.
- `src/viewer/pins.cpp`, `main.cpp`, `panels.cpp`, `graph_layout.cpp`: one versioned, atomic per-project `pins.marshal` for notes and pins, including empty saves, legacy pin import, stable annotation IDs, precise target/range and commit context. Rebind same-project selection, history and annotations by identity. Preserve ambiguous/deleted targets as unresolved; never guess. Track revisions before allowing external writers. Preserve lean numbered prompts with one project root; size output or report overflow instead of silently clipping.
- `src/viewer/mc_undo.h/.c`: bounded rxi-style undo/redo ring over canonical logical edits (notes, pins, boundary rules), not pointers, padding, layout or arbitrary serialized process memory. Prefer complete snapshots if they meet the measured budget; otherwise include lengths for variable-size deltas. Handle oversized edits explicitly, discard redo after branching, and autosave undo/redo. `Ctrl+Z`, `Ctrl+Shift+Z` / `Ctrl+Y` respect text-editor focus. Retire manual Save Pins once persistence passes.
- **Exit:** duplicate static names, overloaded methods, reordered TUs, blank-line edits, cold/warm equivalence, broken/repaired includes, malformed tables and long strings. Annotate → reindex → pack → delete target → undo → reopen. Test last-pin removal, UTF-8 overflow, orphan recovery and project isolation.

### 0D — Three views and one command path

- Delete Codepath, its layout, navigation/root fields, controls and filter exceptions across viewer state, layout, canvas, panels, targets, palette and main. Merge Structs and Classes into adaptive **Types**: writers | state with bytes/padding | readers for POD; cohesive fields and methods grouped by mutators, readers and lifecycle for owned methods. Free functions remain available in Architecture. Preserve selection across **Architecture / Types / Activity** (`1`–`3`), camera history and timeline/toasts.
- Introduce one `McCmdSpec[]` (id, name, menu path, hotkey, description, flags) and dispatcher for shortcuts, palette, UI and `--stdio`. Adapt existing `--script` instead of adding a separate execution path. Line-oriented requests with bounded `OK` / `ERR` replies: view, lens, zoom, pan, fit, select, hover, click, timeline, toggle, stats, quit. Add `await index_ready <ms>`, `await layout_ready <ms>` and assertions tied to the requested generation, not arbitrary sleeps.
- **Exit:** exercise the same open → view → select → reindex workflow via actual input and dispatcher. Check selection, history, errors, timeouts and command parity; no obsolete mode remains.

### 0E — Inspectable rendering, runtime layout lint and scripted tours

- `canvas.cpp`, `sdf_renderer.*`, `panels.cpp`: derive drawing and picking from one visibility and clipping decision. Capture semantic bounds **before triangulation** including actual text extents, parent, entity, role, layer, alpha, clip and draw-site `__FILE__:__LINE__`. Use frame-local `McDrawBucket`s for hulls, background edges, cards, incident edges and overlays. Preserve incident-edge priority above unrelated cards but below endpoints. Avoid redundant traversals without forcing everything into one pass.
- Compress common alpha/glow, arrow math and commit formatting. Extract timeline update, overlays, macro view, detail containers and nodes/edges. Use expiring keyed `mc_anim` for smoothing where appropriate, with passive-loop wakeups. Keep timed arrow travel and playback on explicit clocks.
- `--lint` / `--lint-strict`, stdio `lint` and `inspect_rect <id|sid>`: report offending pairs with source and entity context; return a Marshall pretty-print of matching frame records. Check geometry, visibility **and interaction**. Explicitly distinguish intentional nesting, clipping, overlays and transitions. Start with sweep-and-prune; measure dense worst cases before adding a spatial index.
- `tests/tours/{basic_views,zoom_sweep,timeline_diff,ui_elements}.tour`: deterministic CPU ImGui frames with fixed fonts, clock, viewport and input, no window/GL. Feed scripts through stdio; lint every step across all views/lenses, continuous zoom (0.05×–1× plus extremes and LOD boundaries), DPI, filters, scrub/play, hover, right-click, palette, Inspector, undo/redo and all interactive controls. Track actual control coverage; add new controls to tours when shipped. Exercise both rect paths. Keep real GL/SDF playback and screenshot inspection for GPU and aesthetic checks.
- **Exit:** strict gate fails on unexpected sibling/label overlaps, parent overflow, invisible or incorrectly prioritized hits, failed assertions, broken tours and active headless frames >50 ms. Capture traces for timing failures and investigate noise; exclude deliberate waits. Warn on title truncation at readable zoom (≥25%). Prove failures with injected bad geometry and a right-click on a faded historical card.

### 0F — Finish STL removal and measure simplification

- `include/mc_base.h`: dual thread-local `McTctx` scratch arenas with scoped rollback, conflict handling and ASan poisoning. Verify nesting and worker isolation. Scratch references must never escape the job/frame.
- Across `src/viewer/`, eliminate heavy `<filesystem>`, `<thread>`, `<map>`, `<unordered_map>` and `<set>` usage and redundant string/vector copies using caller-owned `McArena`, `Str`, slices and flat maps. Reference immutable decoded Marshall rows directly; they are not zero-copy mapped RDI tables.
- **Exit:** rerun all gates and interactive checks; compare LOC, duplicate paths, binary size, compile time, self-indexing, layout, frame tails and RSS against 0A. Document remaining exceptions and measured trade-offs.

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
   - Restore per-project camera, zoom, view and lens independently of 0C’s durable notes and undo history. Do not overwrite another session’s review on camera movement.
3. **Clear, Human-Readable Lens Names:**
   - `Role` → **`Structure`**, `DiffStatus` → **`Changes`**, `ActivityHeat` → **`Hotspots`**, `AgeSediment` → **`Recency`**, `BlameAuthor` → **`Author`**, `Language` → **`Language`**.
4. **Single Declarative Command Table (`McCmdSpec`, `raddbg` pattern) + Kill the Checkbox Mess:**
   - Extend 0D’s `McCmdSpec[]` to new actions as they ship. Generate labels, availability and shortcut hints for all four surfaces from the same definitions:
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
   - **Proportional ink:** In Graph, prioritize readable relationships and continuous zoom. Reduce minimum-area inflation, but treat card area as approximate. Add a 2px LOC bar with a fixed shared scale per comparison set (not relative to each card’s width). Use Phase 3 Treemap for precise area comparisons.
   - **Data-Ink Ratio & Smallest Effective Difference:** Replace heavy borders and solid pill rectangles (`MOD`, `DOC`, `MT`, `NEW +14`) with 1px hairlines, quiet neutral surfaces, and direct typographic indicators (`+42 -8` in green/red text), reserving saturated color strictly for active signals (changes, hotspots, hazards, focus).
   - **Micro/Macro Readings (Sparklines & Tabular Numerals):** Embed compact 24×8px commit-activity sparklines on macro cards in `Hotspots` / `Activity` modes and align numeric metrics (`LOC`, `bytes`, `+add/-del`, `usage`) in crisp tabular columns for effortless vertical scanning.
   - **Small multiples:** Use shared byte/padding scales in Types. Distinguish compiler-measured sizes from estimates; unknown size is not zero.
   - **Direct Labeling:** Place key quantities directly on cards and edges (`3.4k LOC`, `+14 -3`) rather than forcing repeated glances at a distant legend.
   - **Card Font Scale Covers Comments Too:** Ensure `A-` / `100%` / `A+` (`st.ui_font_scale`) scales **all** card typography including macro/detail doc comments and card annotations.
7. **Bottom Status Strip, Wrapped Tooltips & Open in Editor (`O`):**
   - Quiet bottom **Status & Liveness Strip** showing project, git status, counts, zoom %, card text %, and live background spinner; wrap all tooltips at `TIP_EMS = 32`.
   - **`Open in Editor` (`O` / right-click):** Launch configured `editor` at exact `file:line` off-thread via `os_proc`.

---

## Phase 2 — Indexer Trustworthiness & True Structural Diff (`diff_contracts`)

**Objective:** Show what the index establishes, where conclusions are inferred and what could not be analyzed. Keep evidence and scope visible in both UI and CLI.

### Key Deliverables
1. **Indexer Accuracy & Unity/C# Semantics (`src/introspect.c`, `src/frontends/fe_csharp.c`):**
   - Test C++ lambdas, template instantiations, nested types, callback payloads and compound assignment writes. Report “no observed callers” and “potential shared mutation” rather than asserting dead code or races without proof. Resolve Python fields/methods by owner and ASM labels by scope; test ambiguous names. In `targets.cpp`, replace basename guesses and six-pass propagation with path-aware resolution and traversal to completion.
   - **Unity/C# Dead-Code & Wiring:** Suppress false-positive `unused` on Unity lifecycle methods (`Awake`, `Start`, `Update`, `FixedUpdate`, `LateUpdate`, `OnEnable`, `OnDisable`, `OnDestroy`, `OnCollision*`, `OnTrigger*`), `[SerializeField]`, `[ContextMenu]`, `[MenuItem]`, `[RuntimeInitializeOnLoadMethod]`, `Invoke`/`StartCoroutine`, and YAML `UnityEvent` (`m_PersistentCalls.m_Calls`) targets. Flag `MonoBehaviour` scripts with 0 prefab/scene refs and 0 `AddComponent<T>()` calls as candidates within the analyzed scope, not proven orphans.
   - Resolve receiver and method together (test two components with identical names for a method); promote verified YAML `UnityEvent`s into real `EDGE_CALLBACK` edges, tag `ScriptableObject` event channels with `SO`, and flag per-frame hot-path allocation hazards inside `Update`/`FixedUpdate` (`GetComponent`, `FindObjectOfType`, `Camera.main`, `new `, LINQ, `SendMessage`) as `TICK` / `HOT`.
   - Surface 0C’s Index Health in the status strip, with file diagnostics, unresolved references and incomplete coverage. Verify missing-include recovery on cold and cached paths.
2. **Four structural review categories (`src/diff_contracts.c`, `src/viewer/git_diff.cpp`, `pins.cpp`, `git_history.cpp`):**
   - Extend the existing snapshot flag importer, not a second diff store. Extract a C comparison routine shared by CLI and viewer, using sorted or indexed semantic keys in both directions instead of quadratic scans. Separate changed evidence counts from new relationships. For **HEAD vs working tree** and **A..B**, include dependent translation units, headers and build settings; read available blobs via `git cat-file --batch`. Mark incomplete snapshots and hunk-only estimates explicitly. Derive:
     1. **New / Removed Mutators** (function gained/lost write access to a struct/field).
      2. **Layout / Wire Changes** (field identity, type, order, offsets, alignment, size and padding including same-size reorders).
      3. **Public Signature Changes** (match declarations explicitly across signature edits; flag ambiguous matches rather than merging overloads).
     4. **Added / Deleted Symbols & Connections** (including translucent red ghost cards/edges for deleted functions/structs that text-diffing `HEAD` cannot represent, plus wall/layer crossing flags).
   - **Stale-while-revalidate:** retain a compatible previous result only with its actual revision and a visible stale indicator. Do not pack notes against the wrong comparison. Distinguish exact, approximate and unavailable results. Test line-only edits, header-only changes, removed writes, same-size field swaps, overloads, missing blobs and rapid stepping. Benchmark scaling before setting latency targets.

---

## Phase 3 — Ramshackle Usability: Dependency X-Ray & Huge-Codebase Scale

**Objective:** Make 1,000+ file codebases like Ramshackle genuinely fast and clear to navigate, and expose third-party/plugin bloat visually. Dependency inventory and treemap can advance before all Phase 2 refinements once identity, coverage, LOC accounting and tour gates are available.

### Key Deliverables
1. **Third-Party / Vendored Dependency X-Ray (`src/introspect.c`, `src/frontends/`, `src/viewer/`):**
   - *Single-Source Retention:* During normal first-party indexing, count cross-boundary `CALL`/`READ`/`MUTATE`/type references landing in vendored/third-party dirs (`third_party/`, `vendor/`, Unity `Packages/*` & `Assets/Plugins/*`) without parsing third-party function bodies.
   - Store flat `DepRow` + `DepUsageRow` tables in `codebase_index.marshal`. Inventory roots separately from observed references; report absent source or unresolved usage as unknown. Start with a measured `mmap` scan. Only add data-parallel `lane_dispatch` / `McBarrier` if profiling warrants it, in the process that actually scans files, not by coupling the indexer to the viewer.
   - Render a toggleable **Dependencies** shelf in `Architecture` view sized proportionally to LOC (on the same Tufte scale as first-party code), tinted by a **usage heatmap**, directly labeled with `LOC · symbols · usage sites`. Hovering highlights first-party callers; zooming in displays a clean **sorted usage list** (most-used functions & data first).
2. **Huge-Codebase Scale: Nested LOC Treemap, LOD-0 Subsystem Cards, Unity `.asmdef` & Spatial Minimap:**
   - **Nested Squarified LOC Treemap (`Layout: Graph | Treemap` inside `Architecture`):**
      - Nest subsystem / directory (or `.asmdef`) → file → types and functions. Count physical lines once: assign nested lines to the deepest owning span, count uncovered lines as remainder, and aggregate upward. Keep inclusive span LOC distinct from exclusive tile weight. Deduplicate overlapping spans deterministically. Optional dependency roots share the scale. Tile area follows LOC before gutters and rounding; test child sums and ratios on nested methods, comments, empty files and unknown source.
     - Inner function tiles display their name and **full/elided signature** directly when space permits, and show full signature, exact LOC, and active git/diff stats on hover; works seamlessly with all Lenses (`Structure`, `Changes`, `Hotspots`, `Recency`, `Author`, `Language`) and `Timeline`.
   - **LOD-0 Subsystem Summary Cards (Graph Layout):** Pure immediate-mode projection over `cluster_hulls`/`containers`/`cluster_edges` — when zoomed out on large repos (`containers > 250` and zoom `< 12%`), collapse each subsystem into a crisp summary card sized proportionally to total subsystem LOC (direct label: name, file count, total LOC, active lens summary, bundled cross-subsystem edges only).
   - **Unity `.asmdef` Grouping:** Parse Unity `*.asmdef` files so Unity Assembly Definitions drive both LOD-0 grouping and Treemap top-level nesting, highlighting cyclic/illegal cross-assembly references.
   - **Spatial Minimap & Isolation:** Add a toggleable corner **Spatial Minimap** (reusing the SDF rect pass at ~180×120px, showing viewport rectangle + bright dots for changed/noted cards, click/drag to pan) and **Isolate Neighborhood (1–2 hops)** in right-click menu / `Ctrl+K`.
3. **Transient position interpolation and motion speed:**
   - Drive card/node position lerping directly through Phase 0's `mc_anim(sid_hash, target_x/y, motion_rate)` table — zero extra fields on `GraphNode`/`ContainerBox`, zero mirrored scene graph. Wire the `motion_speed` slider (`0.5x .. 3.0x .. Instant`) in `View → Settings...`.

---

## Phase 4 — Handmade Hero Platform Layer (`Linux + Windows`) & Renderer Silo

**Objective:** Support native **Linux + Windows** cleanly (no web/WASM target) and isolate rendering so OpenGL 3.3 can be swapped for a CPU software rasterizer without touching core viewer code.

### Key Deliverables
1. **Platform Layer (`include/mc_platform.h` + `src/platform/platform_linux.c` & `platform_win32.c`):**
   - Core app exports `app_init()`, `app_frame(McPlatform *, float dt)`, `app_shutdown()` with zero POSIX/Win32/SDL includes.
   - Add services at real call sites through a thin OS table (`raddbg` `base_threads.h` / `base_ring.h` style): `os_mem_*`, `os_file_*`, `os_proc_*`, **opaque 1-word sync handles** (`McMutex`, `McRWMutex`, `McCondVar`, `McBarrier`, `McThread`); use an arena-backed **`McGuardedRing`** only for measured queue needs with explicit **`endt_us` microsecond deadlines** (no forever-hangs, zero `<pthread.h>`/`<mutex>`/`<windows.h>` in headers), `os_watch_*` (`inotify` on Linux, `ReadDirectoryChangesW` on Windows), `os_diag_init`, `os_clipboard_*`, `os_time_ns`, plus **HiDPI / fractional display scaling** (`SDL_WINDOW_ALLOW_HIGHDPI` + DPI-aware framebuffer/font scaling on Windows `125%/150%/200%`).
   - Windows `introspect.c` support for `C:\...` paths, MSVC flags (`/I`, `/D`, `/std:c++17`), and `libclang.dll`.
2. **Renderer Silo (`include/mc_render.h`):**
   - Keep ImGui meshes and ordered SDF batches behind the renderer boundary. Consider a unified textured `R_Rect2DInst` only where it removes duplicated rendering code; it does not replace arbitrary ImGui triangles.
   - Silo all OpenGL calls behind `render_gl3.cpp` consuming flat `ImDrawData + SdfRectInstance` (zero `GL/` or `imgui_impl_opengl3` includes in core app/canvas), enabling a future CPU software rasterizer (`render_soft.cpp` → `platform_present_pixels`) if desired. Verify Linux/Windows tour parity, Unicode paths, cancellation, DPI and real GL output.

---

## Phase 5 — Diff Inspection Polish, Live Watching & Agent Tooling

**Objective:** Complete the daily review & agent supervision workflow with fast diff navigation, real-time graph updates, and token-lean agent query tools. Reuse 0B publication and 0C review state; do not rebuild identity or persistence in the bridge.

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
      - `--notes` / `--resolve-notes <ids>` / `--add-note <target> <text>` / `--clear-notes` use 0C’s single `pins.marshal` store. Serialize read-modify-write with revision checks, require explicit intent for clear-all, reload external changes and prevent undo from silently reverting another writer. Test concurrent viewer and CLI edits.
   - Optional 4-tool stdio MCP bridge (`managerc_notes`, `managerc_query`, `managerc_symbol`, `managerc_diff`) + `managerc://notes` / `managerc://overview` resources + `resolve_spatial_notes` prompt (since agent harnesses don't auto-wake on MCP push notifications, the user triggers the agent with a brief prompt like `"check notes"`, or continues using `Pack & Copy`).
