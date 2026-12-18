#ifndef MANAGERC_VIEWER_STATE_H
#define MANAGERC_VIEWER_STATE_H

#include "os_proc.h"
#include <cctype>
#include <cstring>
#include <string>
#include <vector>
#include <cstdint>
#include "core.h"
#include "git_history.h"

struct ImFont;

enum class ViewMode {
    FileTU = 1,
    StructPrimacy = 2,
    Codepath = 3,
    Classes = 4,
    Buoyancy = 5
};

/** Trace and benchmark labels follow the mode, not its hotkey or enum ordinal. */
inline const char *viewer_mode_name(ViewMode mode) {
    switch (mode) {
        case ViewMode::FileTU: return "FileTU";
        case ViewMode::StructPrimacy: return "StructPrimacy";
        case ViewMode::Classes: return "Classes";
        case ViewMode::Codepath: return "Codepath";
        case ViewMode::Buoyancy: return "Activity";
    }
    return "Unknown";
}

enum class DiffScope {
    WorkingTree = 0,   /* HEAD vs working tree */
    LastCommit  = 1,   /* HEAD~1..HEAD */
    BranchVsMain = 2,  /* merge-base(main/master, HEAD)..HEAD */
    CustomRange = 3    /* custom ref A..B */
};

enum class DiffKind : uint8_t {
    Unchanged = 0,
    Added     = 1,
    Modified  = 2,
    Deleted   = 3
};

struct AgentWatchdogReport {
    int touched_subsystems = 0;
    int added_unused_count = 0;
    int bloated_structs = 0;
    int bloated_funcs = 0;
    int wall_crossings = 0;
    int thrashing_files = 0;
    std::vector<int> orphan_nodes;
    std::vector<int> bloated_nodes;
    std::vector<std::string> deleted_files;
};

struct FloatingMarker {
    float    wx = 0.0f, wy = 0.0f;   /* world anchor (top-center of affected card) */
    int      added = 0;
    int      deleted = 0;
    char     status = 'M';           /* 'A', 'M', 'D', 'R' */
    char     author[48] = {};
    uint32_t author_col = 0;
    float    age = 0.0f;
    float    lifetime = 1.5f;
};

struct TimelineFileDelta {
    int  added = 0;
    int  deleted = 0;
    int  author_idx = -1;
    char status = 0;                 /* 0 = untouched, 'A', 'M', 'D', 'R' */
};

struct TimelineNodeDelta {
    int added = 0;
    int deleted = 0;
    uint8_t status = 0;              /* 0 = untouched, 1 = modified, 2 = added, 3 = deleted */
};
struct TimelineState {
    bool  open = false;
    bool  playing = false;
    int   cursor = 0;                /* 0 = HEAD (newest), N-1 = oldest */
    int   last_cursor = -1;
    int   range_anchor = -1;         /* >=0: highlight all commits between cursor and range_anchor */
    int   last_range_anchor = -1;
    float play_speed = 2.0f;         /* commits per second */
    float play_accum = 0.0f;
    bool  show_floaters = true;      /* RPG-style floating +/- line markers */
    bool  show_floater_author = true;/* include author name in floating markers */
    bool  dim_unaffected = false;    /* dim nodes untouched in current commit / range */
    bool  scrubbing = false;         /* true while dragging the timeline track (blocks canvas pan!) */
    bool  animating = false;         /* true while alpha/flash/floaters are active */
    std::vector<float> file_alpha;   /* smooth [0..1] visibility per file_idx */
    std::vector<float> file_flash;   /* smooth [0..1] touch highlight per file_idx */
    std::vector<uint8_t> file_alive; /* 1 if file exists at commits[cursor] */
    std::vector<uint8_t> file_touched; /* 1 if file modified in commits[cursor] (or range) */
    std::vector<TimelineFileDelta> file_deltas; /* per-file +/- & author for current commit / range */
    std::vector<TimelineNodeDelta> node_deltas; /* per-node +/- & status for current commit / range */
    std::vector<uint8_t> edge_deltas;           /* per-agg_edge: 0=untouched, 1=added, 2=removed, 3=modified */
    std::vector<uint8_t> file_edge_deltas;      /* per-file_agg_edge: 0=untouched, 1=added, 2=removed, 3=modified */
    std::vector<uint8_t> node_conn_glow;        /* per-node target glow from changed incoming connections: 1=add, 2=rem, 3=mod */
    std::vector<uint8_t> file_conn_glow;        /* per-file target glow from changed incoming connections: 1=add, 2=rem, 3=mod */
    float edge_anim_t = 1.0f;                   /* [0..1] sprout/sever animation progress for changed edges */
    bool  node_deltas_ready = false;
    bool  node_deltas_loading = false;
    int   node_deltas_cursor = -1;
    int   node_deltas_anchor = -1;
    std::vector<FileHistoryStats> file_stats; /* time-sliced stats as of commits[cursor] */
    std::vector<FloatingMarker> floaters;
};
struct FileLineDiff {
    std::vector<uint32_t> added_lines;    /* 1-based line numbers added/modified in new file */
    std::vector<uint32_t> del_at_lines;   /* 1-based line numbers where lines were deleted */
};
enum class ColorLens {
    Role = 0,
    DiffStatus = 1,
    ActivityHeat = 2,
    AgeSediment = 3,
    BlameAuthor = 4,
    Language = 5
};

struct FilterState {
    bool hide_filtered = false;      /* false = dim (alpha 36), true = hide */
    bool unused_only = false;
    bool mt_hazard_only = false;
    bool has_notes_only = false;
    bool has_doc_only = false;
    bool fossils_only = false;
    int  author_idx = -1;            /* -1 = All, -2 = AI Agents, >=0 = specific author */
    float max_age_days = 0.0f;       /* >0: keep files touched within N days */
    float min_age_days = 0.0f;       /* >0: keep files untouched for >= N days */
    int  min_loc = 0;
    int  min_struct_bytes = 0;

    bool any_active() const {
        return unused_only || mt_hazard_only || has_notes_only || has_doc_only ||
               fossils_only || author_idx != -1 || max_age_days > 0.0f ||
               min_age_days > 0.0f || min_loc > 0 || min_struct_bytes > 0;
    }
    void clear() { *this = FilterState(); }
};

enum class NodeRole {
    Struct,
    EntryPoint,
    PublicFunc,
    StaticFunc
};

enum class LangKind {
    Unknown = 0,
    C = 1,
    Cpp = 2,
    Asm = 3,
    Python = 4,
    CSharp = 5,
    Java = 6
};
static constexpr int LANG_KIND_COUNT = 7;

struct GraphNode {
    bool is_struct = false;
    NodeRole role = NodeRole::StaticFunc;
    uint32_t row_idx = INDEX_INVALID_IDX;   /* index into idx.structs or idx.funcs */
    uint32_t group_id = INDEX_INVALID_IDX;  /* file_idx in FileTU mode, struct_idx in StructPrimacy mode */
    float x = 0.0f;
    float y = 0.0f;
    float w = 210.0f;
    float h = 44.0f;
    int degree = 0;

    /* High-signal C metrics */
    int loc = 0;                            /* function body lines */
    float rel_loc = 0.0f;                   /* 0..1 log-scaled relative to largest function */
    int callsite_count = 0;                 /* number of CALL edges targeting this function */
    bool is_unused = false;                 /* 0 callers (excl. main & indirect targets) */
    uint32_t param_struct_idx = INDEX_INVALID_IDX; /* primary struct taken as param or mutated */
    bool mutates_primary = false;           /* true if it mutates param_struct_idx */
    bool is_single_static_struct = false;   /* internal struct used by <=1 static function */
    std::vector<std::string> body_lines;    /* lazily cached real source lines for LOD-2 inline body */
    bool body_loaded = false;
    std::string doc_comment;                /* lazily cached leading doc comment above decl (XML-cleaned) */
    std::vector<std::string> doc_refs;      /* symbol names extracted from XML <see cref="..."/> tags */
    bool doc_loaded = false;

    /* Struct multi-column field display */
    int struct_field_cols = 1;
    int struct_display_rows = 0;

    /* Codepath view metadata */
    int codepath_depth = 0;
    std::vector<std::string> reads_structs;
    std::vector<std::string> mutates_structs;

    /* Boundaries & Pins */
    bool pos_pinned = false;
    bool is_io_gateway = false;
    bool is_sync_channel = false;
    uint32_t thread_mask = 0;
    bool mt_hazard = false;
    std::vector<std::string> mt_threads;
};

struct AggEdge {
    int from_node = -1;
    int to_node = -1;
    uint32_t kind = EDGE_CALL;
    uint32_t first_edge_idx = 0;
    int count = 0;
    bool cross_file = false;
    bool is_backedge = false;
    char label[48] = {};
};

struct FileAggEdge {
    int from_container = -1;
    int to_container = -1;
    int call_count = 0;
    int read_count = 0;
    int mutate_count = 0;
    int total_weight = 0;
    bool is_backedge = false;
};

struct ClusterHull {
    uint32_t cluster_id = 0;
    int tier = 0;                           /* flow column (0 = Entry -> N = Leaf/Data) */
    int file_count = 0;
    int total_loc = 0;
    std::string label;
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
};

struct ClusterAggEdge {
    int from_hull = -1;
    int to_hull = -1;
    int call_count = 0;
    int read_count = 0;
    int mutate_count = 0;
    int total_weight = 0;
    bool is_backedge = false;
};

struct TierBand {
    int tier = 0;
    std::string label;
    float x0 = 0.0f, x1 = 0.0f;             /* vertical column span (for L->R flow) */
    float y0 = 0.0f, y1 = 0.0f;             /* horizontal band span */
    bool is_column = false;
};

struct BuildTarget {
    std::string name;
    std::vector<bool> file_included;        /* indexed by idx.file_count */
    std::vector<bool> node_included;        /* indexed by st.nodes.size() */
    int source_file_count = 0;
};

struct ContainerBox {
    uint32_t id = 0;
    std::string title;
    std::string subtitle;
    std::vector<std::string> includes;      /* #include list for File/TU containers */
    bool is_header = false;
    bool has_entry = false;
    bool is_struct_container = false;
    bool is_class_container = false;
    bool solo_struct = false;
    int tier = 0;
    uint32_t cluster_id = 0;
    int struct_count = 0;
    int func_count = 0;
    int writer_count = 0;                   /* StructPrimacy: functions mutating this struct (left lane) */
    int reader_count = 0;                   /* StructPrimacy: read-only functions (right lane) */
    float struct_x0 = 0.0f, struct_x1 = 0.0f; /* StructPrimacy: center state column bounds */
    int total_loc = 0;
    float rel_loc = 0.0f;
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    std::vector<int> node_indices;          /* nodes contained inside this container (for O(visible) frustum culling) */
};

struct Camera {
    float pan_x = 0.0f;
    float pan_y = 0.0f;
    float zoom = 1.0f;
    float target_zoom = 1.0f;
    float anchor_sx = 0.0f;
    float anchor_sy = 0.0f;
    bool easing = false;
};

struct NavSnapshot {
    ViewMode view_mode = ViewMode::FileTU;
    float pan_x = 0.0f;
    float pan_y = 0.0f;
    float zoom = 1.0f;
    std::string selected_sid;
    uint32_t codepath_root_fn = INDEX_INVALID_IDX;
};

struct ViewerState {
    CodebaseIndex idx = {};
    std::string index_path;

    ViewMode view_mode = ViewMode::FileTU;

    std::vector<GraphNode> nodes;
    std::vector<int> struct_to_node;
    std::vector<int> func_to_node;
    std::vector<AggEdge> agg_edges;
    std::vector<std::vector<int>> node_adj_edges;
    std::vector<ContainerBox> containers;
    std::vector<int> orphan_nodes;          /* nodes not belonging to any container (e.g. Codepath) */
    std::vector<FileAggEdge> file_agg_edges;
    std::vector<ClusterHull> cluster_hulls;
    std::vector<ClusterAggEdge> cluster_edges;
    std::vector<TierBand> tier_bands;
    std::vector<std::vector<std::string>> file_includes; /* indexed by file_idx */
    int max_fn_loc = 1;
    bool show_file_edges = true;
    bool use_sdf_rects = true;              /* GPU instanced SDF rounded-rect renderer (default ON) */

    /* Cached inspector overview (rebuilt once in viewer_build_layout, zero per-frame sort!) */
    int cached_unused_count = 0;
    int drawn_cards = 0, drawn_edges = 0; /* This frame, after culling. */
    std::vector<int> cached_entry_points;
    std::vector<int> cached_top_structs;

    /* Codepath view controls */
    uint32_t codepath_root_fn = INDEX_INVALID_IDX;
    int codepath_max_depth = 3;
    bool codepath_show_static = false;

    /* Background non-blocking indexing & layout state */
    std::string project_dir;
    bool reindex_requested = false;
    bool async_relayout_needed = false;
    bool bg_indexing = false;
    int bg_index_done = 0;
    int bg_index_total = 0;
    std::string bg_index_label;
    std::string bg_index_stage;

    Camera cam;

    int selected_node = -1;
    int focused_node = -1;
    int selected_edge = -1;
    std::string selected_sid;               /* remembers selection across view switches */
    bool show_all_edges = false;
    bool show_hover_edges = true;           /* highlight connections on hover (disable for big codebases) */
    bool show_cross_file_edges = true;
    bool hide_static = false;
    bool hide_unused = false;

    /* Build Target & Language filtering */
    std::vector<BuildTarget> targets;
    int active_target = -1;                 /* -1 = All targets */
    bool hide_out_of_target = false;
    int active_lang = 0;                    /* 0 = All languages, else (int)LangKind */
    int lang_counts[LANG_KIND_COUNT] = {}; /* file counts per LangKind */

    /* Navigation breadcrumbs & pinned nodes */
    std::vector<int> breadcrumbs;
    std::vector<NavSnapshot> nav_history;   /* Browser-style camera + view + selection Back/Forward stack */
    int nav_pos = -1;
    std::vector<int> pinned_nodes;
    int orphaned_pins = 0;
    float last_canvas_w = 1000.0f;
    float last_canvas_h = 700.0f;

    /* Shortest path & diff */
    std::vector<int> highlight_path;
    bool has_diff = false;
    std::vector<uint8_t> node_diff_flags;
    int diff_event_count = 0;

    /* Search */
    char search_buf[128] = {};
    bool focus_search = false;
    bool search_dropdown = false;
    int  search_sel = 0;
    std::vector<std::string> recent_sids;   /* recently visited node SIDs for recency-ranked search */

    /* Annotations & Prompt */
    std::vector<Annotation> annotations;
    std::string packed_prompt;
    long prompt_tokens = 0;
    bool auto_copy_prompt = true;
    std::string status_msg;
    double status_time = 0.0;

    /* Inspector source line-range selection */
    uint32_t sel_src_file = INDEX_INVALID_IDX;
    uint32_t sel_src_fn   = INDEX_INVALID_IDX;
    uint32_t sel_line_a   = 0;
    uint32_t sel_line_b   = 0;

    /* Live Git Diff Change Overlay, Git History, Lenses & Filters */
    bool auto_watch = true;
    bool filter_changed_only = false;
    DiffScope diff_scope = DiffScope::WorkingTree;
    std::string diff_ref_a;
    std::string diff_ref_b;
    int  changed_file_count = 0;
    int  changed_node_count = 0;
    std::vector<uint8_t> file_changed;       /* indexed by idx.file_count (DiffKind values) */
    std::vector<uint8_t> node_changed;       /* indexed by st.nodes.size() (DiffKind values) */
    std::vector<uint8_t> node_blast_radius;  /* 1-hop neighbors of changed nodes */
    std::vector<uint8_t> edge_wall_crossing; /* indexed by st.agg_edges.size() */
    std::vector<FileLineDiff> file_line_diffs; /* indexed by idx.file_count */
    AgentWatchdogReport watchdog;
    std::string git_diff_summary;

    ColorLens color_lens = ColorLens::Role;
    FilterState filters;
    bool buoyancy_by_heat = false;           /* false = sort by Recency, true = sort by Churn Heat */
    bool show_blame_gutter = true;           /* Phase 4: line-level git blame gutter in Inspector & zoomed bodies */
    GitHistoryState git_history;
    TimelineState timeline;

    /* Baked FreeType multi-size fonts for crisp UI + dynamic canvas zoom */
    ImFont *fonts[5] = { nullptr, nullptr, nullptr, nullptr, nullptr };
    float font_sizes[5] = { 12.0f, 16.5f, 22.0f, 32.0f, 44.0f };
    ImFont *code_font = nullptr;
    float dpi_scale = 1.0f;          /* OS/monitor DPI scale (Win32 Per-Monitor-V2 / X11) */
    float fb_scale = 1.0f;           /* Framebuffer pixel ratio (Wayland / Retina) */
    float ui_font_scale = 1.0f;      /* user-configurable global UI & canvas font scale (0.75..2.00) */
    float inspector_w_dip = 0.0f;    /* user-dragged inspector width in DIPs (0 = auto) */

    /* Floating custom-note popup & right-click context menu */
    char note_buf[512] = {};
    uint32_t note_field_idx = INDEX_INVALID_IDX;
    int ctx_node = -1;
    int ctx_edge = -1;
    uint32_t ctx_file = INDEX_INVALID_IDX;
    int ctx_container = -1;
    bool note_popup_open_req = false;
    int note_popup_node = -1;
    int note_popup_edge = -1;
    uint32_t note_popup_field = INDEX_INVALID_IDX;
    uint32_t note_popup_file = INDEX_INVALID_IDX;
    uint32_t note_popup_line_start = 0;
    uint32_t note_popup_line_end = 0;

    /* Command Palette (Prospero Ctrl+K / raddbg-inspired verbs + nouns) */
    bool cmd_palette_req = false;
    bool cmd_palette_shown = false;
    char cmd_palette_buf[256] = {};
    int  cmd_palette_sel = 0;
    int  cmd_palette_top = 0;

    /* Prospero-style Open File / Project modal & persisted recent projects */
    bool open_dialog_req = false;
    bool open_dialog_shown = false;
    bool open_dialog_atend = false;
    bool open_dialog_refocus = false;
    bool open_dialog_dropdown = false;
    int  open_dialog_sel = -1;
    int  open_dialog_top = 0;
    char open_dialog_buf[1024] = {};
    std::string open_dialog_err;
    std::string open_dialog_cached_dir;
    std::string open_dialog_cached_err;
    bool open_dialog_cached_more = false;
    struct PathEntry { std::string name; bool is_dir = false; };
    std::vector<PathEntry> open_dialog_cached_ents;

    std::vector<std::string> recent_paths;
    std::string last_project;               /* persisted in state.ini; reopened on launch */
    std::string pending_open_path;          /* set by dialog/recents, handled in main loop */
    bool quit_requested = false;            /* e.g. auto-updater ready to relaunch */
};

/* graph_layout.cpp */
void viewer_build_layout(ViewerState &st);
bool viewer_file_passes_filter(const ViewerState &st, uint32_t file_idx);
bool viewer_node_passes_filter(const ViewerState &st, int node_idx);
bool viewer_container_passes_filter(const ViewerState &st, const ContainerBox &c);
const char *viewer_lens_name(ColorLens lens);
/* Layout (no background prewarm cache; computed fresh on demand or WorkPool) */
void viewer_fit_view(ViewerState &st, float canvas_w, float canvas_h);
void viewer_rebuild_prompt(ViewerState &st);
bool viewer_edge_endpoints(const ViewerState &st, const EdgeRow &ed, int &from_n, int &to_n);
void viewer_select_node(ViewerState &st, int node_idx, bool pan_to = false, bool record_history = true);
void viewer_nav_record_before_move(ViewerState &st);
void viewer_nav_record_after_move(ViewerState &st);
bool viewer_nav_back(ViewerState &st);
bool viewer_nav_forward(ViewerState &st);
void viewer_toggle_pin(ViewerState &st, int node_idx);
bool viewer_is_pinned(const ViewerState &st, int node_idx);
const char *viewer_node_name(const ViewerState &st, int node_idx);
const char *viewer_node_display_name(const ViewerState &st, int node_idx);
const char *viewer_node_file_base(const ViewerState &st, int node_idx);
const std::string &viewer_node_doc_comment(ViewerState &st, int node_idx);
int viewer_find_symbol_node(const ViewerState &st, const char *sym);
LangKind viewer_file_lang(const char *path);
const char *viewer_lang_name(LangKind lk);
LangKind viewer_node_lang(const ViewerState &st, int node_idx);
LangKind viewer_container_lang(const ViewerState &st, const ContainerBox &c);
void viewer_format_bytes(uint32_t bytes, char *out, size_t cap);
void viewer_analyze_boundaries(ViewerState &st);
void viewer_select_shortest_path(ViewerState &st, int from_node, int to_node);

/* pins.cpp */
bool viewer_load_pins(ViewerState &st, const std::string &pins_path);
bool viewer_save_pins(const ViewerState &st, const std::string &pins_path);
std::string viewer_pins_path(const ViewerState &st);
bool viewer_load_diff(ViewerState &st, const std::string &diff_path);

/* targets.cpp */
void viewer_discover_targets(ViewerState &st);
bool viewer_node_in_active_target(const ViewerState &st, int node_idx);
bool viewer_container_in_active_target(const ViewerState &st, const ContainerBox &c);

/* file_dialog.cpp (Prospero / raddbg-style path picker + recent projects + state.ini) */
std::string viewer_config_dir();
void viewer_load_recents(ViewerState &st);
void viewer_save_recents(const ViewerState &st);
void viewer_add_recent(ViewerState &st, const std::string &path);
void viewer_remove_recent(ViewerState &st, size_t idx);
void viewer_load_app_state(ViewerState &st);
void viewer_save_app_state(const ViewerState &st);
void viewer_request_open_dialog(ViewerState &st, const std::string &initial_path = "");
void viewer_draw_open_dialog(ViewerState &st);

/* updater.cpp (Prospero-style curl self-updater against GitHub Releases) */
struct WorkPool;
void viewer_updater_init(WorkPool *pool, const char *argv0, bool allow_auto_check);
void viewer_updater_check(bool manual);
bool viewer_updater_is_active();
bool viewer_updater_has_offer();
const char *viewer_updater_offer_tag();
void viewer_updater_tick(ViewerState &st);
void viewer_updater_draw_modal(ViewerState &st);
void viewer_updater_relaunch_if_ready();
const char *viewer_app_version();

/* command_palette.cpp (Prospero Ctrl+K / raddbg-inspired command & symbol palette) */
void viewer_request_command_palette(ViewerState &st, const char *initial_query = "");
void viewer_draw_command_palette(ViewerState &st, float canvas_w, float canvas_h);
void viewer_apply_prospero_theme(float scale = 1.0f);

inline float viewer_ui_scale(const ViewerState &st) {
    return st.dpi_scale * st.ui_font_scale;
}

/* canvas.cpp */
void viewer_draw_canvas(ViewerState &st);

/* Baked multi-size fonts + git_diff.cpp */
void viewer_refresh_git_diff(ViewerState &st);
void viewer_refresh_git_diff_cancellable(ViewerState &st, const McCancel *cancel_flag);

/* panels.cpp */
void viewer_draw_toolbar(ViewerState &st, float canvas_w, float canvas_h);
void viewer_draw_inspector(ViewerState &st);
void viewer_draw_prompt_tray(ViewerState &st);
void viewer_add_note(ViewerState &st, int node_idx, int edge_idx, uint32_t field_idx, const char *note_text,
                     uint32_t file_idx = INDEX_INVALID_IDX, uint32_t line_start = 0, uint32_t line_end = 0);
void viewer_clear_node_notes(ViewerState &st, int node_idx);
void viewer_clear_file_notes(ViewerState &st, uint32_t file_idx);
void viewer_clear_all_notes(ViewerState &st);
void viewer_open_note_popup(ViewerState &st, int node_idx, int edge_idx, uint32_t field_idx = INDEX_INVALID_IDX,
                            uint32_t file_idx = INDEX_INVALID_IDX, uint32_t line_start = 0, uint32_t line_end = 0);
void viewer_draw_note_popup(ViewerState &st);

/* Cross-platform path helpers (handles Windows drive letters, UNC paths, mixed \ and /) */
inline std::string viewer_norm_slashes(std::string s) {
    for (char &c : s) {
        if (c == '\\') c = '/';
    }
    return s;
}

inline const char *viewer_basename_cstr(const char *path) {
    if (!path) return "";
    const char *s1 = std::strrchr(path, '/');
    const char *s2 = std::strrchr(path, '\\');
    const char *s = (s1 && s2) ? (s1 > s2 ? s1 : s2) : (s1 ? s1 : s2);
    return s ? (s + 1) : path;
}

inline bool viewer_is_drive_prefix(const std::string &p) {
    return p.size() >= 2 && std::isalpha((unsigned char)p[0]) && p[1] == ':';
}

inline bool viewer_is_abs_path(const std::string &p) {
    if (p.empty()) return false;
    if (p[0] == '/') return true;
    if (p.size() >= 2 && p[0] == '\\' && p[1] == '\\') return true;
    if (viewer_is_drive_prefix(p) && (p.size() == 2 || p[2] == '/' || p[2] == '\\')) return true;
    return false;
}

inline bool viewer_strip_root_prefix(const std::string &path, const std::string &root, std::string &out_rel) {
    if (path.empty() || root.empty()) return false;
    std::string np = viewer_norm_slashes(path);
    std::string nr = viewer_norm_slashes(root);
    while (nr.size() > 1 && nr.back() == '/' && !(nr.size() == 3 && viewer_is_drive_prefix(nr)))
        nr.pop_back();
    if (!nr.empty() && nr.back() != '/') nr.push_back('/');
    if (np.size() <= nr.size()) return false;
    for (size_t i = 0; i < nr.size(); i++) {
#ifdef _WIN32
        if (std::tolower((unsigned char)np[i]) != std::tolower((unsigned char)nr[i])) return false;
#else
        if (np[i] != nr[i]) return false;
#endif
    }
    out_rel = np.substr(nr.size());
    return !out_rel.empty();
}

#endif /* MANAGERC_VIEWER_STATE_H */
