# ManagerC Iteration-Loop & Polish Plan

## Goal
Resolve the remaining visual/ergonomic friction points (missing labels on short functions, Struct view dead space, and threading hazard reliability/display) and upgrade ManagerC from a static snapshot viewer into a live **AI coding iteration dashboard** that naturally earns a place in the active edit-review-prompt loop.

---

## Milestone 1: Label Consistency, Struct View Packing & Clean `[MT]` Hazard

### 1.1 Consistent Labels on All Functions
- **Root cause:** Short functions (`n.h = 26px`) drop below `bh > 12px` at `45%` zoom (`11.7px`), hiding their labels while taller neighboring functions still render theirs.
- **Changes (`src/viewer/graph_layout.cpp`, `src/viewer/canvas.cpp`):**
  - Set minimum function height to `36.0f` and scale up to `240.0f` using `pow(ratio, 0.85f)` — preserving clear LOC visual hierarchy without creating extreme aspect-ratio outliers.
  - Synchronize label rendering with global zoom LOD (`lod >= 1` / `zoom >= 0.30f`) rather than a per-card `bh > 12px` cliff, clamping `title_sz` cleanly to `std::min(g_title_sz, bh - 4.0f)` so every function card at the same zoom level always renders a readable label.

### 1.2 Eliminate Dead Space in `Structs` View
- **Root cause:** Tall `360px` function cards stretched a few struct tiles, forcing sibling squarified-treemap tiles to inherit oversized bounding boxes with empty margins inside.
- **Changes (`src/viewer/graph_layout.cpp`):**
  - Tightly size each `StructPrimacy` treemap item's area to its actual packed content (`struct_box + packed_fn_grid`) and center/pack functions to fill the allocated tile width cleanly without excess vertical padding.
  - Keep solo structs compact and avoid inflating small tiles to match giant neighbor heights.

### 1.3 Reliable & Clean Threading Hazard Indicator (`[MT]`)
- **Root cause:** `viewer_analyze_boundaries()` previously flagged any struct touched by `main` and any caller of `pthread_create`, ignoring mutex/lock guards and drawing an unexplained red border.
- **Changes (`src/viewer/viewer_state.h`, `src/viewer/graph_layout.cpp`, `src/viewer/canvas.cpp`, `src/viewer/panels.cpp`):**
  - Detect actual thread-entry callbacks (indirect/callback targets of thread-spawning functions or functions named `*_worker` / `*_thread` called via callback) rather than treating the spawner itself as a separate thread.
  - Detect synchronization primitives (`pthread_mutex_lock`, `std::lock_guard`, `std::unique_lock`, `std::mutex`, `atomic_`) inside mutating functions and exclude lock-protected mutations.
  - Store `mt_threads` (names of conflicting thread roots) on `GraphNode`.
  - Display a crisp coral/amber **`[MT]`** pill badge on affected structs (never a red border) and explain the conflicting threads in the hover tooltip and Inspector.

---

## Milestone 2: Line-Range Annotations & Auto-Copy Workflow

### 2.1 Line-Range Annotation Support in Core & Prompt Packer
- **Changes (`include/core.h`, `src/core.c`):**
  - Add `uint32_t line_start, line_end;` to `Annotation` (`0` = whole symbol).
  - In `core_pack_prompt()`, when `line_start > 0`, emit `## N. Lines \`file:start-end\` (in \`fn\`)` with only that exact source slice (plus 2 lines of surrounding context) instead of dumping an entire 1000-line function.

### 2.2 Click / Shift-Click Line Selection in Inspector Source View
- **Changes (`src/viewer/viewer_state.h`, `src/viewer/panels.cpp`):**
  - Make every line in `draw_real_source_box()` selectable (`click` selects a single line, `Shift+click` extends to a range `sel_line_start..sel_line_end`, clicking again clears).
  - Highlight selected lines in Prospero accent blue and display a compact action row (`Lines X-Y: Explain | Why? | Custom Note... | Clear`) that attaches notes directly to that exact line range.

### 2.3 Zero-Friction Auto-Copy
- **Changes (`src/viewer/viewer_state.h`, `src/viewer/panels.cpp`, `src/viewer/command_palette.cpp`):**
  - Add `bool auto_copy_prompt = true;` toggleable in the Prompt Tray and Command Palette.
  - Whenever an annotation is added or removed while `auto_copy_prompt` is enabled, automatically rebuild the Markdown prompt and copy it to the system clipboard so it's immediately ready for `Ctrl+V` in chat.

---

## Milestone 3: Live `git diff` Change Overlay, Blast-Radius Filter & Auto-Watch

### 3.1 Lightweight `git diff` Parser
- **Changes (`src/viewer/git_diff.cpp`, `Makefile`, `src/viewer/viewer_state.h`):**
  - Run `git -C <project_dir> diff --unified=0 HEAD` (plus untracked files via `git status --porcelain`) to collect modified `(rel_path, line_start..line_end)` hunks.
  - Map changed hunks to `st.file_changed[file_idx]`, `st.node_changed[node_idx]`, and `st.node_blast_radius[node_idx]` (1-hop callers/callees/mutators of changed nodes).

### 3.2 Visual Change Overlay & `Changed` Filter
- **Changes (`src/viewer/canvas.cpp`, `src/viewer/panels.cpp`, `src/viewer/command_palette.cpp`):**
  - Draw a crisp green/amber **`MOD`** pill badge on modified files (macro view) and modified functions/structs (detail view).
  - Add a **`Changed (N)`** filter toggle in the toolbar and Command Palette (`Filter: Toggle Changed Only (Git Diff)`) that highlights modified symbols + their 1-hop blast radius while dimming untouched code.

### 3.3 Non-Blocking Auto-Watch on File Save
- **Changes (`src/viewer/main.cpp`, `src/viewer/viewer_state.h`, `src/viewer/command_palette.cpp`):**
  - Poll source/header mtimes every 1.5s when `st.auto_watch` is enabled (and not already indexing).
  - When a file changes on disk (e.g., right after an AI edit), automatically trigger background re-indexing + git diff refresh while preserving the current view mode, camera, and selection.

---

## Verification Plan
1. `make -j$(nproc) test` passes with zero errors.
2. Headless `--script` screenshot verification across:
   - `Architecture` macro & mid zoom (`MOD` badges, `Changed` filter, consistent labels on tiny functions, clean `[MT]` badge).
   - `Structs` view at macro & mid zoom (no dead space, proportional LOC heights, all labels visible).
   - Inspector line-range selection + packed prompt token count verification.
3. Launch `./bin/viewer /home/munashe/Projects/ManagerC` for live interactive inspection.
