/*
 * Prospero-inspired dark theme (from prospero/src/theme.cpp) and
 * raddbg / Prospero Ctrl+K Command & Symbol Palette (every verb in ManagerC
 * plus every struct, function, file, build target, and recent project).
 */
#include "viewer_state.h"
#include "mc_prof.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <SDL.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static ImVec4 rgb_v4(int r, int g, int b, float a = 1.0f) {
    return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a);
}

void viewer_apply_prospero_theme(float scale) {
    ImGui::StyleColorsDark();
    ImGuiStyle &s = ImGui::GetStyle();
    s.WindowRounding    = 0.0f;
    s.ChildRounding     = 4.0f;
    s.FrameRounding     = 4.0f;
    s.PopupRounding     = 6.0f;
    s.ScrollbarRounding = 4.0f;
    s.GrabRounding      = 4.0f;
    s.TabRounding       = 4.0f;
    s.ScrollbarSize     = 11.0f;
    s.WindowBorderSize  = 1.0f;
    s.ChildBorderSize   = 1.0f;
    s.PopupBorderSize   = 1.0f;
    s.FramePadding      = ImVec2(7.0f, 4.0f);
    s.ItemSpacing       = ImVec2(7.0f, 5.0f);
    s.TabBarBorderSize  = 1.0f;
    if (scale > 0.1f && scale != 1.0f) {
        s.ScaleAllSizes(scale);
    }

    ImVec4 *c = s.Colors;
    c[ImGuiCol_Text]                 = rgb_v4(236, 238, 242);
    c[ImGuiCol_TextDisabled]         = rgb_v4(148, 154, 166);
    c[ImGuiCol_WindowBg]             = rgb_v4( 15,  15,  16);
    c[ImGuiCol_ChildBg]              = rgb_v4( 15,  15,  16);
    c[ImGuiCol_PopupBg]              = rgb_v4( 20,  21,  24, 0.98f);
    c[ImGuiCol_Border]               = rgb_v4( 58,  60,  70);
    c[ImGuiCol_BorderShadow]         = rgb_v4(  0,   0,   0, 0.0f);
    c[ImGuiCol_FrameBg]              = rgb_v4( 28,  42,  66);
    c[ImGuiCol_FrameBgHovered]       = rgb_v4( 42,  60,  86);
    c[ImGuiCol_FrameBgActive]        = rgb_v4( 50,  76, 112);
    c[ImGuiCol_TitleBg]              = rgb_v4( 12,  12,  14);
    c[ImGuiCol_TitleBgActive]        = rgb_v4( 32,  58,  94);
    c[ImGuiCol_MenuBarBg]            = rgb_v4( 26,  27,  30);
    c[ImGuiCol_ScrollbarBg]          = rgb_v4( 12,  12,  14);
    c[ImGuiCol_ScrollbarGrab]        = rgb_v4( 72,  76,  84);
    c[ImGuiCol_ScrollbarGrabHovered] = rgb_v4( 98, 104, 116);
    c[ImGuiCol_ScrollbarGrabActive]  = rgb_v4(126, 134, 148);
    c[ImGuiCol_CheckMark]            = rgb_v4( 66, 150, 250);
    c[ImGuiCol_SliderGrab]           = rgb_v4( 66, 150, 250);
    c[ImGuiCol_SliderGrabActive]     = rgb_v4( 96, 172, 255);
    c[ImGuiCol_Button]               = rgb_v4( 34,  62,  98);
    c[ImGuiCol_ButtonHovered]        = rgb_v4( 46,  84, 132);
    c[ImGuiCol_ButtonActive]         = rgb_v4( 28,  56,  92);
    c[ImGuiCol_Header]               = rgb_v4( 32,  58,  89);
    c[ImGuiCol_HeaderHovered]        = rgb_v4( 28,  48,  74);
    c[ImGuiCol_HeaderActive]         = rgb_v4( 38,  66, 102);
    c[ImGuiCol_Separator]            = rgb_v4( 54,  56,  66);
    c[ImGuiCol_Tab]                  = rgb_v4( 22,  26,  34);
    c[ImGuiCol_TabHovered]           = rgb_v4( 44,  78, 124);
    c[ImGuiCol_TabSelected]          = rgb_v4( 42,  82, 136);
    c[ImGuiCol_TabSelectedOverline]  = rgb_v4( 66, 150, 250);
    c[ImGuiCol_TabDimmed]            = rgb_v4( 18,  20,  26);
    c[ImGuiCol_TabDimmedSelected]    = rgb_v4( 32,  58,  94);
    c[ImGuiCol_TableHeaderBg]        = rgb_v4( 32,  34,  42);
    c[ImGuiCol_TableBorderStrong]    = rgb_v4( 58,  60,  70);
    c[ImGuiCol_TableBorderLight]     = rgb_v4( 40,  42,  50);
    c[ImGuiCol_TableRowBg]           = rgb_v4( 15,  15,  16);
    c[ImGuiCol_TableRowBgAlt]        = rgb_v4( 20,  21,  25);
    c[ImGuiCol_TextSelectedBg]       = rgb_v4( 38,  79, 120);
}

/* ---------- Fuzzy scoring (Prospero palette.cpp style) ---------- */

static std::vector<std::string> split_words_lower(const std::string &q) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < q.size()) {
        while (i < q.size() && q[i] == ' ') i++;
        size_t j = i;
        while (j < q.size() && q[j] != ' ') j++;
        if (j > i) {
            std::string w = q.substr(i, j - i);
            for (char &ch : w) ch = (char)std::tolower((unsigned char)ch);
            out.push_back(std::move(w));
        }
        i = j;
    }
    return out;
}

static int score_word(const std::string &text, const std::string &w) {
    if (w.empty()) return 1;
    /* Exact match */
    if (text.size() == w.size()) {
        bool eq = true;
        for (size_t i = 0; i < w.size(); i++)
            if (std::tolower((unsigned char)text[i]) != (unsigned char)w[i]) { eq = false; break; }
        if (eq) return 200;
    }
    /* Prefix match */
    if (text.size() >= w.size()) {
        bool pre = true;
        for (size_t i = 0; i < w.size(); i++)
            if (std::tolower((unsigned char)text[i]) != (unsigned char)w[i]) { pre = false; break; }
        if (pre) return 140;
    }
    /* Contiguous substring match */
    for (size_t i = 0; i + w.size() <= text.size(); i++) {
        bool ok = true;
        for (size_t k = 0; k < w.size(); k++) {
            if (std::tolower((unsigned char)text[i + k]) != (unsigned char)w[k]) { ok = false; break; }
        }
        if (ok) {
            bool word_start = (i == 0 || text[i - 1] == '_' || text[i - 1] == ' ' || text[i - 1] == '/' || text[i - 1] == ':');
            return word_start ? 115 : 85;
        }
    }
    /* Subsequence match (word-boundary bonus) */
    size_t wi = 0;
    int score = 0;
    bool prev_matched = false;
    for (size_t i = 0; i < text.size() && wi < w.size(); i++) {
        if (std::tolower((unsigned char)text[i]) == (unsigned char)w[wi]) {
            bool boundary = (i == 0 || text[i - 1] == '_' || text[i - 1] == ' ' || text[i - 1] == '/' || text[i - 1] == ':');
            score += boundary ? 14 : (prev_matched ? 10 : 4);
            prev_matched = true;
            wi++;
        } else {
            prev_matched = false;
        }
    }
    return (wi == w.size()) ? score : -1;
}

static std::vector<uint8_t> mark_matches(const std::string &text, const std::vector<std::string> &words) {
    std::vector<uint8_t> m(text.size(), 0);
    for (const auto &w : words) {
        if (w.empty()) continue;
        /* Prefer contiguous substring highlight */
        bool found_sub = false;
        for (size_t i = 0; i + w.size() <= text.size(); i++) {
            bool ok = true;
            for (size_t k = 0; k < w.size(); k++)
                if (std::tolower((unsigned char)text[i + k]) != (unsigned char)w[k]) { ok = false; break; }
            if (ok) {
                for (size_t k = 0; k < w.size(); k++) m[i + k] = 1;
                found_sub = true;
                break;
            }
        }
        if (!found_sub) {
            size_t wi = 0;
            for (size_t i = 0; i < text.size() && wi < w.size(); i++) {
                if (std::tolower((unsigned char)text[i]) == (unsigned char)w[wi]) {
                    m[i] = 1;
                    wi++;
                }
            }
        }
    }
    return m;
}

enum PalSection : int {
    PSECT_RECENT = 0,
    PSECT_CMD    = 1,
    PSECT_TARGET = 2,
    PSECT_SYMBOL = 3
};

enum PalAction : uint8_t {
    PACT_NONE = 0,
    PACT_VIEW_MODE,         /* arg = (int)ViewMode */
    PACT_LENS,              /* arg = (int)ColorLens */
    PACT_TOGGLE_FOSSILS,
    PACT_TOGGLE_HIDE_FILT,
    PACT_CLEAR_FILTERS,
    PACT_DIFF_SCOPE,        /* arg = (int)DiffScope */
    PACT_TOGGLE_TIMELINE,
    PACT_TOGGLE_BLAME,
    PACT_OPEN_DIALOG,
    PACT_REINDEX,
    PACT_FIT_VIEW,
    PACT_TOGGLE_PROF_HUD,
    PACT_TOGGLE_SDF,
    PACT_PACK_COPY,
    PACT_CLEAR_ALL_NOTES,
    PACT_EXPLAIN_NODE,      /* arg = node idx */
    PACT_WHY_NODE,          /* arg = node idx */
    PACT_CUSTOM_NOTE_NODE,  /* arg = node idx */
    PACT_CLEAR_NODE_NOTES,  /* arg = node idx */
    PACT_TRACE_CODEPATH,    /* arg = node idx */
    PACT_TOGGLE_PIN,        /* arg = node idx */
    PACT_EXPLAIN_EDGE,      /* arg = edge idx */
    PACT_CUSTOM_NOTE_EDGE,  /* arg = edge idx */
    PACT_TOGGLE_FILE_EDGES,
    PACT_TOGGLE_HIDE_UNUSED,
    PACT_TOGGLE_HIDE_STATIC,
    PACT_TOGGLE_ALL_EDGES,
    PACT_TOGGLE_CHANGED_ONLY,
    PACT_REFRESH_GIT_DIFF,
    PACT_TOGGLE_AUTO_COPY,
    PACT_TOGGLE_AUTO_WATCH,
    PACT_CP_DEPTH_DELTA,    /* arg = +1 or -1 */
    PACT_CP_TOGGLE_STATIC,
    PACT_SAVE_PINS,
    PACT_CHECK_UPDATES,
    PACT_CLEAR_SEL,
    PACT_SET_TARGET,        /* arg = target idx (-1 = all) */
    PACT_OPEN_RECENT,       /* arg = recent_paths idx */
    PACT_SELECT_NODE,       /* arg = node idx */
    PACT_ZOOM_CONTAINER,    /* arg = container idx */
};

static void execute_pal_action(ViewerState &st, PalAction act, int arg, float canvas_w, float canvas_h) {
    switch (act) {
        case PACT_VIEW_MODE: {
            viewer_nav_record_before_move(st);
            st.view_mode = (ViewMode)arg;
            if (st.view_mode == ViewMode::Buoyancy && st.color_lens == ColorLens::Role &&
                st.git_history.ready && st.git_history.is_git_repo) {
                st.color_lens = st.buoyancy_by_heat ? ColorLens::ActivityHeat : ColorLens::AgeSediment;
            }
            viewer_build_layout(st);
            viewer_fit_view(st, canvas_w, canvas_h);
            viewer_nav_record_after_move(st);
            break;
        }
        case PACT_LENS: st.color_lens = (ColorLens)arg; break;
        case PACT_TOGGLE_FOSSILS: st.filters.fossils_only = !st.filters.fossils_only; break;
        case PACT_TOGGLE_HIDE_FILT: st.filters.hide_filtered = !st.filters.hide_filtered; break;
        case PACT_CLEAR_FILTERS: st.filters.clear(); st.filter_changed_only = false; st.active_lang = 0; break;
        case PACT_DIFF_SCOPE:
            st.diff_scope = (DiffScope)arg;
            if (st.diff_scope != DiffScope::WorkingTree) st.color_lens = ColorLens::DiffStatus;
            viewer_refresh_git_diff(st);
            break;
        case PACT_TOGGLE_TIMELINE: st.timeline.open = !st.timeline.open; break;
        case PACT_TOGGLE_BLAME: st.show_blame_gutter = !st.show_blame_gutter; break;
        case PACT_OPEN_DIALOG: viewer_request_open_dialog(st); break;
        case PACT_CHECK_UPDATES: viewer_updater_check(true); break;
        case PACT_REINDEX: st.reindex_requested = true; break;
        case PACT_FIT_VIEW:
            viewer_nav_record_before_move(st);
            viewer_fit_view(st, canvas_w, canvas_h);
            viewer_nav_record_after_move(st);
            break;
        case PACT_TOGGLE_PROF_HUD: McProfiler::get().show_hud = !McProfiler::get().show_hud; break;
        case PACT_TOGGLE_SDF: st.use_sdf_rects = !st.use_sdf_rects; break;
        case PACT_PACK_COPY: {
            viewer_rebuild_prompt(st);
            if (!st.packed_prompt.empty()) {
                int ok = (SDL_SetClipboardText(st.packed_prompt.c_str()) == 0);
                st.status_msg = ok ? "Copied prompt to clipboard" : "Clipboard copy failed";
                st.status_time = ImGui::GetTime();
            }
            break;
        }
        case PACT_CLEAR_ALL_NOTES: viewer_clear_all_notes(st); break;
        case PACT_EXPLAIN_NODE:
            if (arg >= 0 && arg < (int)st.nodes.size())
                viewer_add_note(st, arg, -1, st.note_field_idx,
                                st.nodes[arg].is_struct ? "Explain how this is structured and used."
                                                        : "Explain what this function does and why.");
            break;
        case PACT_WHY_NODE:
            viewer_add_note(st, arg, -1, st.note_field_idx, "Why does this exist / why is it designed this way?");
            break;
        case PACT_CUSTOM_NOTE_NODE: viewer_open_note_popup(st, arg, -1, st.note_field_idx); break;
        case PACT_CLEAR_NODE_NOTES: viewer_clear_node_notes(st, arg); break;
        case PACT_TRACE_CODEPATH:
            if (arg >= 0 && arg < (int)st.nodes.size()) {
                st.codepath_root_fn = st.nodes[arg].row_idx;
                st.view_mode = ViewMode::Codepath;
                viewer_build_layout(st);
                viewer_fit_view(st, canvas_w, canvas_h);
            }
            break;
        case PACT_TOGGLE_PIN: viewer_toggle_pin(st, arg); break;
        case PACT_EXPLAIN_EDGE: viewer_add_note(st, -1, arg, INDEX_INVALID_IDX, "Explain this interaction and why it happens here."); break;
        case PACT_CUSTOM_NOTE_EDGE: viewer_open_note_popup(st, -1, arg, INDEX_INVALID_IDX); break;
        case PACT_TOGGLE_FILE_EDGES: st.show_file_edges = !st.show_file_edges; break;
        case PACT_TOGGLE_HIDE_UNUSED: st.hide_unused = !st.hide_unused; break;
        case PACT_TOGGLE_HIDE_STATIC: st.hide_static = !st.hide_static; break;
        case PACT_TOGGLE_ALL_EDGES: st.show_all_edges = !st.show_all_edges; break;
        case PACT_TOGGLE_CHANGED_ONLY: st.filter_changed_only = !st.filter_changed_only; break;
        case PACT_REFRESH_GIT_DIFF:
            viewer_refresh_git_diff(st);
            st.status_msg = st.git_diff_summary.empty() ? "Working tree clean" : st.git_diff_summary;
            st.status_time = ImGui::GetTime();
            break;
        case PACT_TOGGLE_AUTO_COPY: st.auto_copy_prompt = !st.auto_copy_prompt; break;
        case PACT_TOGGLE_AUTO_WATCH: st.auto_watch = !st.auto_watch; break;
        case PACT_CP_DEPTH_DELTA: {
            int nd = st.codepath_max_depth + arg;
            if (nd >= 1 && nd <= 8) {
                st.codepath_max_depth = nd;
                if (st.view_mode == ViewMode::Codepath) { viewer_build_layout(st); viewer_fit_view(st, canvas_w, canvas_h); }
            }
            break;
        }
        case PACT_CP_TOGGLE_STATIC:
            st.codepath_show_static = !st.codepath_show_static;
            if (st.view_mode == ViewMode::Codepath) { viewer_build_layout(st); viewer_fit_view(st, canvas_w, canvas_h); }
            break;
        case PACT_SAVE_PINS: {
            bool ok = viewer_save_pins(st, viewer_pins_path(st));
            st.status_msg = ok ? "Saved pins.mcpin" : "Failed to save pins.mcpin";
            st.status_time = ImGui::GetTime();
            break;
        }
        case PACT_CLEAR_SEL: st.selected_node = -1; st.selected_edge = -1; st.focused_node = -1; st.selected_sid.clear(); break;
        case PACT_SET_TARGET: st.active_target = arg; break;
        case PACT_OPEN_RECENT:
            if (arg >= 0 && arg < (int)st.recent_paths.size()) st.pending_open_path = st.recent_paths[arg];
            break;
        case PACT_SELECT_NODE: viewer_select_node(st, arg, true); break;
        case PACT_ZOOM_CONTAINER: {
            if (arg < 0 || arg >= (int)st.containers.size()) break;
            const auto &c = st.containers[arg];
            viewer_nav_record_before_move(st);
            float gw = std::max(1.0f, c.x1 - c.x0), gh = std::max(1.0f, c.y1 - c.y0);
            float z = std::max(0.42f, std::min(1.05f, std::min((canvas_w - 80.0f) / gw, (canvas_h - 80.0f) / gh)));
            st.cam.zoom = st.cam.target_zoom = z;
            st.cam.easing = false;
            st.cam.pan_x = canvas_w * 0.5f - (c.x0 + c.x1) * 0.5f * z;
            st.cam.pan_y = canvas_h * 0.5f - (c.y0 + c.y1) * 0.5f * z;
            viewer_nav_record_after_move(st);
            break;
        }
        default: break;
    }
}

struct PalEntry {
    int section = PSECT_CMD;
    std::string tag;
    std::string title;
    std::string detail;
    std::string shortcut;
    int score = 0;
    int recency = 0;
    int importance = 0;
    PalAction action = PACT_NONE;
    int arg = 0;
};

void viewer_request_command_palette(ViewerState &st, const char *initial_query) {
    st.cmd_palette_req = true;
    st.cmd_palette_sel = 0;
    st.cmd_palette_top = 0;
    snprintf(st.cmd_palette_buf, sizeof(st.cmd_palette_buf), "%s", initial_query ? initial_query : "");
}

void viewer_draw_command_palette(ViewerState &st, float canvas_w, float canvas_h) {
    st.cmd_palette_shown = false;
    const char *popup_id = "Command Palette###cmdpalette";

    bool other = ImGui::IsPopupOpen((ImGuiID)0, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (st.cmd_palette_req && !other) {
        st.cmd_palette_req = false;
        ImGui::OpenPopup(popup_id);
    }

    float us = viewer_ui_scale(st);
    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImVec2 center = vp->GetCenter();
    float pal_w = std::min(720.0f * us, std::max(300.0f, vp->Size.x - 24.0f * us));
    ImGui::SetNextWindowPos(ImVec2(center.x, vp->Pos.y + 84.0f * us),
                            ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(pal_w, 0.0f));

    if (!ImGui::BeginPopupModal(popup_id, nullptr,
                                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    st.cmd_palette_shown = true;

    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }

    ImGui::SetNextItemWidth(-1.0f);
    bool edited = ImGui::InputTextWithHint("##pal_q",
        "Type a command, struct, function, file, or target... (Up/Down, Enter, Esc)",
        st.cmd_palette_buf, sizeof(st.cmd_palette_buf));
    if (edited) {
        st.cmd_palette_sel = 0;
        st.cmd_palette_top = 0;
    }

    std::vector<std::string> words = split_words_lower(st.cmd_palette_buf);
    bool empty_q = words.empty();

    /* Build all Verbs (Commands) + Targets/Recents + Nouns (Symbols/Files) */
    std::vector<PalEntry> all;
    all.reserve(64 + st.nodes.size() + st.containers.size());

    auto add_cmd = [&](const char *title, const char *detail, const char *shortcut, int imp, PalAction act, int arg = 0) {
        PalEntry e;
        e.section = PSECT_CMD;
        e.tag = "CMD";
        e.title = title;
        e.detail = detail ? detail : "";
        e.shortcut = shortcut ? shortcut : "";
        e.importance = imp;
        e.action = act;
        e.arg = arg;
        all.push_back(std::move(e));
    };

    /* Core Navigation & View Verbs */
    add_cmd("View: Architecture (File / TU)", "Layered dependency graph + coupling clusters", "1", 100, PACT_VIEW_MODE, (int)ViewMode::FileTU);
    add_cmd("View: Activity (Git Recency / Churn)", "Active code floats to top, ancient untouched code sinks to bottom", "5", 92, PACT_VIEW_MODE, (int)ViewMode::Buoyancy);
    add_cmd("Lens: Role (Default Colors)", "Color cards by Entry / Public / Static / Struct role", "", 85, PACT_LENS, (int)ColorLens::Role);
    add_cmd("Lens: Git Activity Heat", "Thermal heatmap of recency-weighted churn", "", 86, PACT_LENS, (int)ColorLens::ActivityHeat);
    add_cmd("Lens: Age / Sediment", "Color by time since last commit (ancient blue -> recent gold)", "", 85, PACT_LENS, (int)ColorLens::AgeSediment);
    add_cmd("Lens: Author (Git Blame)", "Color files by dominant git author + ownership strip", "", 84, PACT_LENS, (int)ColorLens::BlameAuthor);
    add_cmd("Lens: Diff Status (+/-/~)", "Highlight modified / added / deleted files", "", 84, PACT_LENS, (int)ColorLens::DiffStatus);
    add_cmd("Lens: Language", "Color cards by programming language", "", 80, PACT_LENS, (int)ColorLens::Language);
    add_cmd("Filter: Toggle Fossils Only (>180d)", "Highlight ancient load-bearing files", "", 78, PACT_TOGGLE_FOSSILS);
    add_cmd("Filter: Toggle Hide vs Dim", "Hide filtered-out items instead of dimming them", "", 78, PACT_TOGGLE_HIDE_FILT);
    add_cmd("Filter: Clear All Filters", "Reset all active filters and language/diff masks", "", 82, PACT_CLEAR_FILTERS);
    add_cmd("Diff: Working Tree (HEAD)", "Compare working tree against HEAD", "", 83, PACT_DIFF_SCOPE, (int)DiffScope::WorkingTree);
    add_cmd("Diff: Last Commit (HEAD~1..HEAD)", "Inspect changes in the most recent commit", "", 83, PACT_DIFF_SCOPE, (int)DiffScope::LastCommit);
    add_cmd("Diff: Branch vs main/master", "Inspect all changes on current branch", "", 82, PACT_DIFF_SCOPE, (int)DiffScope::BranchVsMain);
    add_cmd("Timeline: Toggle Commit Scrubber", "Scrub through git history with anchored birth/death animation", "T", 86, PACT_TOGGLE_TIMELINE);
    add_cmd("Blame: Toggle Line-Level Blame Gutter", "Show author-colored git blame gutter in Inspector & zoomed bodies", "", 80, PACT_TOGGLE_BLAME);
    add_cmd("View: Struct Primacy (Dataflow)", "Producer -> State -> Consumer dataflow graph", "2", 99, PACT_VIEW_MODE, (int)ViewMode::StructPrimacy);
    add_cmd("View: Classes (OOP / C-OOP)", "Class cards grouping state/fields with owned methods (C#/C++/Py/C)", "3", 98, PACT_VIEW_MODE, (int)ViewMode::Classes);
    add_cmd("View: Codepath (Call Graph)", "Left-to-right execution spine with struct READ/MUTATE pills", "4", 97, PACT_VIEW_MODE, (int)ViewMode::Codepath);
    add_cmd("File: Open Project or Index...", "Prospero-style path picker & recent projects", "Ctrl+O", 97, PACT_OPEN_DIALOG);
    if (!st.project_dir.empty()) {
        add_cmd("File: Re-index Current Project", "Force fresh parallel libclang index", "Ctrl+R", 90, PACT_REINDEX);
    }
    add_cmd("Camera: Fit All to View", "Frame entire graph in viewport", "F", 95, PACT_FIT_VIEW);
    add_cmd("Debug: Toggle Profiler HUD", McProfiler::get().show_hud ? "Currently ON" : "Currently OFF", "F3", 65, PACT_TOGGLE_PROF_HUD);
    add_cmd("Render: Toggle SDF Rects (GPU Instanced)", st.use_sdf_rects ? "Currently ON (SDF)" : "Currently OFF (ImGui LOD)", "", 64, PACT_TOGGLE_SDF);

    /* Prompt & Annotation Verbs */
    add_cmd("Prompt: Pack & Copy to Clipboard", "Compile all notes into action-oriented Markdown prompt", "Ctrl+C", 96, PACT_PACK_COPY);
    if (!st.annotations.empty()) {
        add_cmd("Prompt: Clear All Notes", "Remove every queued annotation", "", 88, PACT_CLEAR_ALL_NOTES);
    }
    if (st.selected_node >= 0 && st.selected_node < (int)st.nodes.size()) {
        int sn = st.selected_node;
        add_cmd("Prompt: Explain Selected", viewer_node_name(st, sn), "", 92, PACT_EXPLAIN_NODE, sn);
        add_cmd("Prompt: Ask Why on Selected", viewer_node_name(st, sn), "", 91, PACT_WHY_NODE, sn);
        add_cmd("Prompt: Add Custom Note to Selected...", viewer_node_name(st, sn), "", 90, PACT_CUSTOM_NOTE_NODE, sn);
        add_cmd("Prompt: Clear Notes on Selected (+ Edges)", viewer_node_name(st, sn), "", 85, PACT_CLEAR_NODE_NOTES, sn);
        if (!st.nodes[sn].is_struct) {
            add_cmd("Codepath: Trace Selected Function", viewer_node_name(st, sn), "", 89, PACT_TRACE_CODEPATH, sn);
        }
        add_cmd("Pins: Toggle Pin on Selected", viewer_node_name(st, sn), "", 80, PACT_TOGGLE_PIN, sn);
    } else if (st.selected_edge >= 0) {
        int se = st.selected_edge;
        add_cmd("Prompt: Explain Selected Edge", "Add Explain note to selected edge", "", 92, PACT_EXPLAIN_EDGE, se);
        add_cmd("Prompt: Add Custom Note to Selected Edge...", "Open custom note input for selected edge", "", 91, PACT_CUSTOM_NOTE_EDGE, se);
    }

    /* Filter & Codepath Verbs */
    add_cmd("Filter: Toggle Architectural Flow Arrows", st.show_file_edges ? "Currently ON" : "Currently OFF", "", 75, PACT_TOGGLE_FILE_EDGES);
    add_cmd("Filter: Toggle Hide Unused", st.hide_unused ? "Currently ON" : "Currently OFF", "", 74, PACT_TOGGLE_HIDE_UNUSED);
    add_cmd("Filter: Toggle Hide Static Helpers", st.hide_static ? "Currently ON" : "Currently OFF", "", 73, PACT_TOGGLE_HIDE_STATIC);
    add_cmd("Filter: Toggle All Node Edges", st.show_all_edges ? "Currently ON" : "Currently OFF", "E", 72, PACT_TOGGLE_ALL_EDGES);
    add_cmd("Filter: Toggle Changed Only (Git Diff)", st.filter_changed_only ? "Currently ON" : "Highlight modified + 1-hop blast radius", "", 76, PACT_TOGGLE_CHANGED_ONLY);
    add_cmd("Git: Refresh Diff Overlay", st.git_diff_summary.empty() ? "Check working tree vs HEAD" : st.git_diff_summary.c_str(), "", 71, PACT_REFRESH_GIT_DIFF);
    add_cmd("Prompt: Toggle Auto-Copy Clipboard", st.auto_copy_prompt ? "Currently ON" : "Currently OFF", "", 69, PACT_TOGGLE_AUTO_COPY);
    add_cmd("File: Toggle Auto-Watch on Save", st.auto_watch ? "Currently ON (auto re-index)" : "Currently OFF", "", 68, PACT_TOGGLE_AUTO_WATCH);
    add_cmd("Codepath: Increase Depth (+)", "Expand call graph one level deeper", "", 65, PACT_CP_DEPTH_DELTA, +1);
    add_cmd("Codepath: Decrease Depth (-)", "Shrink call graph one level", "", 64, PACT_CP_DEPTH_DELTA, -1);
    add_cmd("Codepath: Toggle Static Functions", st.codepath_show_static ? "Currently ON" : "Currently OFF", "", 63, PACT_CP_TOGGLE_STATIC);
    add_cmd("Pins: Save Pins (pins.mcpin)", "Persist pinned nodes & positions", "", 62, PACT_SAVE_PINS);
    {
        char upd_det[128];
        snprintf(upd_det, sizeof(upd_det), "Installed %s — check GitHub Releases", viewer_app_version());
        add_cmd("App: Check for Updates", upd_det, "", 61, PACT_CHECK_UPDATES);
    }
    add_cmd("Selection: Clear Selection", "Deselect current node or edge", "Esc", 60, PACT_CLEAR_SEL);

    /* Build Targets */
    if (!st.targets.empty()) {
        PalEntry e;
        e.section = PSECT_TARGET;
        e.tag = "TARGET";
        e.title = "Target: All Targets";
        e.detail = "Show every file and symbol";
        e.importance = 70;
        e.action = PACT_SET_TARGET;
        e.arg = -1;
        all.push_back(std::move(e));
        for (size_t ti = 0; ti < st.targets.size(); ti++) {
            PalEntry te;
            te.section = PSECT_TARGET;
            te.tag = "TARGET";
            te.title = "Target: " + st.targets[ti].name;
            char d[64];
            snprintf(d, sizeof(d), "%d source files", st.targets[ti].source_file_count);
            te.detail = d;
            te.importance = 68;
            te.action = PACT_SET_TARGET;
            te.arg = (int)ti;
            all.push_back(std::move(te));
        }
    }

    /* Recent Projects */
    for (size_t ri = 0; ri < st.recent_paths.size(); ri++) {
        const std::string &rp = st.recent_paths[ri];
        PalEntry re;
        re.section = PSECT_TARGET;
        re.tag = "PROJECT";
        fs::path fp(rp);
        std::string base = fp.filename().string();
        re.title = "Open Recent: " + (base.empty() ? rp : base);
        re.detail = rp;
        re.importance = 65 - (int)ri;
        re.action = PACT_OPEN_RECENT;
        re.arg = (int)ri;
        all.push_back(std::move(re));
    }

    /* Nouns: Every Struct & Function in the current layout (recency-boosted!) */
    for (size_t i = 0; i < st.nodes.size(); i++) {
        const GraphNode &n = st.nodes[i];
        const char *nm = viewer_node_name(st, (int)i);
        if (!nm || !nm[0]) continue;
        std::string sid = n.is_struct ? st.idx.structs[n.row_idx].sid : st.idx.funcs[n.row_idx].sid;
        int rec = 0;
        for (size_t r = 0; r < st.recent_sids.size(); r++) {
            if (st.recent_sids[r] == sid) { rec = (int)(st.recent_sids.size() - r); break; }
        }
        PalEntry se;
        se.section = (empty_q && rec > 0) ? PSECT_RECENT : PSECT_SYMBOL;
        se.tag = n.is_struct ? "STRUCT" : (n.role == NodeRole::EntryPoint ? "ENTRY" : "FN");
        se.title = nm;
        char d[128];
        if (n.is_struct) {
            char bstr[32];
            viewer_format_bytes(st.idx.structs[n.row_idx].size_bytes, bstr, sizeof(bstr));
            snprintf(d, sizeof(d), "%s | %u fields | %s", bstr, st.idx.structs[n.row_idx].field_count, viewer_node_file_base(st, (int)i));
            se.importance = 50 + (int)std::min<uint32_t>(40, st.idx.structs[n.row_idx].field_count);
        } else {
            snprintf(d, sizeof(d), "%d LOC | x%d | %s", n.loc, n.callsite_count, viewer_node_file_base(st, (int)i));
            se.importance = (n.role == NodeRole::EntryPoint ? 80 : (n.role == NodeRole::PublicFunc ? 45 : 20))
                          + std::min(30, n.callsite_count);
        }
        se.detail = d;
        se.recency = rec;
        se.action = PACT_SELECT_NODE;
        se.arg = (int)i;
        all.push_back(std::move(se));
    }

    /* Nouns: Files (zoom straight to container) */
    if (st.view_mode == ViewMode::FileTU) {
        for (size_t ci = 0; ci < st.containers.size(); ci++) {
            const ContainerBox &cb = st.containers[ci];
            PalEntry fe;
            fe.section = PSECT_SYMBOL;
            fe.tag = "FILE";
            fe.title = cb.title;
            char d[96];
            snprintf(d, sizeof(d), "%d LOC | %d fn | %d st", cb.total_loc, cb.func_count, cb.struct_count);
            fe.detail = d;
            fe.importance = 40;
            fe.action = PACT_ZOOM_CONTAINER;
            fe.arg = (int)ci;
            all.push_back(std::move(fe));
        }
    }

    /* Filter & Rank */
    std::vector<int> shown;
    shown.reserve(all.size());
    for (size_t i = 0; i < all.size(); i++) {
        if (empty_q) {
            /* Empty query: show Recent Symbols + Top Commands (Prospero style) */
            if (all[i].section == PSECT_RECENT || all[i].section == PSECT_CMD) {
                all[i].score = all[i].importance + all[i].recency * 20;
                shown.push_back((int)i);
            }
        } else {
            int total = 0;
            bool ok = true;
            for (const auto &w : words) {
                int s1 = score_word(all[i].title, w);
                int s2 = score_word(all[i].tag, w);
                int s3 = score_word(all[i].detail, w);
                int best = std::max({s1 >= 0 ? s1 * 2 : -1, s2, s3});
                if (best < 0) { ok = false; break; }
                total += best;
            }
            if (ok) {
                all[i].score = total + all[i].recency * 18;
                shown.push_back((int)i);
            }
        }
    }

    std::sort(shown.begin(), shown.end(), [&](int a, int b) {
        if (all[a].section != all[b].section) return all[a].section < all[b].section;
        if (all[a].score != all[b].score) return all[a].score > all[b].score;
        if (all[a].recency != all[b].recency) return all[a].recency > all[b].recency;
        return all[a].importance > all[b].importance;
    });

    if (shown.size() > 60) shown.resize(60);
    int n = (int)shown.size();
    if (st.cmd_palette_sel >= n) st.cmd_palette_sel = std::max(0, n - 1);

    /* Keyboard navigation */
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
        if (n > 0) st.cmd_palette_sel = (st.cmd_palette_sel + 1) % n;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
        if (n > 0) st.cmd_palette_sel = (st.cmd_palette_sel + n - 1) % n;
    }
    bool submit = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
    bool esc = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

    if (esc) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    int trigger_idx = -1;
    if (submit && n > 0 && st.cmd_palette_sel >= 0 && st.cmd_palette_sel < n) {
        trigger_idx = shown[st.cmd_palette_sel];
    }

    /* Render scrollable results with section headings and match highlights */
    ImGui::Spacing();
    float row_h = std::max(22.0f * us, ImGui::GetTextLineHeight() + 6.0f * us);
    float tag_w = ImGui::CalcTextSize("STRUCT").x + 12.0f * us;
    float max_list_h = std::min(380.0f * us, vp->Size.y * 0.55f);
    ImGui::BeginChild("##pal_list", ImVec2(0.0f, std::min(max_list_h, std::max(80.0f * us, (float)n * (row_h + 5.0f * us) + 36.0f * us))), true);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImU32 mark_col = IM_COL32(100, 175, 255, 255);
    ImU32 text_col = IM_COL32(236, 238, 242, 255);
    ImU32 dim_col  = IM_COL32(142, 150, 166, 255);

    static const char *sect_names[4] = { "Recently Visited", "Commands", "Targets & Projects", "Symbols & Files" };
    int last_sect = -1;
    float text_y_off = std::max(1.0f, (row_h - ImGui::GetTextLineHeight()) * 0.5f);

    for (int row = 0; row < n; row++) {
        const PalEntry &pe = all[shown[row]];
        if (pe.section != last_sect) {
            if (last_sect >= 0) ImGui::Spacing();
            ImGui::TextDisabled("%s", sect_names[pe.section]);
            last_sect = pe.section;
        }
        bool is_sel = (row == st.cmd_palette_sel);
        ImVec2 at = ImGui::GetCursorScreenPos();
        float rw = ImGui::GetContentRegionAvail().x;
        ImGui::PushID(row);
        if (ImGui::Selectable("##palrow", is_sel, 0, ImVec2(rw, row_h))) {
            trigger_idx = shown[row];
        }
        if (is_sel && (ImGui::IsKeyPressed(ImGuiKey_UpArrow) || ImGui::IsKeyPressed(ImGuiKey_DownArrow))) {
            ImGui::SetScrollHereY(0.5f);
        }
        ImGui::PopID();

        /* Tag pill */
        ImU32 tag_bg = IM_COL32(42, 54, 74, 220);
        ImU32 tag_fg = IM_COL32(170, 200, 235, 255);
        if (pe.tag == "CMD")      { tag_bg = IM_COL32(46, 68, 102, 230); tag_fg = IM_COL32(185, 220, 255, 255); }
        else if (pe.tag == "STRUCT") { tag_bg = IM_COL32(34, 62, 96, 230); tag_fg = IM_COL32(140, 205, 255, 255); }
        else if (pe.tag == "ENTRY")  { tag_bg = IM_COL32(30, 74, 54, 230); tag_fg = IM_COL32(130, 235, 165, 255); }
        else if (pe.tag == "TARGET") { tag_bg = IM_COL32(78, 56, 32, 230); tag_fg = IM_COL32(248, 195, 110, 255); }
        dl->AddRectFilled(ImVec2(at.x + 2.0f * us, at.y + 2.0f * us),
                          ImVec2(at.x + 2.0f * us + tag_w, at.y + row_h - 2.0f * us), tag_bg, 3.0f * us);
        dl->AddText(ImVec2(at.x + 6.0f * us, at.y + text_y_off), tag_fg, pe.tag.c_str());

        /* Title with character-level match highlighting */
        float x = at.x + tag_w + 10.0f * us;
        std::vector<uint8_t> mk = mark_matches(pe.title, words);
        for (size_t k = 0; k < pe.title.size(); ) {
            size_t j = k;
            while (j < pe.title.size() && mk[j] == mk[k]) j++;
            const char *s0 = pe.title.c_str() + k;
            const char *s1 = pe.title.c_str() + j;
            dl->AddText(ImVec2(x, at.y + text_y_off), mk[k] ? mark_col : text_col, s0, s1);
            x += ImGui::CalcTextSize(s0, s1).x;
            k = j;
        }

        /* Detail & right-aligned shortcut */
        float right_x = at.x + rw - 6.0f * us;
        if (!pe.shortcut.empty()) {
            ImVec2 ss = ImGui::CalcTextSize(pe.shortcut.c_str());
            right_x -= ss.x + 10.0f * us;
            dl->AddText(ImVec2(right_x + 6.0f * us, at.y + text_y_off), IM_COL32(120, 155, 198, 230), pe.shortcut.c_str());
        }
        if (!pe.detail.empty() && x + 20.0f * us < right_x) {
            dl->PushClipRect(ImVec2(x + 8.0f * us, at.y), ImVec2(right_x - 4.0f * us, at.y + row_h), true);
            dl->AddText(ImVec2(x + 10.0f * us, at.y + text_y_off), dim_col, pe.detail.c_str());
            dl->PopClipRect();
        }
    }
    if (n == 0) {
        ImGui::TextDisabled("No matching commands or symbols.");
    }
    ImGui::EndChild();

    ImGui::TextDisabled("Up/Down pick  |  Enter run  |  Esc close");

    if (trigger_idx >= 0 && trigger_idx < (int)all.size()) {
        PalAction act = all[trigger_idx].action;
        int arg = all[trigger_idx].arg;
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        execute_pal_action(st, act, arg, canvas_w, canvas_h);
        return;
    }

    ImGui::EndPopup();
}
