#ifndef MANAGERC_VIEWER_STATE_H
#define MANAGERC_VIEWER_STATE_H

#include <string>
#include <vector>
#include <cstdint>
#include "core.h"

struct ImFont;

enum class ViewMode {
    FileTU = 1,
    StructPrimacy = 2
};

enum class NodeRole {
    Struct,
    EntryPoint,
    PublicFunc,
    StaticFunc
};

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

    /* Struct multi-column field display */
    int struct_field_cols = 1;
    int struct_display_rows = 0;

    /* Boundaries & Pins */
    bool pos_pinned = false;
    bool is_io_gateway = false;
    bool is_sync_channel = false;
    uint32_t thread_mask = 0;
    bool mt_hazard = false;
};

struct AggEdge {
    int from_node = -1;
    int to_node = -1;
    uint32_t kind = EDGE_CALL;
    uint32_t first_edge_idx = 0;
    int count = 0;
    bool cross_file = false;
    std::string label;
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
    bool is_struct_container = false;
    int struct_count = 0;
    int func_count = 0;
    int total_loc = 0;
    float rel_loc = 0.0f;
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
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
    std::vector<std::vector<std::string>> file_includes; /* indexed by file_idx */
    int max_fn_loc = 1;

    Camera cam;

    int selected_node = -1;
    int focused_node = -1;
    int selected_edge = -1;
    std::string selected_sid;               /* remembers selection across view switches */
    bool show_all_edges = false;
    bool show_cross_file_edges = true;
    bool hide_static = false;
    bool hide_unused = false;

    /* Build Target filtering */
    std::vector<BuildTarget> targets;
    int active_target = -1;                 /* -1 = All targets */
    bool hide_out_of_target = false;

    /* Navigation breadcrumbs & pinned nodes */
    std::vector<int> breadcrumbs;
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

    /* Annotations & Prompt */
    std::vector<Annotation> annotations;
    std::string packed_prompt;
    long prompt_tokens = 0;
    std::string status_msg;
    double status_time = 0.0;

    /* Baked multi-size fonts for crisp dynamic zoom (11, 14, 18, 24px) */
    ImFont *fonts[4] = { nullptr, nullptr, nullptr, nullptr };
    ImFont *code_font = nullptr;

    /* Note editor */
    char note_buf[512] = {};
    uint32_t note_field_idx = INDEX_INVALID_IDX;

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
    std::string pending_open_path;          /* set by dialog/recents, handled in main loop */
};

/* graph_layout.cpp */
void viewer_build_layout(ViewerState &st);
void viewer_fit_view(ViewerState &st, float canvas_w, float canvas_h);
void viewer_rebuild_prompt(ViewerState &st);
bool viewer_edge_endpoints(const ViewerState &st, const EdgeRow &ed, int &from_n, int &to_n);
void viewer_select_node(ViewerState &st, int node_idx, bool pan_to = false);
void viewer_toggle_pin(ViewerState &st, int node_idx);
bool viewer_is_pinned(const ViewerState &st, int node_idx);
const char *viewer_node_name(const ViewerState &st, int node_idx);
const char *viewer_node_file_base(const ViewerState &st, int node_idx);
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

/* file_dialog.cpp (Prospero / raddbg-style path picker + recent projects) */
void viewer_load_recents(ViewerState &st);
void viewer_save_recents(const ViewerState &st);
void viewer_add_recent(ViewerState &st, const std::string &path);
void viewer_remove_recent(ViewerState &st, size_t idx);
void viewer_request_open_dialog(ViewerState &st, const std::string &initial_path = "");
void viewer_draw_open_dialog(ViewerState &st);

/* canvas.cpp */
void viewer_draw_canvas(ViewerState &st);

/* panels.cpp */
void viewer_draw_toolbar(ViewerState &st, float canvas_w, float canvas_h);
void viewer_draw_inspector(ViewerState &st);
void viewer_draw_prompt_tray(ViewerState &st);

#endif /* MANAGERC_VIEWER_STATE_H */
