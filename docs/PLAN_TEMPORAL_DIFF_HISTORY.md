# Plan: Temporal Codebase Visualization, Structural Diff, Heatmaps & Visual Blame

> **Goal:** Give humans supervising AI agents (and exploring unfamiliar repos) clear, fast visibility into **how a codebase changes over time** — what is actively mutating, what is ancient/calcified, what an agent just added/broke/bloated, who owns each piece of code, and how architecture evolves across commits.
>
> **Aligned with:** [Design Doc](c_codebase_introspection_spatial_prompting_design_doc.md) (Marshall binary interchange, 4-Event Structural Diff, Sticky Spatial Layout, Spatial Prompt Compiler), [Iteration-Loop Plan](iteration_loop_plan.md) (`auto_watch`, line-range annotations, `MOD` overlay), [Minimal 2D Rendering API](minimal_2d_rendering_api.md) (instanced SDF rects), and [Unity/C# Roadmap](PLAN_UNITY_CSHARP.md).

---

## Design Principles

1. **Separate Layout, Color Lens, and Filter Predicates.** Don't bake coloring and filtering into ad-hoc booleans. A single `LensMode` controls card tinting/badges, and a composable `FilterState` controls what is dimmed or hidden — across *all* views (`Arch`, `Structs`, `Classes`, `Codepath`, and `Buoyancy`), with clean extension points for future Unity filters (`.asmdef`, `ScriptableObject`, `HOT`).
2. **Preserve Spatial Muscle Memory by Default.** Heatmaps, diff status, and blame work as non-destructive overlays on existing layouts; the **Buoyancy / Sediment** spatial sort is an explicit opt-in view/sort mode.
3. **Zero-Checkout Git Reads & Native Marshall Storage.** Never mutate the user's working tree (`git checkout` is forbidden). Read history and historical blobs via `git log`, `git diff`, `git blame --porcelain`, and `git cat-file --batch`. Persist structural diffs in Marshall binary format (`diff.marshal` via `bin/diff_contracts`), never JSON.
4. **Sticky / Anchored Layout Stability During Scrubbing.** Generalizing the design doc's Sticky Spatial Layout, never re-run Louvain/Sugiyama independently per commit during timeline scrubbing — anchor surviving nodes to a stable supergraph/HEAD layout so cards fade/grow/shrink cleanly instead of teleporting.
5. **SDF-First Rendering & Prompt Compiler Integration.** All new card tints, birth/death halos, author-share strips, and strata bands must render cleanly through the GPU instanced SDF renderer (`sdf_renderer.cpp`) to hold 60 fps on Ramshackle-scale graphs. Right-clicking any diff anomaly, sprouted/severed edge, fossil, or blame line feeds directly into the Spatial Prompt Compiler with concise, no-code-bloat quick-prompts.
6. **Graceful Degradation.** Non-git directories, shallow clones, and huge repos (>10k commits) must never block the UI thread; all git queries run asynchronously with bounded commit windows (default `500` commits, expandable on demand).

---

## Execution Workflow & Milestone Benchmark Gate

Every phase/milestone in this plan MUST follow this workflow before moving to the next milestone:

1. **Pre-Milestone Baseline:** Check the latest recorded entry in [perf_history.txt](perf_history.txt).
2. **Implement & Integrate:** Build the milestone's files cleanly with zero new compiler warnings (`-Wall -Wextra`). Ensure `st.auto_watch` refreshes any new git/diff state asynchronously without resetting camera, view, lens, or selection.
3. **Build & Correctness Gate:** Run `make -j$(nproc) all && make test` and verify zero errors (including non-git `samples/packet_demo`).
4. **Mandatory Timing & Memory Profiling:** Measure wall time, CPU%, and peak RSS (`/usr/bin/time -v`) on both **ManagerC** (C/C++, 17 TUs) and **Ramshackle** (Unity C#, 1,187 files):
   - `bin/introspect` on ManagerC: cold (`MC_NO_CACHE=1`), incremental (1 `.cpp` touched), and warm (17/17 cached).
   - `bin/viewer <marshal> --headless-check` on ManagerC and Ramshackle (load + layout wall time and peak RSS).
   - Async git history / diff wall time (logged via `MC_PROF_SCOPE` or `MC_DEBUG=1`).
   - Canvas frame time (mean & p95 ms at macro + mid zoom via `F3` profiler HUD / headless script).
5. **Append to [perf_history.txt](perf_history.txt) & Regression Evaluation:** Append a new timestamped block to [perf_history.txt](perf_history.txt) with the timings, peak RSS, and a short `Verdict:` evaluating whether a substantial regression occurred against the previous milestone and baseline:
   - **Timing regression threshold:** `> +15%` wall-time increase on `introspect` or `viewer --headless-check`, or `> +2.0 ms` increase in canvas frame time.
   - **Memory regression threshold:** `> +15%` or `> +50 MB` peak RSS increase.
   - If a substantial regression is detected, **stop and either optimize it back within budget or explicitly document the trade-off and get user sign-off** before starting the next milestone.
6. **Visual Verification & Commit:** Verify affected views/lenses with `--script` screenshots or interactive launch, then **commit the milestone** (including the updated `docs/perf_history.txt`, recording the commit hash cleanly).

---

## Core Data Model (`src/viewer/git_history.h`, `src/viewer/viewer_state.h`)

### 1. Unified Lens & Filter State (`viewer_state.h`)
```cpp
enum class ColorLens {
    Role = 0,          /* Default: Entry / Public / Static / Struct / Header */
    DiffStatus,        /* Added (green) / Modified (amber) / Deleted ghost (red) */
    ActivityHeat,      /* Thermal ramp: churn frequency weighted by recency */
    AgeSediment,       /* Cold slate-blue (ancient) -> warm gold/orange (recent) */
    BlameAuthor,       /* Categorical author palette (or Human vs Agent) */
    Language,          /* C / C++ / C# / Python / ASM */
};

enum class DiffScope {
    WorkingTree = 0,   /* HEAD vs working tree (default) */
    LastCommit,        /* HEAD~1..HEAD */
    BranchVsMain,      /* merge-base(main/master, HEAD)..HEAD */
    CustomRange,       /* user-picked commit A..B */
};

struct FilterState {
    bool hide_filtered = false;      /* false = dim (alpha 36), true = hide */
    bool changed_only = false;
    bool unused_only = false;
    bool mt_hazard_only = false;
    bool has_notes_only = false;
    bool has_doc_only = false;
    int  active_lang = 0;            /* 0 = All */
    int  author_idx = -1;            /* -1 = All, -2 = AI Agents, >=0 = specific author */
    float max_age_days = 0.0f;       /* >0: keep files touched within N days */
    float min_age_days = 0.0f;       /* >0: keep fossils untouched for >= N days */
    int  min_loc = 0;
    int  min_struct_bytes = 0;
    bool any_active() const;
};
```

### 2. Git History & Blame State (`src/viewer/git_history.h`)
```cpp
struct GitAuthor {
    std::string name;
    std::string email;
    bool is_agent = false;           /* heuristic: bot/agent/claude/cursor/copilot/co-authored trailer */
    uint32_t color_rgba = 0;         /* stable categorical color */
    int total_commits = 0;
    int total_lines_touched = 0;
};

struct CommitMeta {
    std::string hash;                /* 40-char SHA */
    std::string short_hash;          /* 7-char SHA */
    std::string subject;
    int64_t timestamp = 0;           /* unix epoch seconds */
    int author_idx = -1;
    int files_changed = 0;
    int lines_added = 0;
    int lines_deleted = 0;
    /* Per-commit file deltas (populated from git log --numstat) */
    struct FileDelta {
        int file_idx;                /* index into st.idx.files, or -1 if deleted/unindexed */
        std::string rel_path;
        int added;
        int deleted;
        char status;                 /* 'A', 'M', 'D', 'R' */
    };
    std::vector<FileDelta> deltas;
};

struct FileHistoryStats {
    int64_t first_touch_ts = 0;
    int64_t last_touch_ts = 0;
    int commit_count = 0;
    int commits_7d = 0;
    int commits_30d = 0;
    int lines_added = 0;
    int lines_deleted = 0;
    float recency_score = 0.0f;      /* [0..1]: exp(-age_days / tau) */
    float heat_score = 0.0f;         /* [0..1]: normalized recency-weighted churn */
    float thrash_score = 0.0f;       /* [0..1]: burst edits in short time windows */
    bool is_fossil = false;          /* old (>180d) + large + high incoming fan-in */
    int dominant_author = -1;
    std::vector<std::pair<int, float>> author_shares; /* (author_idx, fraction [0..1]) */
};

struct BlameLineInfo {
    std::string short_hash;
    int author_idx = -1;
    int64_t timestamp = 0;
    std::string summary;
};

struct FileBlameCache {
    bool loaded = false;
    std::vector<BlameLineInfo> lines; /* 1-based line -> lines[ln - 1] */
};
```

### 3. Structural Diff State (`src/viewer/git_diff.h`)
```cpp
enum class DiffKind : uint8_t { Unchanged = 0, Added, Modified, Deleted };

struct StructDiffDelta {
    int size_delta_bytes = 0;        /* e.g. +16B */
    int pad_delta_bytes = 0;         /* e.g. +8B padding */
    std::vector<std::string> added_fields;
    std::vector<std::string> removed_fields;
};

struct DeltaEdge {
    int from_node = -1;
    int to_node = -1;
    uint32_t kind = 0;               /* EDGE_CALL / READ / MUTATE */
    DiffKind diff = DiffKind::Added; /* Added (sprouted) or Deleted (severed) */
    bool is_layer_violation = false; /* new edge from lower/foundation tier -> higher tier */
};

struct AgentWatchdogReport {
    int touched_subsystems = 0;      /* blast radius */
    int added_unused_count = 0;      /* orphan sprawl */
    int bloated_structs = 0;
    int bloated_funcs = 0;
    int thrashing_files = 0;
    int layer_violations = 0;
};
```

---

## Phased Implementation Plan

### Phase 1 — Git History Engine, Unified Lens/Filter Bar, and Buoyancy View

**New Files:**
- `src/viewer/git_history.h`
- `src/viewer/git_history.cpp`

**Modified Files:**
- `Makefile` (add `src/viewer/git_history.cpp` to `VIEWER_SRCS`)
- `src/viewer/viewer_state.h` (add `ColorLens`, `FilterState`, `GitHistoryState`, `ViewMode::Buoyancy`)
- `src/viewer/graph_layout.cpp` (add Buoyancy / Sedimentation layout mode)
- `src/viewer/canvas.cpp` (apply `ColorLens` tinting + `FilterState` dim/hide + heat/age/author badges + strata bands)
- `src/viewer/panels.cpp` (compact Lens & Filter bar + history stats in Inspector)
- `src/viewer/command_palette.cpp` (register all lenses, filters, and `View: Buoyancy (Sediment)` as palette verbs)

**Implementation Details:**
1. **Fast Async History Ingestion (`git_history.cpp`):**
   - Run a single `git -C <root> log -n <max_commits> --numstat --date=unix --format="COMMIT%x09%H%x09%at%x09%an%x09%ae%x09%s"` on a background `std::thread` (default `max_commits = 500`, configurable to `2000` / `All`).
   - Parse into `authors`, `commits`, and `file_stats[file_idx]` (mapping relative paths to `st.idx.files`).
   - Compute per-file:
     - `recency_score = expf(-age_days / tau)` (user-selectable `tau`: `7d`, `30d`, `90d`, `365d`).
     - `heat_score`: sum of `expf(-commit_age_days / tau) * log2f(1 + added + deleted)` normalized to `[0..1]` via 95th percentile so one mega-refactor doesn't crush the rest of the ramp.
     - `thrash_score`: count of commits touching the same file within 48h of a prior commit to that file.
     - `is_fossil`: `age_days > 180 && total_loc >= 100 && incoming_fan_in >= 3`.
2. **Color Lenses (`canvas.cpp`):**
   - **Activity Heat:** perceptual dark-UI thermal ramp (slate `#1E2636` → deep teal → warm amber `#D88A28` → hot vermilion `#E84A2F`) applied to both SDF and ImGui paths.
   - **Age / Sediment:** deep ocean blue (ancient) → muted steel → bright cyan-gold (touched today).
   - **Author / Blame:** categorical muted palette per author + optional 4px stacked author-share bar along the bottom edge of file cards.
   - Show a compact **color legend strip** in the corner of the canvas whenever a non-default lens is active.
3. **Buoyancy / Sedimentation Layout (`graph_layout.cpp`, `ViewMode::Buoyancy`):**
   - **Y-axis = Recency / Heat** (toggleable between *Recency* and *Churn Heat*):
     - Partition files into horizontal **strata bands** (`SURFACE: < 24h`, `ACTIVE: < 7d`, `RECENT: < 30d`, `SETTLED: < 6mo`, `BEDROCK / FOSSILS: > 6mo`), with smooth vertical ordering inside each stratum so hotter cards literally float higher.
   - **X-axis = Subsystem / Coupling** (ordered by cluster + barycenter so coupled modules stay vertically aligned across strata).
   - Fossil cards get a subtle stone/fossil badge when zoomed in; thrashing cards get a pulse/flame indicator.
4. **Unified Filter Bar (`panels.cpp` + `command_palette.cpp`):**
   - Replace scattered checkboxes with a compact, collapsible filter strip (`Lens` dropdown, `Filter` chips for Changed / Unused / Fossils / Recent / Author / Language / Target, and `Dim | Hide` toggle).

---

### Phase 2 — Structural Diff (`A..B`), 4-Event Contract Delta & Agent Watchdog

**Modified Files:**
- `src/diff_contracts.c` (extend existing `diff_contracts` binary to emit the full 4-Event Contract Delta into `diff.marshal` and expose reusable C diff logic if needed)
- `src/viewer/git_diff.cpp` (upgrade from hunk-only to full `DiffScope` + unified hunk text storage + `DiffKind` per file/node + `diff.marshal` loader)
- `src/viewer/viewer_state.h` (add `DiffScope`, `StructuralDiff`, `AgentWatchdogReport`, ghost deleted nodes)
- `src/viewer/graph_layout.cpp` (insert deleted ghost cards/nodes into their prior container slots when diff lens is active)
- `src/viewer/canvas.cpp` (render `ADDED` / `MODIFIED` / `DELETED` borders, sprouted green `+` edges, severed red dashed `-` edges, struct byte/padding delta pills like `+16B / +8B pad`, and 4-event contract badges)
- `src/viewer/panels.cpp` (Diff Scope picker, Agent Watchdog summary card with one-click jump to anomalies, inline `+`/`-` diff hunk viewer in Inspector, and diff-aware quick prompts)
- `src/viewer/main.cpp` (hook `st.auto_watch` to refresh active `DiffScope` and `GitHistoryStats` asynchronously after background re-index)

**Implementation Details:**
1. **Diff Scope Selector:**
   - Support `Working Tree (HEAD)`, `Last Commit (HEAD~1..HEAD)`, `Branch (main..HEAD)`, and `Custom A..B` (picked from commit list).
2. **Fast Structural Diff via `bin/diff_contracts` + `.managerc_tucache`:**
   - For `A..B`, compute `git diff --name-status A B` to get the exact small set of changed files (typically 1–20 files).
   - Extract baseline `A` blobs via `git cat-file --batch` into a temp scratch dir and run `bin/introspect` **only on the changed files** (or reuse cached baseline `.marshal` for `HEAD`), then run `bin/diff_contracts` to produce `diff.marshal` — keeping diff indexing under **~0.3–1.0 s**.
   - Highlight the Design Doc's **4-Event Structural Diff**:
     1. **New Mutator** (function gained write access to a struct/field).
     2. **New Wall Crossing** (sprouted edge crossing a module/subsystem, thread, or pinned boundary — flagged as `is_layer_violation` if Foundation → Top-Level).
     3. **Layout / Wire Change** (struct fields, byte size, or padding/alignment changed → `StructDiffDelta`).
     4. **Signature Change** (public `.h` params, return type, or `const`-ness changed).
   - Match symbols between `Index(A)` and `Index(B)` by stable `sid` (`struct:Name`, `fn:Name`, `file:relpath`):
     - Present only in `B` → `DiffKind::Added`
     - Present only in `A` → `DiffKind::Deleted` (emitted as translucent red ghost card/node)
     - Present in both with changed hunks / signature / size / fields → `DiffKind::Modified`
   - Diff aggregated edges by `(from_sid, to_sid, kind)` → emit `DeltaEdge` list (sprouted `+` in green and severed `-` in dashed red).
3. **Agent Watchdog Panel & Prompt Integration (`panels.cpp`):**
   - When a diff is active, show a compact 1-line anomaly bar in the Overview/Inspector:
     - `Blast radius: N subsystems` | `Orphans: +N unused` | `Bloat: N structs / N funcs` | `Wall crossings: N` | `Thrash: N files`
   - Clicking any anomaly chip filters/focuses those exact nodes. Right-clicking any diff anomaly or sprouted/severed edge offers concise diff-aware quick-prompts (`"Review diff"`, `"Why new coupling?"`, `"Why unused?"`, `"Revert?"`) that flow straight into the Spatial Prompt Compiler.
4. **Inline Hunk Diff in Inspector & Zoomed Bodies:**
   - Store unified diff lines (`git diff -U3`) per changed file; in Inspector's `draw_real_source_box` and canvas zoomed function bodies, highlight `+` lines in soft green and `-` ghost lines in soft red.

---

### Phase 3 — Commit Timeline Scrubber & Anchored-Layout Animation

**New Files:**
- `src/viewer/timeline.h`
- `src/viewer/timeline.cpp`

**Modified Files:**
- `src/viewer/viewer_state.h` (add `TimelineState`: active, commit cursor `t` float for smooth lerp, play/pause speed, anchored positions)
- `src/viewer/canvas.cpp` (render bottom timeline scrubber bar, interpolate card alpha/scale/size and edge sprout/sever fade)
- `src/viewer/main.cpp` (tick smooth scrub interpolation when playing or stepping commits)

**Implementation Details:**
1. **Tier 1 — Fast Macro Timeline (default, 50–500 commits):**
   - Built directly from Phase 1's `git log --numstat` commit list (already in memory!).
   - Reconstructs exact per-commit file existence (`alive`), cumulative `LOC`, cumulative churn, and active commit highlight at any commit index `k` in O(1) via prefix/snapshot checkpoints every 32 commits.
   - Optional `#include` / fast-symbol delta pass via `git cat-file --batch` on background thread for C#/Python/ASM/header includes.
2. **Tier 2 — Full Structural Snapshots (on-demand for last N commits or pinned milestones):**
   - For the selected window (e.g. last 10–20 commits or PR commits), lazily build structural diffs between adjacent commits `k-1 → k` using Phase 2's incremental differ so scrubbing across those commits shows exact function/struct births, deaths, and sprouted/severed call edges.
3. **Anchored Supergraph Layout (No Teleporting):**
   - Union all files/nodes across the scrubbed commit window into one stable layout (surviving nodes keep their exact `HEAD` `(x0, y0)` anchor; historical-only deleted files get deterministic slots next to their former subsystem).
   - As commit cursor `k` moves:
     - **Birth:** card fades `alpha: 0 → 1` and scales `0.88 → 1.0` with a brief green highlight halo.
     - **Mutation:** card height/area smoothly lerps (`dt * 10`) toward the commit's LOC/size, flashing warm amber when touched by commit `k`.
     - **Death:** card turns red and fades `alpha: 1 → 0` over ~0.35 s.
     - **Edges:** newly sprouted edges glow green and settle to normal; severed edges flash dashed red and fade out. *(No misleading edge-target morphing.)*
4. **Timeline Scrubber UI (bottom of canvas, toggleable via `T` or `Ctrl+K`):**
   - Compact commit strip showing commit bars (height = lines changed, color = author / agent vs human).
   - Dragging the scrubber or pressing `[` / `]` steps commits; `Space` toggles playback; hovering any commit tick shows `hash | author | date | subject | +add/-del`.

---

### Phase 4 — Visual `git blame` (File Ownership + Line-Level Gutter)

**Modified Files:**
- `src/viewer/git_history.cpp` (add lazy per-file `git blame --porcelain <file>` loader with LRU cache)
- `src/viewer/canvas.cpp` (render 4px blame gutter on zoomed-in function bodies + author ownership bar on file cards)
- `src/viewer/panels.cpp` (render clickable blame gutter column in Inspector's `draw_real_source_box` with hover tooltip: `hash, author, relative date, commit subject`)

**Implementation Details:**
1. **File-Level Blame (already available from Phase 1):**
   - `ColorLens::BlameAuthor` colors each file card by its dominant author (or Human vs. Agent binary tint) and draws a thin proportional author-share strip along the card's bottom edge.
2. **Line-Level Blame (lazy, cached):**
   - Triggered only when a file is opened in the Inspector or zoomed into function-body LOD.
   - Runs `git -C <root> blame --porcelain -- <rel_path>` on a worker thread, caches `FileBlameCache` by `file_idx`, and invalidates if file mtime changes.
   - Draws a 5px gutter bar on the left of each source line (colored by author or by line age) with a tooltip showing the exact commit that last touched that line — plus a one-click `"Jump to commit in timeline"` action.

---

## Performance Budgets & Edge Cases

| Operation | Target Budget | Strategy |
| :--- | :--- | :--- |
| `git log --numstat` (500 commits, ManagerC / Ramshackle) | **< 250 ms** (async, non-blocking) | Single `git log` process on background thread; UI never stalls |
| Lens switch (`Role ↔ Heat ↔ Age ↔ Blame`) | **< 1 ms** (zero relayout) | Pure per-frame color lookup in `canvas.cpp` |
| Buoyancy layout rebuild | **< 30 ms** (ManagerC) / **< 250 ms** (Ramshackle) | Pre-warmed in background worker thread like other views |
| Incremental structural diff (`HEAD~1..HEAD`) | **< 1.0 s** | Only re-indexes changed TUs via `.managerc_tucache` + `git cat-file --batch` |
| Timeline scrub frame time (60 fps) | **< 4 ms/frame** | Anchored layout + GPU SDF rect renderer (zero relayout per scrub step) |
| Per-file `git blame --porcelain` | **< 50 ms** (lazy, cached) | Loaded on demand for selected/zoomed file only |

**Edge Cases to Handle Cleanly:**
- **Non-git directory:** Disable history/blame/scrubber controls gracefully with a subtle `"Not a git repo"` status.
- **Shallow clone (`--depth=1`):** Detect single-commit history and display `"Shallow clone (1 commit)"` instead of a misleading all-hot heatmap.
- **File renames (`--follow` / `R` status in `--numstat`):** Normalize `{old => new}` paths from `git log --numstat` so renamed files keep their history.
- **AI Agent attribution:** Support configurable author/trailer patterns (e.g. `Co-Authored-By:` or author name matching `claude`, `copilot`, `cursor`, `antigravity`, `bot`, or user-specified regex in config) so Human vs. Agent filtering works out of the box.

---

## Verification Plan
- **Unit / Headless Tests (`make test`):**
  - Verify `git_history` parses ManagerC's own git log cleanly (non-zero commits, valid timestamps, normalized `[0..1]` heat/recency scores, zero crashes on non-git `samples/packet_demo`).
  - Verify `Buoyancy` layout passes `--headless-check` with zero overlapping containers across strata.
  - Verify structural diff detects an added function, modified struct size, and new call edge between two synthetic commits in a temp git repo.
- **Visual / Interactive Checks:**
  - Open ManagerC and Ramshackle, cycle through all `ColorLens` modes, test `Buoyancy` view, test `Dim` vs `Hide` filters, scrub across 50+ commits at 60 fps, and verify `git blame` gutter tooltips in Inspector & zoomed function bodies.
