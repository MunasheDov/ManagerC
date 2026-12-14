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
#include <functional>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static ImVec4 rgb_v4(int r, int g, int b, float a = 1.0f) {
    return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a);
}

void viewer_apply_prospero_theme() {
    ImGui::StyleColorsDark();
    ImGuiStyle &s = ImGui::GetStyle();
    s.WindowRounding    = 0.0f;
    s.ChildRounding     = 4.0f;
    s.FrameRounding     = 4.0f;
    s.PopupRounding     = 6.0f;
    s.ScrollbarRounding = 4.0f;
    s.GrabRounding      = 4.0f;
    s.TabRounding       = 4.0f;
    s.ScrollbarSize     = 10.0f;
    s.WindowBorderSize  = 1.0f;
    s.ChildBorderSize   = 1.0f;
    s.PopupBorderSize   = 1.0f;
    s.FramePadding      = ImVec2(7.0f, 4.0f);
    s.ItemSpacing       = ImVec2(7.0f, 5.0f);
    s.TabBarBorderSize  = 1.0f;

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

struct PalEntry {
    int section = PSECT_CMD;
    std::string tag;       /* e.g. "CMD", "STRUCT", "FN", "FILE", "TARGET", "RECENT" */
    std::string title;     /* primary searchable text */
    std::string detail;    /* secondary dim info (file, size, description) */
    std::string shortcut;  /* right-aligned keybinding hint */
    int score = 0;
    int recency = 0;       /* higher = more recently visited */
    int importance = 0;
    std::function<void()> run;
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

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(ImVec2(center.x, ImGui::GetMainViewport()->Pos.y + 84.0f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(720.0f, 0.0f));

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

    auto add_cmd = [&](const char *title, const char *detail, const char *shortcut, int imp, std::function<void()> fn) {
        PalEntry e;
        e.section = PSECT_CMD;
        e.tag = "CMD";
        e.title = title;
        e.detail = detail ? detail : "";
        e.shortcut = shortcut ? shortcut : "";
        e.importance = imp;
        e.run = std::move(fn);
        all.push_back(std::move(e));
    };

    /* Core Navigation & View Verbs */
    add_cmd("View: Architecture (File / TU)", "Layered dependency graph + coupling clusters", "1", 100, [&]() {
        viewer_nav_record_before_move(st); st.view_mode = ViewMode::FileTU; viewer_build_layout(st); viewer_fit_view(st, canvas_w, canvas_h); viewer_nav_record_after_move(st);
    });
    add_cmd("View: Buoyancy / Sedimentation (Git Activity)", "Active code floats to top, ancient untouched code sinks to bottom", "5", 92, [&]() {
        viewer_nav_record_before_move(st);
        st.view_mode = ViewMode::Buoyancy;
        if (st.color_lens == ColorLens::Role && st.git_history.ready && st.git_history.is_git_repo)
            st.color_lens = st.buoyancy_by_heat ? ColorLens::ActivityHeat : ColorLens::AgeSediment;
        viewer_build_layout(st); viewer_fit_view(st, canvas_w, canvas_h); viewer_nav_record_after_move(st);
    });
    add_cmd("Lens: Role (Default Colors)", "Color cards by Entry / Public / Static / Struct role", "", 85, [&]() { st.color_lens = ColorLens::Role; });
    add_cmd("Lens: Git Activity Heat", "Thermal heatmap of recency-weighted churn", "", 86, [&]() { st.color_lens = ColorLens::ActivityHeat; });
    add_cmd("Lens: Age / Sediment", "Color by time since last commit (ancient blue -> recent gold)", "", 85, [&]() { st.color_lens = ColorLens::AgeSediment; });
    add_cmd("Lens: Author (Git Blame)", "Color files by dominant git author + ownership strip", "", 84, [&]() { st.color_lens = ColorLens::BlameAuthor; });
    add_cmd("Lens: Diff Status (+/-/~)", "Highlight modified / added / deleted files", "", 84, [&]() { st.color_lens = ColorLens::DiffStatus; });
    add_cmd("Lens: Language", "Color cards by programming language", "", 80, [&]() { st.color_lens = ColorLens::Language; });
    add_cmd("Filter: Toggle Fossils Only (>180d)", "Highlight ancient load-bearing files", "", 78, [&]() { st.filters.fossils_only = !st.filters.fossils_only; });
    add_cmd("Filter: Toggle Hide vs Dim", "Hide filtered-out items instead of dimming them", "", 78, [&]() { st.filters.hide_filtered = !st.filters.hide_filtered; });
    add_cmd("Filter: Clear All Filters", "Reset all active filters and language/diff masks", "", 82, [&]() { st.filters.clear(); st.filter_changed_only = false; st.active_lang = 0; });
    add_cmd("Diff: Working Tree (HEAD)", "Compare working tree against HEAD", "", 83, [&]() { st.diff_scope = DiffScope::WorkingTree; viewer_refresh_git_diff(st); });
    add_cmd("Diff: Last Commit (HEAD~1..HEAD)", "Inspect changes in the most recent commit", "", 83, [&]() { st.diff_scope = DiffScope::LastCommit; st.color_lens = ColorLens::DiffStatus; viewer_refresh_git_diff(st); });
    add_cmd("Diff: Branch vs main/master", "Inspect all changes on current branch", "", 82, [&]() { st.diff_scope = DiffScope::BranchVsMain; st.color_lens = ColorLens::DiffStatus; viewer_refresh_git_diff(st); });
    add_cmd("Timeline: Toggle Commit Scrubber", "Scrub through git history with anchored birth/death animation", "T", 86, [&]() { st.timeline.open = !st.timeline.open; });
    add_cmd("Blame: Toggle Line-Level Blame Gutter", "Show author-colored git blame gutter in Inspector & zoomed bodies", "", 80, [&]() { st.show_blame_gutter = !st.show_blame_gutter; });
    add_cmd("View: Struct Primacy (Dataflow)", "Producer -> State -> Consumer dataflow graph", "2", 99, [&]() {
        viewer_nav_record_before_move(st); st.view_mode = ViewMode::StructPrimacy; viewer_build_layout(st); viewer_fit_view(st, canvas_w, canvas_h); viewer_nav_record_after_move(st);
    });
    add_cmd("View: Classes (OOP / C-OOP)", "Class cards grouping state/fields with owned methods (C#/C++/Py/C)", "3", 98, [&]() {
        viewer_nav_record_before_move(st); st.view_mode = ViewMode::Classes; viewer_build_layout(st); viewer_fit_view(st, canvas_w, canvas_h); viewer_nav_record_after_move(st);
    });
    add_cmd("View: Codepath (Call Graph)", "Left-to-right execution spine with struct READ/MUTATE pills", "4", 97, [&]() {
        viewer_nav_record_before_move(st); st.view_mode = ViewMode::Codepath; viewer_build_layout(st); viewer_fit_view(st, canvas_w, canvas_h); viewer_nav_record_after_move(st);
    });
    add_cmd("File: Open Project or Index...", "Prospero-style path picker & recent projects", "Ctrl+O", 97, [&]() {
        viewer_request_open_dialog(st);
    });
    if (!st.project_dir.empty()) {
        add_cmd("File: Re-index Current Project", "Force fresh parallel libclang index", "Ctrl+R", 90, [&]() {
            st.reindex_requested = true;
        });
    }
    add_cmd("Camera: Fit All to View", "Frame entire graph in viewport", "F", 95, [&]() {
        viewer_nav_record_before_move(st);
        viewer_fit_view(st, canvas_w, canvas_h);
        viewer_nav_record_after_move(st);
    });
    add_cmd("Debug: Toggle Profiler HUD", McProfiler::get().show_hud ? "Currently ON" : "Currently OFF", "F3", 65, [&]() {
        McProfiler::get().show_hud = !McProfiler::get().show_hud;
    });
    add_cmd("Render: Toggle SDF Rects (GPU Instanced)", st.use_sdf_rects ? "Currently ON (SDF)" : "Currently OFF (ImGui LOD)", "", 64, [&]() {
        st.use_sdf_rects = !st.use_sdf_rects;
    });

    /* Prompt & Annotation Verbs */
    add_cmd("Prompt: Pack & Copy to Clipboard", "Compile all notes into action-oriented Markdown prompt", "Ctrl+C", 96, [&]() {
        viewer_rebuild_prompt(st);
        if (!st.packed_prompt.empty()) {
            int ok = (SDL_SetClipboardText(st.packed_prompt.c_str()) == 0);
            st.status_msg = ok ? "Copied prompt to clipboard" : "Clipboard copy failed";
            st.status_time = ImGui::GetTime();
        }
    });
    if (!st.annotations.empty()) {
        add_cmd("Prompt: Clear All Notes", "Remove every queued annotation", "", 88, [&]() {
            viewer_clear_all_notes(st);
        });
    }
    if (st.selected_node >= 0 && st.selected_node < (int)st.nodes.size()) {
        int sn = st.selected_node;
        add_cmd("Prompt: Explain Selected", viewer_node_name(st, sn), "", 92, [&, sn]() {
            viewer_add_note(st, sn, -1, st.note_field_idx,
                            st.nodes[sn].is_struct ? "Explain how this is structured and used."
                                                   : "Explain what this function does and why.");
        });
        add_cmd("Prompt: Ask Why on Selected", viewer_node_name(st, sn), "", 91, [&, sn]() {
            viewer_add_note(st, sn, -1, st.note_field_idx, "Why does this exist / why is it designed this way?");
        });
        add_cmd("Prompt: Add Custom Note to Selected...", viewer_node_name(st, sn), "", 90, [&, sn]() {
            viewer_open_note_popup(st, sn, -1, st.note_field_idx);
        });
        add_cmd("Prompt: Clear Notes on Selected (+ Edges)", viewer_node_name(st, sn), "", 85, [&, sn]() {
            viewer_clear_node_notes(st, sn);
        });
        if (!st.nodes[sn].is_struct) {
            add_cmd("Codepath: Trace Selected Function", viewer_node_name(st, sn), "", 89, [&, sn]() {
                st.codepath_root_fn = st.nodes[sn].row_idx;
                st.view_mode = ViewMode::Codepath;
                viewer_build_layout(st);
                viewer_fit_view(st, canvas_w, canvas_h);
            });
        }
        add_cmd("Pins: Toggle Pin on Selected", viewer_node_name(st, sn), "", 80, [&, sn]() {
            viewer_toggle_pin(st, sn);
        });
    } else if (st.selected_edge >= 0) {
        int se = st.selected_edge;
        add_cmd("Prompt: Explain Selected Edge", "Add Explain note to selected edge", "", 92, [&, se]() {
            viewer_add_note(st, -1, se, INDEX_INVALID_IDX, "Explain this interaction and why it happens here.");
        });
        add_cmd("Prompt: Add Custom Note to Selected Edge...", "Open custom note input for selected edge", "", 91, [&, se]() {
            viewer_open_note_popup(st, -1, se, INDEX_INVALID_IDX);
        });
    }

    /* Filter & Codepath Verbs */
    add_cmd("Filter: Toggle Architectural Flow Arrows", st.show_file_edges ? "Currently ON" : "Currently OFF", "", 75, [&]() {
        st.show_file_edges = !st.show_file_edges;
    });
    add_cmd("Filter: Toggle Hide Unused", st.hide_unused ? "Currently ON" : "Currently OFF", "", 74, [&]() {
        st.hide_unused = !st.hide_unused;
    });
    add_cmd("Filter: Toggle Hide Static Helpers", st.hide_static ? "Currently ON" : "Currently OFF", "", 73, [&]() {
        st.hide_static = !st.hide_static;
    });
    add_cmd("Filter: Toggle All Node Edges", st.show_all_edges ? "Currently ON" : "Currently OFF", "E", 72, [&]() {
        st.show_all_edges = !st.show_all_edges;
    });
    add_cmd("Filter: Toggle Changed Only (Git Diff)", st.filter_changed_only ? "Currently ON" : "Highlight modified + 1-hop blast radius", "", 76, [&]() {
        st.filter_changed_only = !st.filter_changed_only;
    });
    add_cmd("Git: Refresh Diff Overlay", st.git_diff_summary.empty() ? "Check working tree vs HEAD" : st.git_diff_summary.c_str(), "", 71, [&]() {
        viewer_refresh_git_diff(st);
        st.status_msg = st.git_diff_summary.empty() ? "Working tree clean" : st.git_diff_summary;
        st.status_time = ImGui::GetTime();
    });
    add_cmd("Prompt: Toggle Auto-Copy Clipboard", st.auto_copy_prompt ? "Currently ON" : "Currently OFF", "", 69, [&]() {
        st.auto_copy_prompt = !st.auto_copy_prompt;
    });
    add_cmd("File: Toggle Auto-Watch on Save", st.auto_watch ? "Currently ON (auto re-index)" : "Currently OFF", "", 68, [&]() {
        st.auto_watch = !st.auto_watch;
    });
    add_cmd("Codepath: Increase Depth (+)", "Expand call graph one level deeper", "", 65, [&]() {
        if (st.codepath_max_depth < 8) {
            st.codepath_max_depth++;
            if (st.view_mode == ViewMode::Codepath) { viewer_build_layout(st); viewer_fit_view(st, canvas_w, canvas_h); }
        }
    });
    add_cmd("Codepath: Decrease Depth (-)", "Shrink call graph one level", "", 64, [&]() {
        if (st.codepath_max_depth > 1) {
            st.codepath_max_depth--;
            if (st.view_mode == ViewMode::Codepath) { viewer_build_layout(st); viewer_fit_view(st, canvas_w, canvas_h); }
        }
    });
    add_cmd("Codepath: Toggle Static Functions", st.codepath_show_static ? "Currently ON" : "Currently OFF", "", 63, [&]() {
        st.codepath_show_static = !st.codepath_show_static;
        if (st.view_mode == ViewMode::Codepath) { viewer_build_layout(st); viewer_fit_view(st, canvas_w, canvas_h); }
    });
    add_cmd("Pins: Save Pins (pins.marshal)", "Persist pinned nodes & positions", "", 62, [&]() {
        bool ok = viewer_save_pins(st, viewer_pins_path(st));
        st.status_msg = ok ? "Saved pins.marshal" : "Failed to save pins.marshal";
        st.status_time = ImGui::GetTime();
    });
    add_cmd("Selection: Clear Selection", "Deselect current node or edge", "Esc", 60, [&]() {
        st.selected_node = -1; st.selected_edge = -1; st.focused_node = -1; st.selected_sid.clear();
    });

    /* Build Targets */
    if (!st.targets.empty()) {
        PalEntry e;
        e.section = PSECT_TARGET;
        e.tag = "TARGET";
        e.title = "Target: All Targets";
        e.detail = "Show every file and symbol";
        e.importance = 70;
        e.run = [&]() { st.active_target = -1; };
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
            te.run = [&, ti]() { st.active_target = (int)ti; };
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
        re.run = [&, rp]() { st.pending_open_path = rp; };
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
        se.run = [&, i]() { viewer_select_node(st, (int)i, true); };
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
            fe.run = [&, ci]() {
                if (ci >= st.containers.size()) return;
                const auto &c = st.containers[ci];
                viewer_nav_record_before_move(st);
                float gw = std::max(1.0f, c.x1 - c.x0), gh = std::max(1.0f, c.y1 - c.y0);
                float z = std::max(0.42f, std::min(1.05f, std::min((canvas_w - 80.0f) / gw, (canvas_h - 80.0f) / gh)));
                st.cam.zoom = st.cam.target_zoom = z;
                st.cam.easing = false;
                st.cam.pan_x = canvas_w * 0.5f - (c.x0 + c.x1) * 0.5f * z;
                st.cam.pan_y = canvas_h * 0.5f - (c.y0 + c.y1) * 0.5f * z;
                viewer_nav_record_after_move(st);
            };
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
    ImGui::BeginChild("##pal_list", ImVec2(0.0f, std::min(380.0f, std::max(80.0f, (float)n * 27.0f + 36.0f))), true);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImU32 mark_col = IM_COL32(100, 175, 255, 255);
    ImU32 text_col = IM_COL32(236, 238, 242, 255);
    ImU32 dim_col  = IM_COL32(142, 150, 166, 255);

    static const char *sect_names[4] = { "Recently Visited", "Commands", "Targets & Projects", "Symbols & Files" };
    int last_sect = -1;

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
        if (ImGui::Selectable("##palrow", is_sel, 0, ImVec2(rw, 22.0f))) {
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
        dl->AddRectFilled(ImVec2(at.x + 2.0f, at.y + 2.0f), ImVec2(at.x + 56.0f, at.y + 20.0f), tag_bg, 3.0f);
        dl->AddText(ImVec2(at.x + 6.0f, at.y + 3.0f), tag_fg, pe.tag.c_str());

        /* Title with character-level match highlighting */
        float x = at.x + 64.0f;
        std::vector<uint8_t> mk = mark_matches(pe.title, words);
        for (size_t k = 0; k < pe.title.size(); ) {
            size_t j = k;
            while (j < pe.title.size() && mk[j] == mk[k]) j++;
            const char *s0 = pe.title.c_str() + k;
            const char *s1 = pe.title.c_str() + j;
            dl->AddText(ImVec2(x, at.y + 3.0f), mk[k] ? mark_col : text_col, s0, s1);
            x += ImGui::CalcTextSize(s0, s1).x;
            k = j;
        }

        /* Detail & right-aligned shortcut */
        float right_x = at.x + rw - 6.0f;
        if (!pe.shortcut.empty()) {
            ImVec2 ss = ImGui::CalcTextSize(pe.shortcut.c_str());
            right_x -= ss.x + 10.0f;
            dl->AddText(ImVec2(right_x + 6.0f, at.y + 3.0f), IM_COL32(120, 155, 198, 230), pe.shortcut.c_str());
        }
        if (!pe.detail.empty() && x + 20.0f < right_x) {
            dl->PushClipRect(ImVec2(x + 8.0f, at.y), ImVec2(right_x - 4.0f, at.y + 22.0f), true);
            dl->AddText(ImVec2(x + 10.0f, at.y + 3.0f), dim_col, pe.detail.c_str());
            dl->PopClipRect();
        }
    }
    if (n == 0) {
        ImGui::TextDisabled("No matching commands or symbols.");
    }
    ImGui::EndChild();

    ImGui::TextDisabled("Up/Down pick  |  Enter run  |  Esc close");

    if (trigger_idx >= 0 && trigger_idx < (int)all.size()) {
        auto fn = all[trigger_idx].run;
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        if (fn) fn();
        return;
    }

    ImGui::EndPopup();
}
