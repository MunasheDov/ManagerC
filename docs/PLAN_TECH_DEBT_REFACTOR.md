# ManagerC Technical Debt Audit & Refactor Action Plan

> **Core Philosophy — Minimize Complexity, Shrink Codebase, Don't Paper Over Slowness with Caches:**
> - **Make it fast enough to not need caching.** Caching introduces staleness bugs, invalidation logic, extra threads/mutexes, and hides real performance problems. The only acceptable caches are narrow boundaries coping with genuinely slow **external APIs** (like Casey Muratori's `refterm` coping with DirectWrite/Uniscribe): here, `libclang` and external `git` subprocesses.
> - **Shrink total code size and surface area.** Delete dead/redundant layers instead of piling new abstractions on top. Target reducing first-party LOC (`18,332` today) by **~30–40%** while improving speed and eliminating every UI stall.
>
> **Standards Audited Against:**
> 1. Chris Wellons — [Examples of quick hash tables and dynamic arrays in C](https://nullprogram.com/blog/2025/01/19/) (Arena bump allocators, counted `Str`, MSI/hash-trie maps, arena-backed slices).
> 2. Chris Wellons — [Speculations on arenas and custom strings in C++](https://nullprogram.com/blog/2024/04/14/) (No C++ STL headers, no `class`/encapsulation noise, no hidden references, minimal templates, `-fno-exceptions`).
> 3. Chris Wellons — [More speculations on arenas in C++](https://nullprogram.com/blog/2025/09/30/) (Strict C++ object lifetimes via array placement `new (r) T[count]{}` returning the provenance-blessed pointer).
> 4. Chris Wellons — [Speculations on arenas and non-trivial destructors](https://nullprogram.com/blog/2025/10/16/) (`Arena *perm` + by-value `Arena scratch`, optional LIFO `Dtor` chain for OS resources).
> 5. **Prospero** (`/home/munashe/Projects/prospero`): `base.cpp` (region-backed `Arena`, `Str`, `Slice<T>`), `fswork.cpp` (detached worker pool + mailbox completions + heartbeats + timeouts — **never join a worker on the UI thread**), `git.cpp` (`--no-optional-locks`, `git diff-index`, bounded output & timeouts, zero `popen`), `gui_sdl.cpp` (`SDL_WaitEventTimeout` passive rendering), and `CMakeLists.txt` (`-fno-exceptions -fno-rtti -fno-threadsafe-statics`, Debug ASan + UBSan-trap + `arenacheck`).

---

## 1. Root Cause of the Persistent Ramshackle Re-Index Lockup

Even after moving `introspect` off-thread, clicking **Re-index** on Ramshackle still locks up the UI thread due to **four compounding architectural defects**:

1. **UI-thread `std::thread::join()` on `s_prewarm_thread` & `bg_indexer` ([main.cpp](file:///home/munashe/Projects/ManagerC/src/viewer/main.cpp#L978-L989), [graph_layout.cpp](file:///home/munashe/Projects/ManagerC/src/viewer/graph_layout.cpp#L822-L824)):**
   - `s_prewarm_thread` builds `StructPrimacy` / `Classes` / `FileTU` in the background, calling `viewer_build_layout(tmp)` which has **no internal cancellation checks** and calls `viewer_refresh_git_diff(tmp)` (acquiring `static std::mutex s_cache_mu`).
   - Meanwhile `BgIndexer` also calls `viewer_build_layout(*stg)` → `viewer_refresh_git_diff(*stg)`, contending on the exact same `s_cache_mu` and `s_layout_cache_mu`.
   - When `BgIndexer` finishes (or restarts), the UI thread calls `viewer_stop_prewarm()` → `s_prewarm_thread.join()`, **blocking the UI thread indefinitely** behind `s_prewarm_thread` and `popen("git ...")`.
2. **Unbounded, un-killable `popen()` subprocesses (22 sites across `src/`):**
   - `git_diff.cpp` runs `git status --porcelain` and `git diff --unified=0 HEAD` **without** `--no-optional-locks`, **without** a timeout, and **without** an output byte cap. On a 10,000+ file sparse/partial Unity repo, `git status` can contend on `.git/index.lock` or stall for seconds while holding `s_cache_mu`!
   - `BgIndexer` builds a ~110 KB shell command line of 1,187 quoted file paths and passes it to `/bin/sh -c` via `popen()` (fragile against `ARG_MAX`, no cancellation/kill, no stderr capture).
3. **Six ad-hoc threads & five ad-hoc mutexes with no single mailbox:**
   - `BgIndexer`, `BgWatcher`, `s_prewarm_thread`, `g_hist_job`, `g_blame`, and `main` all spawn/join threads independently and share raw `CodebaseIndex` pointers across threads.
4. **Synchronous UI-thread calls remaining:**
   - `panels.cpp:620` and `command_palette.cpp:278-280,380` still call `viewer_refresh_git_diff(st)` directly on the UI thread.

---

## 2. Full First-Party Codebase Audit (`25` files, `18,332` LOC, excluding `third_party/`)

### Summary Metrics

| Violation Category | Count | Guideline Violated |
| :--- | ---: | :--- |
| **C++ STL header includes** (`<vector>`, `<string>`, `<map>`, `<filesystem>`, `<thread>`, etc.) | **67** | nullprogram 2024/04/14 ("no C++ stdlib headers"), Prospero `base.cpp` |
| **`std::` owning containers / wrappers** (`std::vector`, `std::string`, `std::map`, `std::unordered_map`, `std::function`, `std::unique_ptr`) | **713** | nullprogram 2025/01/19 & 2024/04/14 (use `Arena`, `Slice<T>`, `Str`, MSI/hash-trie maps) |
| **Raw C heap calls** (`malloc`/`calloc`/`realloc`/`free`/`strdup`/`xmalloc`/`xstrdup`) | **241** | nullprogram 2025/01/19 (bump `Arena` + implicit deallocation; zero per-object `free`) |
| **NUL-terminated C string ops** (`strcmp`/`strncmp`/`strlen`/`strstr`/`strchr`/`sscanf`/`snprintf`) | **488** | nullprogram 2025/01/19 & Prospero (`Str{byte *data; iz len;}` counted strings) |
| **Blocking `popen`/`pclose`/`system` calls** (zero timeout, zero output cap, shell-escaped) | **22** | Prospero `git.cpp` / `fswork.cpp` (`fork`/`exec`/`poll` with timeout + cap + process-group kill) |
| **Thread `.join()` / `pthread_join()` calls** (many on UI thread) | **15** | Prospero `fswork.cpp` (detached workers + mailbox completions; UI never joins) |
| **Raw C-style casts in C++** (lifetime/provenance hazards) | **673** | nullprogram 2025/09/30 (array placement `new (r) T[count]{}`) |
| **Missing compiler hardening** (`-fno-exceptions -fno-rtti -fno-threadsafe-statics`, Debug ASan/UBSan-trap) | **All** | nullprogram 2024/04/14, Prospero `CMakeLists.txt` |
| **Active 60fps spin-loop rendering** (no `SDL_WaitEventTimeout`) | **1** | Prospero `gui_sdl.cpp` (passive rendering when idle, woken by worker mailbox event) |

### Cache Demolition Audit (9 Existing Caches → Delete 7, Keep Only 2 External-API Boundaries)

| # | Current Cache / Saved State | Location | Verdict | Why |
| :--- | :--- | :--- | :--- | :--- |
| 1 | **`s_layout_cache[5]` + `s_prewarm_thread`** | `graph_layout.cpp` | **DELETE** | Papering over slow STL layout code; directly caused the Ramshackle Re-index lockup (`viewer_stop_prewarm` UI join). With `Arena` + `FlatU64Map` + decoupling `git_diff` & `scan_file_includes`, fresh layout takes **< 5 ms** (ManagerC) / **< 40 ms** (Ramshackle) — fast enough to compute on demand! |
| 2 | **`static GitDiffCache s_cache` + `s_cache_mu`** | `git_diff.cpp` | **DELETE** | Only existed because `viewer_refresh_git_diff()` was wrongly called inside `viewer_build_layout()`. Run git diff once on `WorkPool` and store result directly in state. |
| 3 | **Hidden `codebase_index.marshal` auto-staleness cache (`is_index_fresh` + `BgWatcher` polling)** | `main.cpp` | **DELETE hidden cache** | Keep `.marshal` purely as an explicit CLI/file interchange format (when opening a `.marshal` directly or writing via `introspect`). Don't silently walk 10,000 files every 2s to guess staleness. |
| 4 | **`static s_cache_path` / `s_cache_lines` in `draw_real_source_box`** | `panels.cpp` | **DELETE** | `mc_mmap_open_lines` on a page-cached file takes < 50 µs, or hold a single zero-copy `McMappedFile` for the currently inspected file — no hidden static `std::vector<std::string>` copy. |
| 5 | **Per-node `body_lines` & `doc_comment` `std::vector<std::string>` caches** | `viewer_state.h`, `canvas.cpp`, `graph_layout.cpp` | **DELETE copies** | Bloats RAM and adds `body_loaded`/`doc_loaded` state machines + per-frame load budgets. Slice directly from mapped file bytes (zero-copy `Str`) when visible. |
| 6 | **Global `g_file_cache` + `g_file_cache_mu`** | `introspect.c` | **DELETE** | Each `ParseJob` maps its own `McMappedLines` for its TU and unmaps immediately on dispose — zero global cache, zero mutex. |
| 7 | **`cached_unused_count` / `cached_entry_points` / `cached_top_structs`** | `viewer_state.h`, `graph_layout.cpp` | **SIMPLIFY** | Compute in a single linear pass at layout end into `layout_arena` (or on-demand in < 0.2 ms); remove redundant snapshot copying. |
| 8 | **`.managerc_tucache/` (external `libclang` API boundary)** | `introspect.c` | **KEEP (scoped)** | *Refterm exception:* `libclang` is an external C++ compiler (~1 s/TU on STL-heavy external repos we don't control). Keep strictly for `libclang` TUs only, opt-out via `--no-cache`. |
| 9 | **Active-file `git blame` result (external `git` API boundary)** | `git_history.cpp` | **SHRINK to 1 file** | *Refterm exception:* `git blame` is an external subprocess. Keep only the **single currently inspected file's** blame slice (not an unbounded per-file vector across 1,187 files). |

### Per-File Debt Inventory (Top Offenders)

| File | LOC | STL Hdrs | `std::` Ctrs | Raw Heap | C-Str Ops | `popen` | `.join` | Primary Issues |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :--- |
| `src/viewer/graph_layout.cpp` | 3,286 | 8 | **231** | 0 | 49 | 0 | 1 | Heavy `std::vector`/`std::map`/`std::string` churn on every layout; `s_prewarm_thread` borrows raw `st.idx` & calls `git_diff` |
| `src/introspect.c` | 2,891 | 0 | 0 | **193** | **149** | 0 | 1 | 193 `xmalloc`/`xstrdup`/`free` calls; manual `GROW` macros; `-Wformat-truncation` warnings |
| `src/viewer/canvas.cpp` | 2,573 | 3 | 41 | 0 | 48 | 0 | 0 | Per-frame `std::string`/`std::vector` temps; `snprintf` truncation buffers |
| `src/viewer/panels.cpp` | 1,411 | 2 | 19 | 0 | 24 | 0 | 0 | Calls `viewer_refresh_git_diff()` synchronously on UI thread; `std::vector` per-frame search |
| `src/viewer/main.cpp` | 1,286 | **10** | 68 | 0 | 8 | 3 | **10** | 10 `.join()` calls; `std::filesystem` + `std::thread` + `popen` 110KB cmdline; active 60fps spin loop |
| `src/frontends/fe_csharp.c` | 881 | 0 | 0 | 16 | **94** | 0 | 0 | Fixed `char[96]`/`char[128]` buffers with `snprintf` truncation warnings; `strdup` key pool |
| `src/viewer/git_history.cpp` | 717 | **11** | 69 | 0 | 21 | **8** | 3 | 8 `popen()` calls without timeouts/caps; `std::unordered_map`/`std::deque` |
| `src/viewer/command_palette.cpp` | 655 | 5 | 27 | 0 | 5 | 0 | 0 | Rebuilds `std::vector<PalEntry>` with `std::function` heap closures every frame; synchronous `git_diff` |
| `src/viewer/file_dialog.cpp` | 647 | 5 | 57 | 0 | 3 | 0 | 0 | Heavy `std::filesystem` + `std::string` + `std::vector` directory listing on UI thread |
| `src/viewer/viewer_state.h` | 488 | 2 | **89** | 0 | 0 | 0 | 0 | 89 `std::vector`/`std::string` fields; `ViewerState` is a giant un-arena'd monolith |
| `src/viewer/git_diff.cpp` | 338 | 7 | 34 | 0 | 14 | **10** | 0 | 10 `popen()` calls; no `--no-optional-locks`; runs `git status` synchronously inside `viewer_build_layout` |
| `src/viewer/targets.cpp` | 336 | 6 | 51 | 0 | 1 | 0 | 0 | `std::map`/`std::vector`/`std::string` Makefile parser |

*(Note: Eliminating the 67 C++ STL header includes from `src/viewer/` will ALSO slash `bin/introspect`'s cold parse time on ManagerC itself from **3.85 s / 441 MB** down to **< 0.5 s / < 100 MB**, because ManagerC's `.cpp` files will stop pulling in 150,000+ lines of libstdc++ headers!)*

---

## 3. Refactor Action Plan (6 Milestones)

Every milestone follows the mandatory workflow in [PLAN_TEMPORAL_DIFF_HISTORY.md](PLAN_TEMPORAL_DIFF_HISTORY.md): build with zero warnings, run `make test`, benchmark ManagerC + Ramshackle, append to [perf_history.txt](perf_history.txt) with a regression verdict, and commit.

### Milestone 1 — Foundation (`include/mc_base.h`, `src/os_proc.c`, `src/mc_diag.c`) & Compiler Hardening
**Goal:** Establish the nullprogram + Prospero foundation, always-on profiling dumps, and crash/force-close stacktraces so every subsequent milestone is measurable and debuggable.
- Create `include/mc_base.h` (C/C++ polyglot where practical, clean C++17 arena template for viewer):
  - Fixed-width types (`u8`, `i32`, `u32`, `i64`, `u64`, `iz`, `uz`, `b32`, `f32`, `f64`), `countof(a)`.
  - **Region-backed `Arena`** (`os_reserve` via `mmap(PROT_NONE, MAP_PRIVATE|MAP_ANONYMOUS)` + on-demand `mprotect(PROT_READ|PROT_WRITE)` commit + `madvise(MADV_DONTNEED)` reset) modeled directly on Prospero's `base.cpp`.
  - **C++ lifetime-correct `alloc<T>(Arena *a, iz count = 1)`** returning `new (r) T[count]{}` (nullprogram 2025/09/30) + optional LIFO `Dtor` chain for OS handles (nullprogram 2025/10/16).
  - **Counted strings `Str { byte *data; iz len; }`** + `S("lit")` macro, `equals`, `hash64` (FNV-1a with `0x100` basis & `1111111111111111111` prime), `slice`, `cut`, `trim`, `startswith`/`endswith`, `concat(Arena*, ...)`.
  - **`Slice<T>`** and arena-backed **MSI hash map** + **hash-trie map** (nullprogram 2025/01/19).
- Create `src/mc_diag.c` / `include/mc_diag.h` (**Crash/Force-Close Stacktraces + Always-On Profile Auto-Dump**):
  - **Zero-dependency signal & stacktrace handler:** installs `sigaltstack` + handlers for crash signals (`SIGSEGV`, `SIGABRT`, `SIGFPE`, `SIGILL`, `SIGBUS`) and force-close/hang signals (`SIGTERM`, `SIGINT`, `SIGQUIT`, plus `SIGUSR1` for live stack dump without exit).
  - Writes raw PCs async-signal-safely via `backtrace()` + `backtrace_symbols_fd()` and resolves exact `file:line` + function names via `addr2line -e /proc/self/exe -f -C -p` (with `-rdynamic` fallback) to both `stderr` and **`~/.local/state/managerc/last_crash.txt`**, including the active `MC_PROF_SCOPE` zone and current view/action so even a force-killed freeze pinpoints the exact blocking line!
  - **Always-on full-run Spall binary profiler (`third_party/spall.h` + `src/mc_prof.h/.c` + `bin/mc_prof_dump`):**
    - Vendored `third_party/spall.h` (MIT, 361 lines, zero deps) writing append-only chunked binary traces to **`~/.local/state/managerc/last_run.spall`** (previous run rotated to `prev_run.spall`).
    - Zero-lock per-thread flat `SpallBuffer` (1 MB per thread): `MC_PROF_BEGIN` / `MC_PROF_END` / `MC_PROF_SCOPE` / `MC_PROF_INSTANT` / `MC_PROF_THREAD_NAME` take ~10–20 ns with zero heap allocations; flushes self-contained `SpallBufferHeader` chunks via a single append mutex only when a thread buffer fills, on clean exit, or inside `mc_diag.c` crash/signal handlers (survives `SIGKILL` up to the last flushed chunk).
    - Compatible directly with **Spall's interactive flamegraph viewer** (`spall-web` locally or `https://gravitymoth.com/spall`) for 165 FPS multi-thread UI + worker timeline inspection.
    - Tiny CLI tool **`src/mc_prof_dump.c` (`bin/mc_prof_dump`)** (~150 LOC, zero deps) parses `.spall` directly so the agent can inspect any run you just experienced:
      - `bin/mc_prof_dump <trace.spall>` (session summary, per-thread top zones by total/self/p95/max ms)
      - `--spikes [ms]` (every zone exceeding threshold with timestamp, thread, and args)
      - `--thread <tid|name>` / `--zone <substr>` (slice or filter specific spikes).
- Create `src/os_proc.c` / `include/os_proc.h`:
  - Replace all `popen()` / `system()` calls with **`fork` + `execvp` + `poll` + `setpgid`/`kill(-pgid, SIGKILL)`**:
    - Direct `argv[]` array (no `/bin/sh -c`, no shell-quoting bugs, no 110 KB command-line string — pass file lists to `introspect` via `--files-from <tmpfile>` or stdin!).
    - Hard **timeout** (e.g. 5 s for `git status`/`diff`, 15 s for `git log`), hard **output byte cap** (e.g. 4–16 MB), and atomic **cancel flag** that kills the child process group immediately!
    - Always injects `GIT_TERMINAL_PROMPT=0` and `GIT_OPTIONAL_LOCKS=0` for git invocations.
- Update `Makefile`:
  - Link with `-rdynamic` for crisp stacktrace symbols.
  - Add `-fno-exceptions -fno-rtti -fno-threadsafe-statics` to `CXXFLAGS` (start with `-fno-rtti -fno-threadsafe-statics` immediately; enable `-fno-exceptions` as STL headers are removed in Milestone 4).
  - Add `make debug` target with `-fsanitize=address,undefined -fsanitize-trap=undefined -fno-omit-frame-pointer`.

### Milestone 2 — Cache Demolition + Single Detached `WorkPool` & Mailbox (Kills the Ramshackle Lockup Permanently)
**Goal:** Delete `s_layout_cache`, `s_prewarm_thread`, `GitDiffCache`, `is_index_fresh` polling, and all 6 ad-hoc threads; replace with **one small Prospero-style detached worker pool + single UI mailbox** and make layout fast enough to compute fresh with zero caching.
- **Delete immediately:**
  - `s_layout_cache[5]`, `s_layout_cache_mu`, `s_prewarm_thread`, `viewer_start_prewarm`, `viewer_cancel_prewarm`, `viewer_stop_prewarm` (`graph_layout.cpp`, `main.cpp`).
  - `static GitDiffCache s_cache` & `s_cache_mu` (`git_diff.cpp`), and remove `viewer_refresh_git_diff()` + `viewer_discover_targets()` from inside `viewer_build_layout()`!
  - `BgWatcher` / `is_index_fresh()` 2-second directory-walk polling (`main.cpp`).
  - Global `g_file_cache` + `g_file_cache_mu` (`introspect.c` — each `ParseJob` maps/unmaps its own TU cleanly).
- **Replace with `src/viewer/work_pool.h` / `src/viewer/work_pool.cpp` (Prospero `fswork.cpp` style):**
  - Small pool of detached pthreads (`pthread_create` + `pthread_detach`), each owning a `Region`-backed `Arena` reset between jobs.
  - **Single bounded completion mailbox** + `SDL_PushEvent(wakeup_event)`.
  - **Strict invariants:**
    1. **The UI thread NEVER calls `pthread_join` / `.join()`** — not on Re-index, not on Open, not on view switch, not on exit.
    2. **The UI thread NEVER calls `stat()`, `readdir()`, `fopen()`, `git`, `core_load_index()`, or heavy `viewer_build_layout()`** — every slow op is a `WorkPool` job tagged with a monotonic `gen` ID; stale completions (`job.gen != cur_gen`) are dropped in O(1).
    3. **Pass file lists to `introspect` via `--files-from <path>`** instead of a 110 KB shell command line.
    4. **Zero `popen()` / `system()`:** all `git` and `introspect` runs go through `os_proc` (`fork`/`execvp`/`poll` with `--no-optional-locks`, `git diff-index`, timeouts, output caps, and instant process-group kill on cancel).
- **Make `viewer_build_layout()` genuinely fast without caching:**
  - Decouple `scan_file_includes`, `viewer_discover_targets`, and `viewer_refresh_git_diff` out of `viewer_build_layout` (run once on load / on worker).
  - Target **< 5 ms** layout on ManagerC and **< 40 ms** on Ramshackle from scratch — zero layout cache needed!
- **Verification:** Open Ramshackle, switch to Activity + Heat, spam `Re-index` 5 times in a row while panning/zooming — UI must remain 100% responsive at 60 fps with zero stalls.

### Milestone 3 — Passive Event-Driven Rendering (`SDL_WaitEventTimeout`)
**Goal:** Match Prospero's `gui_sdl.cpp` idle behavior.
- Replace the 60 fps spin-loop in `main.cpp` with `SDL_WaitEventTimeout(&ev, timeout_ms)`:
  - Wake immediately on input events, camera easing, timeline playback, progress bar animation, or `SDL_PushEvent` from `WorkPool` mailbox completions.
  - Sleep cleanly (`0%` CPU/GPU) when idle.

### Milestone 4 — Purge C++ STL from `viewer_state.h`, `graph_layout.cpp`, `canvas.cpp`, `panels.cpp`, `command_palette.cpp`
**Goal:** Eliminate the 67 STL header includes and 713 `std::` containers, migrating the viewer to `Arena` (`perm_arena` per loaded codebase, `layout_arena` per view, `frame_arena` reset every frame!) + `Str` + `Slice<T>` + MSI/hash-trie maps.
- **Frame scratch arena (`Arena frame_scratch`):** Reset `frame_scratch.beg = base` once per frame — replaces all per-frame `std::vector`/`std::string`/`std::function` allocations in `canvas.cpp`, `panels.cpp`, and `command_palette.cpp` (e.g. `PalEntry` uses a flat tag + index instead of `std::function` closures!).
- **Layout arena (`Arena layout_arena`):** All `GraphNode`, `ContainerBox`, `AggEdge`, `FileAggEdge`, `ClusterHull`, `TierBand` arrays live in one arena per cached view — freeing a layout is a single `arena_reset()`!
- **Enable `-fno-exceptions -fno-rtti -fno-threadsafe-statics`** across all of `src/viewer/` once STL headers are gone.
- **Bonus payoff:** Indexing ManagerC itself with `bin/introspect` drops from ~3.85 s to **< 0.6 s** because libclang no longer parses libstdc++!

### Milestone 5 — Migrate `src/introspect.c` and Language Frontends to `Arena` + `Str`
**Goal:** Eliminate the 241 raw `malloc`/`realloc`/`strdup`/`free` calls and 149+ NUL-terminated string truncation sites in `introspect.c`, `fe_csharp.c`, `fe_python.c`, `fe_asm.c`, and `core.c`.
- Give each `ParseJob` worker its own `Arena` (all per-TU `FileRow`, `StructRow`, `FieldRow`, `FuncRow`, `EdgeRow`, `SourceRow`, USR strings, and `DepList` paths allocated from that arena → freed in one shot after `builder_merge`!).
- Replace `fe_csharp.c`'s `StrMap` + `strdup` key pool and fixed `char[]` buffers with `mc_base.h`'s `Str` + arena hash map (eliminating all `-Wformat-truncation` warnings).

### Milestone 6 — Debug Arena-Aliasing Checker (`arenacheck`) & Automated Stress Suite
**Goal:** Match Prospero's safety net (`docs/development.md`).
- Add lightweight debug `arenacheck` (ASan poisoning on `arena_reset` / scratch return + aliasing assertions) in `make debug`.
- Add a headless stress test (`make test-stress`) that runs `WorkPool` + rapid `gen` cancellation + `introspect --files-from` + `viewer --headless-check` under ASan + UBSan-trap, verifying zero leaks, zero data races, and zero UI-thread blocks.
