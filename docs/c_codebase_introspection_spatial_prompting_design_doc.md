# C Codebase Introspection & Spatial Prompting Tool

**Design Document & Implementation Plan**

## 1. Objective

Replace manual `grep`/`ls` exploration and noisy line-by-line `git diff` reviews with a **zero-token, deterministic, native C codebase X-ray**. The tool provides:

1. **High-signal architectural visibility** (true field-level struct ownership, algorithmically discovered API/thread/process boundaries, and structural diffs).
2. **Semantic zoom** from high-level subsystems down to inline function bodies.
3. **A spatial prompt compiler** that turns clicks and short notes on graph elements into surgical, token-lean LLM prompts copied straight to the system clipboard for pasting into an agent harness.

## 2. System Architecture (3-Part Native Pipeline)

Runs locally with no browser, no database, no server, no JSON, and no LLM calls. All machine-to-machine interchange and disk storage uses **Eskil Steenberg's Marshall binary format** (`.marshal`).

| Component | Tech / Input | Responsibility |
| :--- | :--- | :--- |
| **`introspect`** | C + `libclang` + `compile_commands.json` | Parses C translation units (optionally merging multiple build configs with platform tags like `[WIN]`/`[LINUX]`), runs algorithmic boundary/thread/protocol discovery, and writes `codebase_index.marshal`. |
| **`diff_contracts`** | C + Previous & current `codebase_index.marshal` | Computes a structural delta focused strictly on ownership, layout, and boundary changes; writes `diff.marshal`. |
| **`viewer`** | Native App (leaning **Dear ImGui** over the C core; GTK or custom renderer as alternatives) | Unpacks `codebase_index.marshal`, `diff.marshal`, and `pins.marshal` in native memory; runs graph queries, PageRank, and prompt packing; renders the multi-zoom canvas; copies prompts via clipboard hotkey/button. |

## 3. Core Data, Contracts & Algorithmic Boundary Discovery (`introspect`)

All elements are keyed by **stable Symbol IDs** (e.g., `fn:sim_step`, `field:Packet.flags`, `edge:ui.c->sim.c:sim_step`) rather than line numbers so notes and pins survive code edits.

* **API Boundaries:** Distinguish public `.h` / `extern` declarations from `static` internals; flag every cross-module call edge.
* **True Mutation & Ownership:** Don't rely solely on `const` signatures—walk function bodies in `libclang` for actual lvalue writes (`MemberExpr`/`ArraySubscriptExpr` assignments, `++`/`--`, or non-`const` args to known mutators) to classify `INIT/DESTROY`, `READ`, `MUTATE`, `OUT`, and `CALLBACK` accurately at the field level.
* **Indirect Edges (Function Pointers):** Track address-of-function expressions (`&fn` assigned to struct fields or passed as args) and render them as dashed indirect edges so callbacks/vtables aren't invisible.
* **Executable Preconditions & Macro Hygiene:** Extract leading `assert(...)` and early-return guards. Record `clang_getSpellingLocation` alongside expansion locations so port rows show macro calls rather than expanded garbage.
* **Struct Layouts:** Record field names, types, byte offsets, and `sizeof`/alignment via `libclang`.
* **Algorithmic Boundary Discovery (Zero Manual Config):**
  * **Subsystems:** Inferred via directory/file-prefix structure and Louvain/Leiden community detection.
  * **Thread Boundaries:** Detect thread spawns (`pthread_create`, `CreateThread`, `thrd_create`, etc.), propagate "thread colors" down call graphs, and flag any `struct` touched by **2+ threads with at least one `MUTATE` edge**.
  * **Process / Protocol Gateways:** Detect standard I/O and IPC sinks (`send`/`recv`, `write`/`read`, shared memory, pipes) and track crossing wire structs/enums and sizes.
* **UI-Pinned Design Intent (`pins.marshal`):** Pin boundaries directly in the UI—group nodes into named subsystems, mark forbidden-edge rules (e.g., *forbid `Audio` → `UI`*), or mark **Sync / Channel** boundaries (e.g., lock-free queues/ring buffers) to stop thread-color propagation and silence expected cross-thread mutations. Flag disappeared pinned symbols with an **Orphaned Pins** badge and 1-click fuzzy rebind after refactors.

## 4. Visual Design & Semantic Zoom (`viewer`)

Built as a fast native desktop app (primary candidate: **Dear ImGui** using `ImDrawList` for the 2D canvas, with indexing/graph/Marshall logic in clean C). Bake 3–4 discrete font sizes (one per zoom level) or use SDF fonts so semantic zoom stays crisp.

### Sticky Spatial Layout
Run clustering and layout once to establish initial coordinates and save them in `pins.marshal`. On re-index, freeze existing nodes, place only newly added nodes near their primary neighbors, and show a subtle drift indicator if a node's algorithmic cluster diverges from its pinned zone.

### Three Zoom Levels (One Underlying Graph)

1. **Level 1 — Conceptual / Subsystem Map (Zoomed Out):**
   * Discovered or user-pinned subsystems wrapped in soft concave hulls.
   * **Bundled contracts** (e.g., `3 reads · 1 mutator · 2 structs`) crossing explicit boundary walls.
2. **Level 2 — Struct-Centric Ownership View (Mid-Zoom):**
   * Core `struct`s act as primary anchor nodes ("gravity wells") with functions clustered around them.
   * Color-coded edges (`READ` vs `MUTATE` vs `INIT/DESTROY`, dashed for indirect callbacks) expose ownership violations and multi-thread hazards.
3. **Level 3 — Function Port-Row Skeleton & Inline Body (Zoomed In):**
   * **Port-Row Skeleton:** Shows *only* lines interacting with the outside world (params, struct/global reads/writes, `assert()` guards, outbound calls, returns).
     * *Left ports:* Inbound (callers, params, reads). *Right ports:* Outbound (writes, calls, returns).
     * *Gutter markers:* `?` for conditional (`if`/`switch`) and `↻` for inside a loop.
     * *Anti-clutter:* Group repeated writes/calls to the same target (`state->pos [3 writes]`) until expanded.
   * **Full Body (Floating Lens):** Unfolds local lines *between* pinned port rows inside a floating overlay (dimming the background) to prevent layout thrashing.

### Navigation & High-Signal Diffing

* **Focus-First UX:** 1-hop active focus, breadcrumb history, pinned nodes tray, and bidirectional sync with a source pane.
* **4-Event Structural Diff Overlay:** Dim unchanged code and highlight only:
  1. **New Mutator** (function gained write access to a struct/field).
  2. **New Wall Crossing** (new edge across a module, thread, or process boundary—or a violation of a UI-pinned rule).
  3. **Layout / Wire Change** (struct fields, size, or alignment changed).
  4. **Signature Change** (public `.h` params or `const`-ness changed).
* **Overlays:** Diff-only filter toggle, 1–2 hop blast-radius highlighting, and git-churn / fan-out heatmaps.

## 5. Spatial Prompt Compiler (Click-to-Annotate)

Clicking any node, struct field, edge, bundled edge, port row, or shift-clicked **shortest path** attaches a short user note. Triggering **Pack & Copy** (button or hotkey) compiles a deduplicated Markdown prompt natively and copies it to the system clipboard.

* **Zoom-Aware Evidence Packing:**
  * *Subsystem box:* Public `.h` API only.
  * *Bundled edge / Wall violation:* Crossing signatures, structs, and exact call-site lines.
  * *Struct / Field:* Struct definition + list of all mutator sites.
  * *Port row:* Exact line, expression, and surrounding AST branch.
* **Smart Context Budget:** Seed **Personalized PageRank** with annotated nodes to auto-attach top-ranked neighboring signatures up to a token cap, with a **live token counter** (`chars / 4`) and per-symbol toggles (`Full Body` → `Port Skeleton` → `Signature Only`).

## 6. Explicit Non-Goals (What to Skip)

* **Browser / Web / WASM stack:** Heavyweight dependency; keep everything native.
* **JSON & hand-edited config files:** Use `.marshal` for interchange/storage and capture design intent directly in the UI.
* **Live force-directed physics on every click:** Destroys spatial memory; use sticky coordinates.
* **3D graphs:** Poor readability and tedious edge clicking.
* **LLM-generated node summaries on index:** Burns tokens, adds latency, and goes stale.

## 7. Phased Build Plan

### Phase 1 — Core Native X-Ray & Basic Prompt Packer (Highest ROI)
* Build `introspect` (`libclang` + Marshall) to extract structs (fields + sizes), functions, body-level read/write mutation edges, indirect function-pointer edges, call edges, and spelling-location source slices into `codebase_index.marshal`.
* Build native `viewer` (Dear ImGui shell over C core) with **Level 2 (Struct-Centric Clusters)**, sticky layout, 1-hop focus navigation, and click-to-annotate **Pack & Copy** (button + hotkey to clipboard).

### Phase 2 — Algorithmic Boundaries, UI Pinning & Port-Row Skeleton
* Add algorithmic subsystem clustering, thread-color propagation (+ multi-thread mutation warnings), and I/O/IPC protocol gateway detection to `introspect`.
* Add **UI boundary & Sync/Channel pinning** (`pins.marshal` + Orphaned Pins rebind), **Level 1 (Subsystem Map with bundled edges)**, and **Level 3 (Port-Row Skeleton with `?`/`↻` markers + Floating Lens)**.

### Phase 3 — Structural Diffs & Smart Packing
* Build `diff_contracts` (outputting `diff.marshal`) and add the **4-Event Diff Overlay**, diff-only toggle, and blast-radius highlighting.
* Add **shift-click path selection**, **Personalized PageRank** context ranking, git-churn heatmaps, multi-config platform merging, and the live token budget bar.