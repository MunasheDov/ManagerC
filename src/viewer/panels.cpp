#include "viewer_state.h"
#include "mc_prof.h"
#include "imgui.h"
#include <SDL.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

static void sync_clipboard_if_auto(ViewerState &st) {
    if (!st.auto_copy_prompt) return;
    if (!st.packed_prompt.empty()) {
        if (SDL_SetClipboardText(st.packed_prompt.c_str()) == 0) {
            st.status_msg = "Prompt auto-copied to clipboard";
            st.status_time = ImGui::GetTime();
        }
    }
}

static void add_or_update_annotation(ViewerState &st, const Annotation &an) {
    st.annotations.push_back(an);
    viewer_rebuild_prompt(st);
    sync_clipboard_if_auto(st);
}

void viewer_add_note(ViewerState &st, int node_idx, int edge_idx, uint32_t field_idx, const char *note_text,
                     uint32_t file_idx, uint32_t line_start, uint32_t line_end) {
    if (!note_text || !note_text[0]) return;
    Annotation an = {};
    an.fn_idx = INDEX_INVALID_IDX;
    an.struct_idx = INDEX_INVALID_IDX;
    an.field_idx = INDEX_INVALID_IDX;
    an.file_idx = INDEX_INVALID_IDX;
    an.line_start = line_start;
    an.line_end = line_end;
    an.edge_idx = -1;
    an.level = 1;

    if (edge_idx >= 0 && (uint32_t)edge_idx < st.idx.edge_count) {
        an.edge_idx = edge_idx;
    } else if (file_idx != INDEX_INVALID_IDX && file_idx < st.idx.file_count) {
        an.file_idx = file_idx;
    } else if (node_idx >= 0 && node_idx < (int)st.nodes.size()) {
        const GraphNode &n = st.nodes[node_idx];
        if (n.is_struct) {
            an.struct_idx = n.row_idx;
            an.field_idx = field_idx;
            an.level = 1;
        } else {
            an.fn_idx = n.row_idx;
            an.level = 2;
        }
    } else {
        return;
    }

    snprintf(an.note, sizeof(an.note), "%s", note_text);
    add_or_update_annotation(st, an);
}

void viewer_clear_node_notes(ViewerState &st, int node_idx) {
    if (node_idx < 0 || node_idx >= (int)st.nodes.size()) return;
    const GraphNode &n = st.nodes[node_idx];
    size_t before = st.annotations.size();
    st.annotations.erase(
        std::remove_if(st.annotations.begin(), st.annotations.end(), [&](const Annotation &an) {
            if (n.is_struct) {
                if (an.struct_idx == n.row_idx) return true;
                if (an.field_idx != INDEX_INVALID_IDX && n.row_idx < st.idx.struct_count) {
                    const StructRow &sr = st.idx.structs[n.row_idx];
                    if (an.field_idx >= sr.field_start && an.field_idx < sr.field_start + sr.field_count)
                        return true;
                }
                if (an.edge_idx >= 0 && (uint32_t)an.edge_idx < st.idx.edge_count) {
                    if (st.idx.edges[an.edge_idx].struct_idx == n.row_idx) return true;
                }
            } else {
                if (an.fn_idx == n.row_idx) return true;
                if (an.edge_idx >= 0 && (uint32_t)an.edge_idx < st.idx.edge_count) {
                    const EdgeRow &ed = st.idx.edges[an.edge_idx];
                    if (ed.from_fn == n.row_idx || ed.to_fn == n.row_idx) return true;
                }
            }
            return false;
        }),
        st.annotations.end());
    if (st.annotations.size() != before) {
        viewer_rebuild_prompt(st);
        st.status_msg = "Cleared notes for " + std::string(viewer_node_name(st, node_idx));
        st.status_time = ImGui::GetTime();
    }
}

void viewer_clear_file_notes(ViewerState &st, uint32_t file_idx) {
    if (file_idx >= st.idx.file_count) return;
    size_t before = st.annotations.size();
    st.annotations.erase(
        std::remove_if(st.annotations.begin(), st.annotations.end(), [&](const Annotation &an) {
            if (an.file_idx == file_idx) return true;
            if (an.struct_idx != INDEX_INVALID_IDX && an.struct_idx < st.idx.struct_count &&
                st.idx.structs[an.struct_idx].file_idx == file_idx) return true;
            if (an.fn_idx != INDEX_INVALID_IDX && an.fn_idx < st.idx.function_count &&
                st.idx.funcs[an.fn_idx].file_idx == file_idx) return true;
            if (an.edge_idx >= 0 && (uint32_t)an.edge_idx < st.idx.edge_count) {
                const EdgeRow &ed = st.idx.edges[an.edge_idx];
                if (ed.from_fn < st.idx.function_count && st.idx.funcs[ed.from_fn].file_idx == file_idx) return true;
            }
            return false;
        }),
        st.annotations.end());
    if (st.annotations.size() != before) {
        viewer_rebuild_prompt(st);
        const char *p = st.idx.files[file_idx].path;
        st.status_msg = "Cleared notes for " + std::string(viewer_basename_cstr(p));
        st.status_time = ImGui::GetTime();
    }
}

void viewer_clear_all_notes(ViewerState &st) {
    if (st.annotations.empty()) return;
    st.annotations.clear();
    st.packed_prompt.clear();
    st.prompt_tokens = 0;
    st.status_msg = "Cleared all notes";
    st.status_time = ImGui::GetTime();
}

void viewer_open_note_popup(ViewerState &st, int node_idx, int edge_idx, uint32_t field_idx,
                            uint32_t file_idx, uint32_t line_start, uint32_t line_end) {
    st.note_popup_open_req = true;
    st.note_popup_node = node_idx;
    st.note_popup_edge = edge_idx;
    st.note_popup_field = field_idx;
    st.note_popup_file = file_idx;
    st.note_popup_line_start = line_start;
    st.note_popup_line_end = line_end;
    st.note_buf[0] = '\0';
    if (st.timeline.open && st.git_history.ready && !st.git_history.commits.empty()) {
        int nc = (int)st.git_history.commits.size();
        int cur = std::max(0, std::min(nc - 1, st.timeline.cursor));
        if (st.timeline.range_anchor >= 0 && st.timeline.range_anchor < nc && st.timeline.range_anchor != cur) {
            int lo = std::min(cur, st.timeline.range_anchor);
            int hi = std::max(cur, st.timeline.range_anchor);
            snprintf(st.note_buf, sizeof(st.note_buf), "[commits %s..%s] ",
                     st.git_history.commits[hi].short_hash.c_str(),
                     st.git_history.commits[lo].short_hash.c_str());
        } else {
            snprintf(st.note_buf, sizeof(st.note_buf), "[commit %s] ",
                     st.git_history.commits[cur].short_hash.c_str());
        }
    }
}

void viewer_draw_note_popup(ViewerState &st) {
    if (st.note_popup_open_req) {
        ImGui::OpenPopup("Custom Note##note_popup");
        st.note_popup_open_req = false;
    }

    float us = viewer_ui_scale(st);
    ImGuiViewport *vp = ImGui::GetMainViewport();
    float pop_w = std::min(480.0f * us, std::max(280.0f, vp->Size.x - 24.0f * us));
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.38f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(pop_w, 0.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("Custom Note##note_popup", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (st.note_popup_edge >= 0 && (uint32_t)st.note_popup_edge < st.idx.edge_count) {
            const EdgeRow &ed = st.idx.edges[st.note_popup_edge];
            const char *from_fn = (ed.from_fn < st.idx.function_count) ? st.idx.funcs[ed.from_fn].name : "?";
            ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.35f, 1.0f), "Edge %s: %s -> %s",
                               edge_kind_name(ed.kind), from_fn, ed.target_name);
        } else if (st.note_popup_file != INDEX_INVALID_IDX && st.note_popup_file < st.idx.file_count) {
            const char *p = st.idx.files[st.note_popup_file].sid;
            if (strncmp(p, "file:", 5) == 0 && p[5]) p += 5;
            ImGui::TextColored(ImVec4(0.62f, 0.85f, 1.0f, 1.0f), "File / Module: %s", p);
        } else if (st.note_popup_node >= 0 && st.note_popup_node < (int)st.nodes.size()) {
            const GraphNode &n = st.nodes[st.note_popup_node];
            if (n.is_struct && st.note_popup_field != INDEX_INVALID_IDX && st.note_popup_field < st.idx.field_count) {
                ImGui::TextColored(ImVec4(0.55f, 0.82f, 1.0f, 1.0f), "Field %s",
                                   st.idx.fields[st.note_popup_field].sid);
            } else if (n.is_struct) {
                ImGui::TextColored(ImVec4(0.55f, 0.82f, 1.0f, 1.0f), "struct %s",
                                   viewer_node_name(st, st.note_popup_node));
            } else if (st.note_popup_line_start > 0 && st.note_popup_line_end >= st.note_popup_line_start) {
                ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.45f, 1.0f), "%s() lines %u-%u",
                                   viewer_node_name(st, st.note_popup_node),
                                   st.note_popup_line_start, st.note_popup_line_end);
            } else {
                ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.45f, 1.0f), "%s()",
                                   viewer_node_name(st, st.note_popup_node));
            }
        }
        ImGui::TextDisabled("Enter your question or requested change (Ctrl+Enter to submit, Esc to cancel):");
        ImGui::Spacing();

        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputTextMultiline("##popup_note_input", st.note_buf, sizeof(st.note_buf), ImVec2(-FLT_MIN, 92.0f * us));

        ImGuiIO &io = ImGui::GetIO();
        bool submit = (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Enter));
        bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape);

        ImGui::Spacing();
        if (ImGui::Button("Add Note  (Ctrl+Enter)") || submit) {
            if (st.note_buf[0]) {
                viewer_add_note(st, st.note_popup_node, st.note_popup_edge, st.note_popup_field,
                                st.note_buf, st.note_popup_file,
                                st.note_popup_line_start, st.note_popup_line_end);
                st.note_buf[0] = '\0';
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || cancel) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

static ImVec4 edge_kind_color_v4(uint32_t kind) {
    switch (kind) {
        case EDGE_MUTATE:   return ImVec4(0.95f, 0.42f, 0.38f, 1.0f);
        case EDGE_INIT:
        case EDGE_DESTROY:  return ImVec4(0.95f, 0.72f, 0.32f, 1.0f);
        case EDGE_READ:     return ImVec4(0.45f, 0.78f, 0.98f, 1.0f);
        case EDGE_CALLBACK:
        case EDGE_INDIRECT: return ImVec4(0.80f, 0.55f, 0.98f, 1.0f);
        default:            return ImVec4(0.68f, 0.88f, 0.68f, 1.0f);
    }
}

static int score_search_match(const char *hay, const char *needle) {
    if (!needle || !needle[0]) return 10;
    if (!hay || !hay[0]) return -1;
    std::string h(hay), q(needle);
    for (char &c : h) c = (char)std::tolower((unsigned char)c);
    for (char &c : q) c = (char)std::tolower((unsigned char)c);
    if (h == q) return 400;
    if (h.rfind(q, 0) == 0) return 300 - (int)std::min<size_t>(50, h.size() - q.size());
    size_t pos = h.find(q);
    if (pos != std::string::npos) return 200 - (int)std::min<size_t>(50, pos);
    size_t hi = 0, qi = 0;
    while (hi < h.size() && qi < q.size()) {
        if (h[hi] == q[qi]) qi++;
        hi++;
    }
    if (qi == q.size()) return 80;
    return -1;
}

static int node_recency_bonus(const ViewerState &st, int ni) {
    if (ni < 0 || ni >= (int)st.nodes.size() || st.recent_sids.empty()) return 0;
    const GraphNode &n = st.nodes[ni];
    const char *sid = n.is_struct ? st.idx.structs[n.row_idx].sid : st.idx.funcs[n.row_idx].sid;
    for (size_t i = 0; i < st.recent_sids.size(); i++) {
        if (st.recent_sids[i] == sid) return (int)(100 - std::min<size_t>(90, i * 6));
    }
    return 0;
}

static bool node_has_any_notes(const ViewerState &st, int node_idx) {
    if (node_idx < 0 || node_idx >= (int)st.nodes.size()) return false;
    const GraphNode &n = st.nodes[node_idx];
    for (const auto &an : st.annotations) {
        if (n.is_struct) {
            if (an.struct_idx == n.row_idx) return true;
            if (an.edge_idx >= 0 && (uint32_t)an.edge_idx < st.idx.edge_count &&
                st.idx.edges[an.edge_idx].struct_idx == n.row_idx) return true;
        } else {
            if (an.fn_idx == n.row_idx) return true;
            if (an.edge_idx >= 0 && (uint32_t)an.edge_idx < st.idx.edge_count) {
                const EdgeRow &ed = st.idx.edges[an.edge_idx];
                if (ed.from_fn == n.row_idx || ed.to_fn == n.row_idx) return true;
            }
        }
    }
    return false;
}

void viewer_draw_toolbar(ViewerState &st, float canvas_w, float canvas_h) {
    MC_PROF_SCOPE("panel_toolbar");
    bool has_codepath_bar = (st.view_mode == ViewMode::Codepath);
    bool has_bar3 = has_codepath_bar || !st.breadcrumbs.empty() || !st.pinned_nodes.empty();

    const float us = viewer_ui_scale(st);
    const ImGuiStyle &style = ImGui::GetStyle();
    float avail_w = std::max(200.0f, ImGui::GetContentRegionAvail().x);
    float win_right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
    float sep_w = ImGui::CalcTextSize("|").x + style.ItemSpacing.x * 2.0f;

    auto btn_w = [&](const char *lbl) -> float {
        return ImGui::CalcTextSize(lbl, nullptr, true).x + style.FramePadding.x * 2.0f + 4.0f * us;
    };
    auto chk_w = [&](const char *lbl) -> float {
        return ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(lbl, nullptr, true).x + 4.0f * us;
    };

    bool row_has_items = false;
    bool pending_sep = false;
    auto reset_row = [&]() {
        row_has_items = false;
        pending_sep = false;
    };
    auto mark_sep = [&]() {
        if (row_has_items) pending_sep = true;
    };
    auto flow_item = [&](float est_w) {
        if (row_has_items) {
            float cur_right = ImGui::GetItemRectMax().x;
            float need = style.ItemSpacing.x + (pending_sep ? sep_w : 0.0f) + est_w;
            if (cur_right + need <= win_right) {
                if (pending_sep) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("|");
                }
                ImGui::SameLine();
            }
        }
        pending_sep = false;
        row_has_items = true;
    };

    /* Row 1: Prospero-style Tab Bar for Views + Command Palette + Live Ranked Search */
    static ViewMode last_tab_mode = ViewMode::FileTU;
    bool mode_changed_ext = (last_tab_mode != st.view_mode);

    float tab_w = std::min(465.0f * us, avail_w);
    float tab_h = ImGui::GetFrameHeight() + 6.0f * us;
    ImGui::BeginChild("##tab_strip", ImVec2(tab_w, tab_h), false, ImGuiWindowFlags_NoScrollbar);
    if (ImGui::BeginTabBar("##views_tabbar",
                           ImGuiTabBarFlags_NoCloseWithMiddleMouseButton |
                           ImGuiTabBarFlags_FittingPolicyResizeDown)) {
        ImGuiTabItemFlags f_arch = (mode_changed_ext && st.view_mode == ViewMode::FileTU) ? ImGuiTabItemFlags_SetSelected : 0;
        ImGuiTabItemFlags f_st   = (mode_changed_ext && st.view_mode == ViewMode::StructPrimacy) ? ImGuiTabItemFlags_SetSelected : 0;
        ImGuiTabItemFlags f_cls  = (mode_changed_ext && st.view_mode == ViewMode::Classes) ? ImGuiTabItemFlags_SetSelected : 0;
        ImGuiTabItemFlags f_cp   = (mode_changed_ext && st.view_mode == ViewMode::Codepath) ? ImGuiTabItemFlags_SetSelected : 0;
        ImGuiTabItemFlags f_buoy = (mode_changed_ext && st.view_mode == ViewMode::Buoyancy) ? ImGuiTabItemFlags_SetSelected : 0;

        if (ImGui::BeginTabItem("Architecture", nullptr, f_arch)) {
            if (st.view_mode != ViewMode::FileTU && !mode_changed_ext) {
                viewer_nav_record_before_move(st);
                st.view_mode = ViewMode::FileTU;
                viewer_build_layout(st);
                viewer_fit_view(st, canvas_w, canvas_h);
                viewer_nav_record_after_move(st);
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Structs", nullptr, f_st)) {
            if (st.view_mode != ViewMode::StructPrimacy && !mode_changed_ext) {
                viewer_nav_record_before_move(st);
                st.view_mode = ViewMode::StructPrimacy;
                viewer_build_layout(st);
                viewer_fit_view(st, canvas_w, canvas_h);
                viewer_nav_record_after_move(st);
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Classes", nullptr, f_cls)) {
            if (st.view_mode != ViewMode::Classes && !mode_changed_ext) {
                viewer_nav_record_before_move(st);
                st.view_mode = ViewMode::Classes;
                viewer_build_layout(st);
                viewer_fit_view(st, canvas_w, canvas_h);
                viewer_nav_record_after_move(st);
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Codepath", nullptr, f_cp)) {
            if (st.view_mode != ViewMode::Codepath && !mode_changed_ext) {
                viewer_nav_record_before_move(st);
                st.view_mode = ViewMode::Codepath;
                viewer_build_layout(st);
                viewer_fit_view(st, canvas_w, canvas_h);
                viewer_nav_record_after_move(st);
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Activity", nullptr, f_buoy)) {
            if (st.view_mode != ViewMode::Buoyancy && !mode_changed_ext) {
                viewer_nav_record_before_move(st);
                st.view_mode = ViewMode::Buoyancy;
                if (st.color_lens == ColorLens::Role && st.git_history.ready && st.git_history.is_git_repo)
                    st.color_lens = st.buoyancy_by_heat ? ColorLens::ActivityHeat : ColorLens::AgeSediment;
                if (st.idx.file_count > 100) {
                    st.async_relayout_needed = true;
                } else {
                    viewer_build_layout(st);
                    viewer_fit_view(st, canvas_w, canvas_h);
                }
                viewer_nav_record_after_move(st);
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    last_tab_mode = st.view_mode;
    ImGui::EndChild();
    row_has_items = true;

    const char *cmd_lbl = "Cmd  (Ctrl+K)";
    flow_item(btn_w(cmd_lbl));
    if (ImGui::Button(cmd_lbl)) {
        viewer_request_command_palette(st);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Open Command & Symbol Palette (Ctrl+K or Ctrl+Shift+P)");

    float search_w = std::max(140.0f * us, std::min(230.0f * us, avail_w * 0.28f));
    flow_item(search_w);
    ImGui::SetNextItemWidth(search_w);
    if (st.focus_search) { ImGui::SetKeyboardFocusHere(); st.focus_search = false; }
    bool search_enter = ImGui::InputTextWithHint("##search", "Jump to symbol (/)...", st.search_buf, sizeof(st.search_buf),
                                                 ImGuiInputTextFlags_EnterReturnsTrue);
    bool search_active = ImGui::IsItemActive();
    bool search_edited = ImGui::IsItemEdited();
    ImVec2 search_min = ImGui::GetItemRectMin();
    ImVec2 search_max = ImGui::GetItemRectMax();
    if (search_edited) { st.search_sel = 0; st.search_dropdown = true; }
    if (search_active) st.search_dropdown = true;

    /* Live ranked search suggestions dropdown (likelihood + recency) */
    if (st.search_dropdown && (st.search_buf[0] != '\0' || !st.recent_sids.empty())) {
        struct SearchHit { int ni; int score; bool is_recent; };
        std::vector<SearchHit> hits;
        hits.reserve(st.nodes.size());
        for (size_t i = 0; i < st.nodes.size(); i++) {
            int s = score_search_match(viewer_node_name(st, (int)i), st.search_buf);
            if (s < 0) continue;
            int rb = node_recency_bonus(st, (int)i);
            if (st.search_buf[0] == '\0' && rb == 0) continue;
            hits.push_back({(int)i, s + rb, rb > 0});
        }
        std::sort(hits.begin(), hits.end(), [](const SearchHit &a, const SearchHit &b) {
            return a.score > b.score;
        });
        if (hits.size() > 10) hits.resize(10);

        if (!hits.empty()) {
            if (st.search_sel >= (int)hits.size()) st.search_sel = 0;
            if (search_active) {
                if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) st.search_sel = (st.search_sel + 1) % (int)hits.size();
                if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))   st.search_sel = (st.search_sel - 1 + (int)hits.size()) % (int)hits.size();
                if (ImGui::IsKeyPressed(ImGuiKey_Escape))    st.search_dropdown = false;
            }
            if (search_enter) {
                viewer_select_node(st, hits[st.search_sel].ni, true);
                st.search_dropdown = false;
            } else {
                ImGuiViewport *vp = ImGui::GetMainViewport();
                float drop_w = std::min(320.0f * us, std::max(200.0f * us, vp->Size.x - 16.0f * us));
                float drop_x = std::min(search_min.x, vp->Pos.x + vp->Size.x - drop_w - 8.0f * us);
                ImGui::SetNextWindowPos(ImVec2(std::max(vp->Pos.x + 8.0f * us, drop_x), search_max.y + 2.0f));
                ImGui::SetNextWindowSize(ImVec2(drop_w, 0.0f));
                ImGui::Begin("##search_drop", nullptr,
                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_AlwaysAutoResize);
                bool drop_hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
                for (int hi = 0; hi < (int)hits.size(); hi++) {
                    int ni = hits[hi].ni;
                    const GraphNode &gn = st.nodes[ni];
                    char rlbl[256];
                    snprintf(rlbl, sizeof(rlbl), "%s %s  (%s)%s",
                             gn.is_struct ? "[S]" : "[fn]",
                             viewer_node_name(st, ni),
                             viewer_node_file_base(st, ni),
                             hits[hi].is_recent ? " *" : "");
                    ImGui::PushID(hi);
                    if (ImGui::Selectable(rlbl, hi == st.search_sel)) {
                        viewer_select_node(st, ni, true);
                        st.search_dropdown = false;
                    }
                    ImGui::PopID();
                }
                ImGui::End();
                if (!search_active && !drop_hovered) st.search_dropdown = false;
            }
        } else if (!search_active) {
            st.search_dropdown = false;
        }
    } else if (!search_active) {
        st.search_dropdown = false;
    }

    if (!st.status_msg.empty() && (ImGui::GetTime() - st.status_time) < 3.5) {
        flow_item(ImGui::CalcTextSize(st.status_msg.c_str()).x + 8.0f);
        ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.55f, 1.0f), "%s", st.status_msg.c_str());
    }

    /* Row 2+: Project controls, Target selector, View filters, Timeline, and Rendering (auto-wrapping) */
    reset_row();
    flow_item(btn_w("Open..."));
    if (ImGui::SmallButton("Open...")) {
        viewer_request_open_dialog(st);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Open project directory or .mcidx index (Ctrl+O)");
    if (!st.recent_paths.empty()) {
        flow_item(btn_w("Recent"));
        if (ImGui::SmallButton("Recent")) ImGui::OpenPopup("##recent_popup");
        if (ImGui::BeginPopup("##recent_popup")) {
            for (size_t i = 0; i < st.recent_paths.size(); i++) {
                const std::string &rp = st.recent_paths[i];
                std::error_code ec;
                bool is_dir = fs::is_directory(rp, ec);
                fs::path fp(rp);
                std::string base = fp.filename().string();
                if (base.empty()) base = rp;
                std::string parent = fp.parent_path().string();
                char lbl[512];
                snprintf(lbl, sizeof(lbl), "%s %s  (%s)", is_dir ? "[dir]" : "[idx]", base.c_str(), parent.c_str());
                ImGui::PushID((int)i);
                if (ImGui::MenuItem(lbl)) st.pending_open_path = rp;
                ImGui::PopID();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Open Project or Index...  (Ctrl+O)")) viewer_request_open_dialog(st);
            ImGui::EndPopup();
        }
    }
    if (!st.project_dir.empty()) {
        flow_item(btn_w("Re-index"));
        if (ImGui::SmallButton("Re-index")) st.reindex_requested = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Force fresh re-index of project directory (Ctrl+R)");
    }

    mark_sep();
    if (!st.targets.empty()) {
        const char *cur_tgt = (st.active_target >= 0 && st.active_target < (int)st.targets.size())
                            ? st.targets[st.active_target].name.c_str() : "All Targets";
        float tgt_w = 112.0f * us;
        float tgt_grp_w = tgt_w + ((st.active_target >= 0) ? (style.ItemSpacing.x + chk_w("Hide")) : 0.0f);
        flow_item(tgt_grp_w);
        ImGui::SetNextItemWidth(tgt_w);
        if (ImGui::BeginCombo("##target", cur_tgt)) {
            if (ImGui::Selectable("All Targets", st.active_target < 0)) st.active_target = -1;
            for (size_t ti = 0; ti < st.targets.size(); ti++) {
                char tlbl[128];
                snprintf(tlbl, sizeof(tlbl), "%s (%d files)", st.targets[ti].name.c_str(), st.targets[ti].source_file_count);
                if (ImGui::Selectable(tlbl, st.active_target == (int)ti)) st.active_target = (int)ti;
            }
            ImGui::EndCombo();
        }
        if (st.active_target >= 0) {
            ImGui::SameLine();
            ImGui::Checkbox("Hide", &st.hide_out_of_target);
        }
        mark_sep();
    }

    {
        char z_lbl[16];
        snprintf(z_lbl, sizeof(z_lbl), "%.0f%%", st.cam.zoom * 100.0f);
        flow_item(ImGui::CalcTextSize(z_lbl).x + style.ItemSpacing.x + btn_w("Fit"));
        ImGui::TextDisabled("%s", z_lbl);
        ImGui::SameLine();
        if (ImGui::SmallButton("Fit")) {
            viewer_nav_record_before_move(st);
            viewer_fit_view(st, canvas_w, canvas_h);
            viewer_nav_record_after_move(st);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Fit all to view (F)");
    }
    if (st.view_mode == ViewMode::FileTU) {
        flow_item(chk_w("Flow"));
        ImGui::Checkbox("Flow", &st.show_file_edges);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show bundled File->File dependency arrows at macro zoom");
    } else if (st.view_mode == ViewMode::Buoyancy) {
        const char *blbl = st.buoyancy_by_heat ? "Sort: Heat" : "Sort: Recency";
        flow_item(btn_w(blbl));
        if (ImGui::SmallButton(blbl)) {
            st.buoyancy_by_heat = !st.buoyancy_by_heat;
            if (st.idx.file_count > 100) {
                st.async_relayout_needed = true;
            } else {
                viewer_build_layout(st);
                viewer_fit_view(st, canvas_w, canvas_h);
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Toggle Activity strata between Recency (age) and Churn Heat");
    }

    /* Unified Color Lens selector */
    float lens_w = 132.0f * us;
    flow_item(lens_w);
    ImGui::SetNextItemWidth(lens_w);
    if (ImGui::BeginCombo("##lens", viewer_lens_name(st.color_lens))) {
        for (int li = 0; li <= 5; li++) {
            ColorLens cl = (ColorLens)li;
            if (ImGui::Selectable(viewer_lens_name(cl), st.color_lens == cl)) st.color_lens = cl;
        }
        if (st.git_history.ready && st.git_history.is_git_repo) {
            ImGui::Separator();
            ImGui::TextDisabled("Heat/Age window:");
            static const float taus[4] = { 7.0f, 30.0f, 90.0f, 365.0f };
            static const char *tnames[4] = { "7d", "30d", "90d", "1y" };
            for (int ti = 0; ti < 4; ti++) {
                if (ti > 0) ImGui::SameLine();
                bool sel = std::abs(st.git_history.tau_days - taus[ti]) < 0.5f;
                if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.50f, 0.80f, 1.0f));
                if (ImGui::SmallButton(tnames[ti])) {
                    st.git_history.tau_days = taus[ti];
                    viewer_recompute_history_metrics(st);
                    if (st.view_mode == ViewMode::Buoyancy) viewer_build_layout(st);
                }
                if (sel) ImGui::PopStyleColor();
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Color overlay lens (Role, Diff, Activity Heat, Age, Blame Author, Language)");

    /* Composable Filters popup (Dim vs Hide) */
    bool has_flt = st.filters.any_active();
    const char *flt_lbl = has_flt ? "Filters*" : "Filters";
    flow_item(btn_w(flt_lbl));
    if (has_flt) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.48f, 0.72f, 1.0f));
    if (ImGui::SmallButton(flt_lbl)) ImGui::OpenPopup("##filters_popup");
    if (has_flt) ImGui::PopStyleColor();
    if (ImGui::BeginPopup("##filters_popup")) {
        ImGui::Checkbox("Hide non-matching (instead of dim)", &st.filters.hide_filtered);
        ImGui::Separator();
        ImGui::Checkbox("Unused only", &st.filters.unused_only);
        ImGui::Checkbox("MT Hazards only", &st.filters.mt_hazard_only);
        ImGui::Checkbox("Has Notes only", &st.filters.has_notes_only);
        ImGui::Checkbox("Has Doc comment only", &st.filters.has_doc_only);
        if (st.git_history.ready && st.git_history.is_git_repo) {
            ImGui::Separator();
            char flbl[64];
            snprintf(flbl, sizeof(flbl), "Fossils only (>180d, %d)", st.git_history.fossil_count);
            ImGui::Checkbox(flbl, &st.filters.fossils_only);
            bool rec7 = (st.filters.max_age_days > 0.0f && st.filters.max_age_days <= 7.5f);
            if (ImGui::Checkbox("Touched in last 7 days", &rec7)) {
                st.filters.max_age_days = rec7 ? 7.0f : 0.0f;
                if (rec7) st.filters.min_age_days = 0.0f;
            }
            bool old90 = (st.filters.min_age_days >= 89.0f);
            if (ImGui::Checkbox("Untouched > 90 days", &old90)) {
                st.filters.min_age_days = old90 ? 90.0f : 0.0f;
                if (old90) st.filters.max_age_days = 0.0f;
            }
            if (!st.git_history.authors.empty()) {
                const char *cur_a = (st.filters.author_idx == -1) ? "All Authors"
                                  : (st.filters.author_idx == -2) ? "AI Agents"
                                  : st.git_history.authors[st.filters.author_idx].name.c_str();
                ImGui::SetNextItemWidth(160.0f * us);
                if (ImGui::BeginCombo("Author", cur_a)) {
                    if (ImGui::Selectable("All Authors", st.filters.author_idx == -1)) st.filters.author_idx = -1;
                    if (ImGui::Selectable("AI Agents", st.filters.author_idx == -2)) st.filters.author_idx = -2;
                    for (size_t ai = 0; ai < st.git_history.authors.size(); ai++) {
                        char albl[128];
                        snprintf(albl, sizeof(albl), "%s (%d)%s",
                                 st.git_history.authors[ai].name.c_str(),
                                 st.git_history.authors[ai].total_commits,
                                 st.git_history.authors[ai].is_agent ? " [AI]" : "");
                        if (ImGui::Selectable(albl, st.filters.author_idx == (int)ai)) st.filters.author_idx = (int)ai;
                    }
                    ImGui::EndCombo();
                }
            }
        }
        ImGui::Separator();
        if (ImGui::SmallButton("Clear All Filters")) {
            st.filters.clear();
            st.filter_changed_only = false;
            st.active_lang = 0;
        }
        ImGui::EndPopup();
    }
    flow_item(chk_w("Unused"));
    ImGui::Checkbox("Unused", &st.hide_unused);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Hide unused static functions and unused structs");
    flow_item(chk_w("Static"));
    ImGui::Checkbox("Static", &st.hide_static);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Hide static helper functions");
    flow_item(chk_w("Edges"));
    ImGui::Checkbox("Edges", &st.show_all_edges);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show all node-level edges (E)");
    flow_item(chk_w("Hover Edges"));
    ImGui::Checkbox("Hover Edges", &st.show_hover_edges);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Highlight connections when hovering cards/clusters (uncheck for big codebases)");

    /* Diff Scope selector + Changed toggle */
    if (st.git_history.is_git_repo || st.changed_file_count > 0 || st.changed_node_count > 0) {
        float diff_w = 108.0f * us;
        flow_item(diff_w);
        static const char *scope_names[4] = { "Diff: HEAD", "Diff: Last", "Diff: Branch", "Diff: Custom" };
        ImGui::SetNextItemWidth(diff_w);
        if (ImGui::BeginCombo("##diff_scope", scope_names[(int)st.diff_scope])) {
            static const char *scope_full[3] = { "Working Tree (HEAD)", "Last Commit (HEAD~1..HEAD)", "Branch vs main/master" };
            for (int si = 0; si < 3; si++) {
                if (ImGui::Selectable(scope_full[si], (int)st.diff_scope == si)) {
                    st.diff_scope = (DiffScope)si;
                    viewer_refresh_git_diff(st);
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select git diff comparison scope");
    }
    if (st.changed_file_count > 0 || st.changed_node_count > 0) {
        char ch_lbl[48];
        snprintf(ch_lbl, sizeof(ch_lbl), "Changed (%d)", st.changed_node_count > 0 ? st.changed_node_count : st.changed_file_count);
        flow_item(chk_w(ch_lbl));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.90f, 0.58f, 1.0f));
        ImGui::Checkbox(ch_lbl, &st.filter_changed_only);
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\nHighlight changed symbols & 1-hop blast radius", st.git_diff_summary.c_str());
    }

    int distinct_langs = 0;
    for (int l = 1; l < LANG_KIND_COUNT; l++) if (st.lang_counts[l] > 0) distinct_langs++;
    if (distinct_langs >= 2) {
        float lang_w = 94.0f * us;
        flow_item(lang_w);
        const char *cur_l = (st.active_lang == 0) ? "All Langs" : viewer_lang_name((LangKind)st.active_lang);
        ImGui::SetNextItemWidth(lang_w);
        if (ImGui::BeginCombo("##lang_filter", cur_l)) {
            if (ImGui::Selectable("All Langs", st.active_lang == 0)) st.active_lang = 0;
            for (int l = 1; l < LANG_KIND_COUNT; l++) {
                if (st.lang_counts[l] == 0) continue;
                char llbl[48];
                snprintf(llbl, sizeof(llbl), "%s (%d)", viewer_lang_name((LangKind)l), st.lang_counts[l]);
                if (ImGui::Selectable(llbl, st.active_lang == l)) st.active_lang = l;
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Filter view by programming language");
    }

    mark_sep();
    if (st.git_history.ready && st.git_history.is_git_repo && !st.git_history.commits.empty()) {
        flow_item(btn_w("Timeline"));
        bool tl_open = st.timeline.open;
        if (tl_open) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.50f, 0.78f, 1.0f));
        if (ImGui::SmallButton("Timeline")) st.timeline.open = !st.timeline.open;
        if (tl_open) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Toggle commit history timeline scrubber (T)");
    }
    flow_item(chk_w("SDF"));
    ImGui::Checkbox("SDF", &st.use_sdf_rects);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Alternative GPU instanced SDF rounded-rectangle renderer");
    {
        char fs_lbl[16];
        snprintf(fs_lbl, sizeof(fs_lbl), "%d%%", (int)(st.ui_font_scale * 100.0f + 0.5f));
        flow_item(btn_w("A-") + 2.0f * us + btn_w(fs_lbl) + 2.0f * us + btn_w("A+"));
        if (ImGui::SmallButton("A-")) st.ui_font_scale = std::max(0.75f, std::floor((st.ui_font_scale - 0.10f) * 20.0f + 0.5f) / 20.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Decrease UI & canvas text size (Ctrl+-)");
        ImGui::SameLine(0.0f, 2.0f * us);
        if (ImGui::SmallButton(fs_lbl)) st.ui_font_scale = 1.0f;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Reset UI & canvas text size to 100%% (Ctrl+0)");
        ImGui::SameLine(0.0f, 2.0f * us);
        if (ImGui::SmallButton("A+")) st.ui_font_scale = std::min(2.00f, std::floor((st.ui_font_scale + 0.10f) * 20.0f + 0.5f) / 20.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Increase UI & canvas text size (Ctrl+=)");
    }
    mark_sep();
    flow_item(btn_w("Save Pins"));
    if (ImGui::SmallButton("Save Pins")) {
        bool ok = viewer_save_pins(st, viewer_pins_path(st));
        st.status_msg = ok ? "Saved pins.mcpin" : "Failed to save pins.mcpin";
        st.status_time = ImGui::GetTime();
    }
    {
        char upd_lbl[48];
        bool has_offer = viewer_updater_has_offer();
        if (has_offer) {
            snprintf(upd_lbl, sizeof(upd_lbl), "Update %s", viewer_updater_offer_tag());
        } else {
            snprintf(upd_lbl, sizeof(upd_lbl), "Update");
        }
        flow_item(btn_w(upd_lbl));
        if (has_offer) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.52f, 0.34f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.62f, 0.42f, 1.0f));
        }
        if (ImGui::SmallButton(upd_lbl)) {
            viewer_updater_check(true);
        }
        if (has_offer) ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("ManagerC %s — Check for updates", viewer_app_version());
        }
    }

    /* Row 3 (optional): Codepath controls + Path breadcrumbs + Pins (auto-wrapping) */
    if (has_bar3) {
        reset_row();
        if (has_codepath_bar) {
            float root_w = std::min(180.0f * us, std::max(110.0f * us, avail_w * 0.25f));
            flow_item(ImGui::CalcTextSize("Root:").x + style.ItemSpacing.x + root_w);
            ImGui::TextDisabled("Root:");
            ImGui::SameLine();
            const char *root_lbl = (st.codepath_root_fn < st.idx.function_count)
                                 ? st.idx.funcs[st.codepath_root_fn].name : "(none)";
            ImGui::SetNextItemWidth(root_w);
            if (ImGui::BeginCombo("##cp_root", root_lbl)) {
                for (uint32_t fi = 0; fi < st.idx.function_count; fi++) {
                    const char *fn = st.idx.funcs[fi].name;
                    const char *dot = strrchr(fn, '.');
                    bool is_ep = (!strcmp(fn, "main") || !strcmp(fn, "_start") ||
                                  !strcmp(fn, "entry") || !strcmp(fn, "efi_main") ||
                                  (dot && !strcmp(dot + 1, "main") && st.idx.funcs[fi].is_public));
                    if (!is_ep && fi != st.codepath_root_fn) continue;
                    char flbl[700];
                    const char *fp = (st.idx.funcs[fi].file_idx < st.idx.file_count)
                                   ? st.idx.files[st.idx.funcs[fi].file_idx].path : "";
                    snprintf(flbl, sizeof(flbl), "%s (%s)", st.idx.funcs[fi].name, viewer_basename_cstr(fp));
                    ImGui::PushID((int)fi);
                    if (ImGui::Selectable(flbl, st.codepath_root_fn == fi)) {
                        st.codepath_root_fn = fi;
                        viewer_build_layout(st);
                        viewer_fit_view(st, canvas_w, canvas_h);
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            flow_item(ImGui::CalcTextSize("Depth:").x + btn_w("-") + 22.0f + btn_w("+") + style.ItemSpacing.x * 3.0f);
            ImGui::TextDisabled("Depth:");
            ImGui::SameLine();
            if (ImGui::SmallButton("-##cpd") && st.codepath_max_depth > 1) {
                st.codepath_max_depth--;
                viewer_build_layout(st);
                viewer_fit_view(st, canvas_w, canvas_h);
            }
            ImGui::SameLine();
            ImGui::Text("%d", st.codepath_max_depth);
            ImGui::SameLine();
            if (ImGui::SmallButton("+##cpd") && st.codepath_max_depth < 8) {
                st.codepath_max_depth++;
                viewer_build_layout(st);
                viewer_fit_view(st, canvas_w, canvas_h);
            }
            flow_item(chk_w("Show static"));
            if (ImGui::Checkbox("Show static##cp", &st.codepath_show_static)) {
                viewer_build_layout(st);
                viewer_fit_view(st, canvas_w, canvas_h);
            }
            flow_item(ImGui::CalcTextSize("(double-click any node to re-root)").x + 4.0f);
            ImGui::TextDisabled("(double-click any node to re-root)");
            if (!st.breadcrumbs.empty() || !st.pinned_nodes.empty()) mark_sep();
        }
        if (!st.breadcrumbs.empty()) {
            flow_item(ImGui::CalcTextSize("Path:").x + style.ItemSpacing.x + btn_w("Clear"));
            ImGui::TextDisabled("Path:");
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear##path")) st.breadcrumbs.clear();
            for (size_t i = 0; i < st.breadcrumbs.size(); i++) {
                int ni = st.breadcrumbs[i];
                const char *nm = viewer_node_name(st, ni);
                float w = btn_w(nm) + (i > 0 ? (ImGui::CalcTextSize(">").x + style.ItemSpacing.x) : 0.0f);
                flow_item(w);
                if (i > 0) { ImGui::TextDisabled(">"); ImGui::SameLine(); }
                ImGui::PushID((int)i + 1000);
                if (ImGui::SmallButton(nm)) viewer_select_node(st, ni, true);
                ImGui::PopID();
            }
        }
        if (!st.pinned_nodes.empty()) {
            if (!st.breadcrumbs.empty()) mark_sep();
            flow_item(ImGui::CalcTextSize("Pins:").x + 4.0f);
            ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.35f, 1.0f), "Pins:");
            for (size_t i = 0; i < st.pinned_nodes.size(); i++) {
                int ni = st.pinned_nodes[i];
                const char *nm = viewer_node_name(st, ni);
                flow_item(btn_w(nm));
                ImGui::PushID((int)i + 2000);
                if (ImGui::SmallButton(nm)) viewer_select_node(st, ni, true);
                ImGui::PopID();
            }
        }
    }

    ImGui::Separator();
}

static void draw_flow_links(ViewerState &st, int node_idx) {
    if (node_idx < 0 || node_idx >= (int)st.node_adj_edges.size()) return;
    const auto &adj = st.node_adj_edges[node_idx];
    std::vector<int> inbound, outbound;
    for (int ei : adj) {
        const AggEdge &ae = st.agg_edges[ei];
        if (ae.to_node == node_idx) inbound.push_back(ei);
        else if (ae.from_node == node_idx) outbound.push_back(ei);
    }

    float us = viewer_ui_scale(st);
    float link_row_h = ImGui::GetTextLineHeightWithSpacing() + 4.0f * us;
    if (!inbound.empty()) {
        ImGui::TextDisabled(st.nodes[node_idx].is_struct ? "Accessed By (%zu):" : "Callers (%zu):", inbound.size());
        ImGui::BeginChild("##in_links", ImVec2(0, std::min(110.0f * us, link_row_h * (float)inbound.size() + 10.0f * us)), true);
        for (int ei : inbound) {
            const AggEdge &ae = st.agg_edges[ei];
            ImGui::PushID(ei + 10000);
            if (ImGui::SmallButton(viewer_node_name(st, ae.from_node))) viewer_select_node(st, ae.from_node, true);
            ImGui::SameLine();
            ImGui::TextColored(edge_kind_color_v4(ae.kind), "%s", ae.label);
            ImGui::PopID();
        }
        ImGui::EndChild();
    }

    if (!outbound.empty()) {
        ImGui::TextDisabled("Calls / Touches (%zu):", outbound.size());
        ImGui::BeginChild("##out_links", ImVec2(0, std::min(110.0f * us, link_row_h * (float)outbound.size() + 10.0f * us)), true);
        for (int ei : outbound) {
            const AggEdge &ae = st.agg_edges[ei];
            ImGui::PushID(ei + 20000);
            if (ImGui::SmallButton(viewer_node_name(st, ae.to_node))) viewer_select_node(st, ae.to_node, true);
            ImGui::SameLine();
            ImGui::TextColored(edge_kind_color_v4(ae.kind), "%s", ae.label);
            ImGui::PopID();
        }
        ImGui::EndChild();
    }
}

static void draw_real_source_box(ViewerState &st, uint32_t file_idx, uint32_t fn_idx,
                                 uint32_t start_ln, uint32_t end_ln, float height, bool allow_line_select) {
    if (file_idx >= st.idx.file_count) return;
    const char *lbl = st.idx.files[file_idx].sid;
    if (strncmp(lbl, "file:", 5) == 0 && lbl[5]) lbl += 5;
    else {
        lbl = viewer_basename_cstr(st.idx.files[file_idx].path);
    }
    if (allow_line_select)
        ImGui::TextDisabled("Source (%s:%u-%u)  [click / Shift+click lines]:", lbl, start_ln, end_ln);
    else
        ImGui::TextDisabled("Source (%s:%u-%u):", lbl, start_ln, end_ln);

    bool has_sel = allow_line_select && (st.sel_src_file == file_idx && st.sel_src_fn == fn_idx && st.sel_line_a > 0);
    uint32_t sel_lo = has_sel ? std::min(st.sel_line_a, st.sel_line_b ? st.sel_line_b : st.sel_line_a) : 0;
    uint32_t sel_hi = has_sel ? std::max(st.sel_line_a, st.sel_line_b ? st.sel_line_b : st.sel_line_a) : 0;

    /* Cache extracted source lines so we don't fopen() + read disk on every frame */
    static std::string s_cache_path;
    static uint32_t s_cache_s = 0, s_cache_e = 0;
    static bool s_cache_ok = false;
    static std::vector<std::pair<uint32_t, std::string>> s_cache_lines;
    const char *fpath = st.idx.files[file_idx].path;
    if (s_cache_path != fpath || s_cache_s != start_ln || s_cache_e != end_ln) {
        s_cache_path = fpath;
        s_cache_s = start_ln;
        s_cache_e = end_ln;
        s_cache_lines.clear();
        McMappedLines ml;
        s_cache_ok = (mc_mmap_open_lines(fpath, &ml) != 0);
        if (s_cache_ok) {
            uint32_t lo = std::max(1u, start_ln);
            uint32_t hi = std::min(end_ln, ml.nlines);
            if (lo <= hi) {
                s_cache_lines.reserve(hi - lo + 1);
                for (uint32_t ln = lo; ln <= hi; ln++) {
                    McLineView lv = ml.lines[ln - 1];
                    s_cache_lines.emplace_back(ln, std::string(lv.ptr, lv.len));
                }
            }
            mc_mmap_close_lines(&ml);
        }
    }

    const FileLineDiff *fld = (file_idx < st.file_line_diffs.size()) ? &st.file_line_diffs[file_idx] : nullptr;
    auto is_line_added = [&](uint32_t ln) -> bool {
        if (!fld || fld->added_lines.empty()) return false;
        return std::binary_search(fld->added_lines.begin(), fld->added_lines.end(), ln);
    };
    auto has_del_at = [&](uint32_t ln) -> bool {
        if (!fld || fld->del_at_lines.empty()) return false;
        for (uint32_t dl : fld->del_at_lines) if (dl == ln) return true;
        return false;
    };

    const FileBlameCache *bc = (st.show_blame_gutter && st.git_history.ready && st.git_history.is_git_repo)
                             ? viewer_get_file_blame(st, file_idx) : nullptr;
    float us = viewer_ui_scale(st);
    float box_h = std::min(height * us, std::max(100.0f * us, ImGui::GetContentRegionAvail().y * 0.55f));
    ImGui::BeginChild("##real_src", ImVec2(0, box_h), true, ImGuiWindowFlags_HorizontalScrollbar);
    if (st.code_font) ImGui::PushFont(st.code_font);
    if (s_cache_ok) {
        ImDrawList *sdl = ImGui::GetWindowDrawList();
        for (const auto &kv : s_cache_lines) {
            uint32_t ln = kv.first;
            const std::string &ltxt = kv.second;
            bool l_add = is_line_added(ln);
            bool l_del = has_del_at(ln);
            char diff_ch = l_add ? '+' : (l_del ? '~' : ' ');
            const BlameLineInfo *bi = (bc && ln > 0 && ln <= bc->lines.size() && !bc->lines[ln - 1].short_hash.empty())
                                    ? &bc->lines[ln - 1] : nullptr;
            ImVec2 row_pos = ImGui::GetCursorScreenPos();
            float row_h = ImGui::GetTextLineHeightWithSpacing();
            if (bi) {
                ImU32 bcol = viewer_author_border_col(bi->author_idx, st.git_history, 215);
                sdl->AddRectFilled(ImVec2(row_pos.x, row_pos.y + 1.0f), ImVec2(row_pos.x + 3.5f, row_pos.y + row_h - 1.0f), bcol);
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 6.0f);
            }
            if (l_add)      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.96f, 0.68f, 1.0f));
            else if (l_del) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.96f, 0.72f, 0.45f, 1.0f));
            if (allow_line_select) {
                char row_txt[1088];
                snprintf(row_txt, sizeof(row_txt), "%4u %c| %s", ln, diff_ch, ltxt.c_str());
                bool in_sel = (has_sel && ln >= sel_lo && ln <= sel_hi);
                ImGui::PushID((int)ln);
                if (ImGui::Selectable(row_txt, in_sel, ImGuiSelectableFlags_SpanAllColumns)) {
                    if (ImGui::GetIO().KeyShift && has_sel) {
                        st.sel_line_b = ln;
                    } else if (has_sel && sel_lo == ln && sel_hi == ln) {
                        st.sel_line_a = st.sel_line_b = 0;
                    } else {
                        st.sel_src_file = file_idx;
                        st.sel_src_fn = fn_idx;
                        st.sel_line_a = st.sel_line_b = ln;
                    }
                }
                ImGui::PopID();
            } else {
                ImGui::Text("%4u %c| %s", ln, diff_ch, ltxt.c_str());
            }
            if (bi && ImGui::IsItemHovered()) {
                const char *anm = (bi->author_idx >= 0 && bi->author_idx < (int)st.git_history.authors.size())
                                ? st.git_history.authors[bi->author_idx].name.c_str() : "?";
                float age_d = (bi->timestamp > 0 && st.git_history.now_ts > 0)
                            ? (float)std::max(0.0, (double)(st.git_history.now_ts - bi->timestamp) / 86400.0) : 9999.0f;
                char age_s[32]; viewer_format_age(age_d, age_s, sizeof(age_s));
                ImGui::BeginTooltip();
                ImGui::TextColored(ImVec4(0.96f, 0.84f, 0.48f, 1.0f), "%s  %s  (%s)", bi->short_hash.c_str(), anm, age_s);
                if (!bi->summary.empty()) ImGui::TextUnformatted(bi->summary.c_str());
                ImGui::EndTooltip();
            }
            if (l_add || l_del) ImGui::PopStyleColor();
        }
    } else {
        ImGui::TextDisabled("Cannot open %s", fpath);
    }
    if (st.code_font) ImGui::PopFont();
    ImGui::EndChild();
}

void viewer_draw_inspector(ViewerState &st) {
    MC_PROF_SCOPE("panel_inspector");
    ImGui::Text("Inspector");
    if (st.selected_node >= 0 && st.selected_node < (int)st.nodes.size()) {
        ImGui::SameLine();
        if (ImGui::SmallButton(viewer_is_pinned(st, st.selected_node) ? "Unpin" : "Pin"))
            viewer_toggle_pin(st, st.selected_node);
        if (!st.nodes[st.selected_node].is_struct) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Trace Codepath")) {
                viewer_nav_record_before_move(st);
                st.codepath_root_fn = st.nodes[st.selected_node].row_idx;
                st.view_mode = ViewMode::Codepath;
                viewer_build_layout(st);
                viewer_fit_view(st, st.last_canvas_w, st.last_canvas_h);
                viewer_nav_record_after_move(st);
            }
        }
    }
    ImGui::Separator();

    if (st.selected_node >= 0 && st.selected_node < (int)st.nodes.size()) {
        const GraphNode &n = st.nodes[st.selected_node];
        if (n.is_struct) {
            const StructRow &sr = st.idx.structs[n.row_idx];
            char bstr[32];
            viewer_format_bytes(sr.size_bytes, bstr, sizeof(bstr));
            ImGui::TextColored(ImVec4(0.55f, 0.8f, 1.0f, 1.0f), "struct %s", sr.name);
            ImGui::TextDisabled("%s:%u  |  %s (align %u)", sr.file_sid, sr.line, bstr, sr.align_bytes);
            const std::string &sdoc = viewer_node_doc_comment(st, st.selected_node);
            if (!sdoc.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.68f, 0.86f, 0.78f, 1.0f));
                ImGui::TextWrapped("%s", sdoc.c_str());
                ImGui::PopStyleColor();
                const auto &refs = st.nodes[st.selected_node].doc_refs;
                if (!refs.empty()) {
                    bool any_link = false;
                    for (size_t ri = 0; ri < refs.size(); ri++) {
                        int target_ni = viewer_find_symbol_node(st, refs[ri].c_str());
                        if (target_ni < 0) continue;
                        if (any_link) ImGui::SameLine();
                        else { ImGui::TextDisabled("See:"); ImGui::SameLine(); }
                        any_link = true;
                        ImGui::PushID(45000 + (int)ri);
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.24f, 0.34f, 1.0f));
                        if (ImGui::SmallButton(refs[ri].c_str())) viewer_select_node(st, target_ni, true);
                        if (ImGui::IsItemHovered()) {
                            const GraphNode &tn = st.nodes[target_ni];
                            ImGui::BeginTooltip();
                            if (tn.is_struct) {
                                const StructRow &tsr = st.idx.structs[tn.row_idx];
                                char bstr[32]; viewer_format_bytes(tsr.size_bytes, bstr, sizeof(bstr));
                                ImGui::TextColored(ImVec4(0.55f, 0.82f, 1.0f, 1.0f), "struct %s", tsr.name);
                                ImGui::TextDisabled("%s | %u fields | %s", bstr, tsr.field_count, viewer_node_file_base(st, target_ni));
                            } else {
                                const FuncRow &tfr = st.idx.funcs[tn.row_idx];
                                ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.45f, 1.0f), "%s", tfr.name);
                                ImGui::TextDisabled("%s | %d LOC | %d callsites", viewer_node_file_base(st, target_ni), tn.loc, tn.callsite_count);
                            }
                            const std::string &tdoc = viewer_node_doc_comment(st, target_ni);
                            if (!tdoc.empty()) {
                                ImGui::Separator();
                                ImGui::PushTextWrapPos(360.0f * viewer_ui_scale(st));
                                ImGui::TextColored(ImVec4(0.68f, 0.86f, 0.78f, 1.0f), "%s", tdoc.c_str());
                                ImGui::PopTextWrapPos();
                            }
                            ImGui::EndTooltip();
                        }
                        ImGui::PopStyleColor();
                        ImGui::PopID();
                    }
                }
            }
            if (n.mt_hazard && !n.mt_threads.empty()) {
                std::string th_list;
                for (size_t ti = 0; ti < n.mt_threads.size(); ti++) {
                    if (ti > 0) th_list += ", ";
                    th_list += n.mt_threads[ti];
                }
                ImGui::TextColored(ImVec4(0.98f, 0.58f, 0.36f, 1.0f),
                                   "[MT] Unlocked mutation across threads: %s", th_list.c_str());
            }
            draw_flow_links(st, st.selected_node);
            ImGui::Spacing();

            float us = viewer_ui_scale(st);
            if (ImGui::BeginTable("fields", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 210.0f * us))) {
                ImGui::TableSetupColumn("Field");
                ImGui::TableSetupColumn("Type");
                ImGui::TableSetupColumn("Off/Sz", ImGuiTableColumnFlags_WidthFixed, 78.0f * us);
                ImGui::TableHeadersRow();
                bool valid_layout = (!sr.is_opaque && sr.size_bytes > 0 && sr.field_count > 0);
                for (uint32_t k = 0; valid_layout && k < sr.field_count; k++) {
                    uint32_t fi = sr.field_start + k;
                    if (fi >= st.idx.field_count) break;
                    if (st.idx.fields[fi].offset == INDEX_INVALID_IDX || st.idx.fields[fi].offset > sr.size_bytes)
                        valid_layout = false;
                }
                uint32_t cursor = 0;
                for (uint32_t k = 0; k < sr.field_count; k++) {
                    uint32_t fi = sr.field_start + k;
                    if (fi >= st.idx.field_count) break;
                    const FieldRow &fr = st.idx.fields[fi];
                    bool is_const_f = (fr.size_bytes == 0 && strstr(fr.type_spelling, "[const]") != nullptr);
                    bool is_stat_f  = (fr.size_bytes == 0 && strstr(fr.type_spelling, "[static]") != nullptr);
                    if (valid_layout && !is_const_f && !is_stat_f && fr.offset > cursor) {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.35f, 1.0f), "[padding]");
                        ImGui::TableSetColumnIndex(1); ImGui::TextDisabled("-");
                        ImGui::TableSetColumnIndex(2); ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.35f, 1.0f), "+%u/%uB", cursor, fr.offset - cursor);
                    }
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    bool sel = (st.note_field_idx == fi);
                    if (is_const_f || is_stat_f) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.76f, 0.74f, 0.62f, 0.90f));
                    if (ImGui::Selectable(fr.name, sel, ImGuiSelectableFlags_SpanAllColumns))
                        st.note_field_idx = sel ? INDEX_INVALID_IDX : fi;
                    if (is_const_f || is_stat_f) ImGui::PopStyleColor();
                    ImGui::TableSetColumnIndex(1);
                    if (is_const_f || is_stat_f) ImGui::TextDisabled("%s", fr.type_spelling);
                    else ImGui::TextUnformatted(fr.type_spelling);
                    ImGui::TableSetColumnIndex(2);
                    if (is_const_f) {
                        ImGui::TextColored(ImVec4(0.86f, 0.74f, 0.42f, 0.90f), "CONST");
                    } else if (is_stat_f) {
                        ImGui::TextColored(ImVec4(0.62f, 0.76f, 0.92f, 0.90f), "STATIC");
                    } else if (valid_layout) {
                        if (fr.is_bitfield) ImGui::Text("+%u/:%ub", fr.offset, fr.bitfield_width);
                        else ImGui::Text("+%u/%uB", fr.offset, fr.size_bytes);
                        uint32_t sz = fr.is_bitfield ? ((fr.bitfield_width + 7u) / 8u) : fr.size_bytes;
                        if (fr.is_bitfield && sz == 0 && fr.bitfield_width > 0) sz = 1u;
                        uint32_t fend = std::min(sr.size_bytes, fr.offset + sz);
                        if (fend > cursor) cursor = fend;
                    } else {
                        ImGui::Text("+?/%uB", fr.size_bytes);
                    }
                }
                if (valid_layout && sr.size_bytes > cursor) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.35f, 1.0f), "[tail pad]");
                    ImGui::TableSetColumnIndex(1); ImGui::TextDisabled("-");
                    ImGui::TableSetColumnIndex(2); ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.35f, 1.0f), "+%u/%uB", cursor, sr.size_bytes - cursor);
                }
                ImGui::EndTable();
            }

            ImGui::Spacing();
            ImGui::TextDisabled("Annotate %s (or right-click any node/edge):",
                                st.note_field_idx != INDEX_INVALID_IDX ? st.idx.fields[st.note_field_idx].sid : sr.name);
            if (ImGui::Button("Explain"))
                viewer_add_note(st, st.selected_node, -1, st.note_field_idx, "Explain how this is structured and used.");
            ImGui::SameLine();
            if (ImGui::Button("Why?"))
                viewer_add_note(st, st.selected_node, -1, st.note_field_idx, "Why does this exist / why is it designed this way?");
            ImGui::SameLine();
            if (ImGui::Button("Bugs?"))
                viewer_add_note(st, st.selected_node, -1, st.note_field_idx, "Check for bugs, memory/resource leaks, UB, or missed edge cases here.");
            ImGui::SameLine();
            if (ImGui::Button("Refactor"))
                viewer_add_note(st, st.selected_node, -1, st.note_field_idx, "Can this be simplified, decomposed, or refactored more cleanly?");
            if (n.is_unused) {
                if (ImGui::Button("Why unused?"))
                    viewer_add_note(st, st.selected_node, -1, st.note_field_idx, "Why is this unused, and is it safe to delete or is it dead/missing wiring?");
                ImGui::SameLine();
            }
            if (n.mt_hazard) {
                if (ImGui::Button("Audit race"))
                    viewer_add_note(st, st.selected_node, -1, st.note_field_idx, "Audit this struct for multithreading data races or missing lock protection.");
                ImGui::SameLine();
            }
            if ((size_t)st.selected_node < st.node_changed.size() && st.node_changed[st.selected_node]) {
                if (ImGui::Button("Review diff"))
                    viewer_add_note(st, st.selected_node, -1, st.note_field_idx, "Review the recent changes here for bugs or unintended side effects.");
                ImGui::SameLine();
            }
            if (ImGui::Button("Custom Note..."))
                viewer_open_note_popup(st, st.selected_node, -1, st.note_field_idx);
            if (node_has_any_notes(st, st.selected_node)) {
                ImGui::SameLine();
                if (ImGui::Button("Clear Notes"))
                    viewer_clear_node_notes(st, st.selected_node);
            }
        } else {
            const FuncRow &fr = st.idx.funcs[n.row_idx];
            const char *role_tag = (n.role == NodeRole::EntryPoint) ? "ENTRY"
                                 : (n.role == NodeRole::PublicFunc) ? "PUBLIC" : "static";
            ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.45f, 1.0f), "[%s] %s", role_tag, fr.name);
            ImGui::TextDisabled("%d LOC  |  %d callsites%s", n.loc, n.callsite_count, n.is_unused ? " (UNUSED)" : "");
            const std::string &fdoc = viewer_node_doc_comment(st, st.selected_node);
            if (!fdoc.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.68f, 0.86f, 0.78f, 1.0f));
                ImGui::TextWrapped("%s", fdoc.c_str());
                ImGui::PopStyleColor();
                const auto &refs = st.nodes[st.selected_node].doc_refs;
                if (!refs.empty()) {
                    bool any_link = false;
                    for (size_t ri = 0; ri < refs.size(); ri++) {
                        int target_ni = viewer_find_symbol_node(st, refs[ri].c_str());
                        if (target_ni < 0) continue;
                        if (any_link) ImGui::SameLine();
                        else { ImGui::TextDisabled("See:"); ImGui::SameLine(); }
                        any_link = true;
                        ImGui::PushID(46000 + (int)ri);
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.24f, 0.34f, 1.0f));
                        if (ImGui::SmallButton(refs[ri].c_str())) viewer_select_node(st, target_ni, true);
                        if (ImGui::IsItemHovered()) {
                            const GraphNode &tn = st.nodes[target_ni];
                            ImGui::BeginTooltip();
                            if (tn.is_struct) {
                                const StructRow &tsr = st.idx.structs[tn.row_idx];
                                char bstr[32]; viewer_format_bytes(tsr.size_bytes, bstr, sizeof(bstr));
                                ImGui::TextColored(ImVec4(0.55f, 0.82f, 1.0f, 1.0f), "struct %s", tsr.name);
                                ImGui::TextDisabled("%s | %u fields | %s", bstr, tsr.field_count, viewer_node_file_base(st, target_ni));
                            } else {
                                const FuncRow &tfr = st.idx.funcs[tn.row_idx];
                                ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.45f, 1.0f), "%s", tfr.name);
                                ImGui::TextDisabled("%s | %d LOC | %d callsites", viewer_node_file_base(st, target_ni), tn.loc, tn.callsite_count);
                            }
                            const std::string &tdoc = viewer_node_doc_comment(st, target_ni);
                            if (!tdoc.empty()) {
                                ImGui::Separator();
                                ImGui::PushTextWrapPos(360.0f * viewer_ui_scale(st));
                                ImGui::TextColored(ImVec4(0.68f, 0.86f, 0.78f, 1.0f), "%s", tdoc.c_str());
                                ImGui::PopTextWrapPos();
                            }
                            ImGui::EndTooltip();
                        }
                        ImGui::PopStyleColor();
                        ImGui::PopID();
                    }
                }
            }
            draw_flow_links(st, st.selected_node);
            ImGui::Spacing();

            draw_real_source_box(st, fr.file_idx, n.row_idx, fr.line, fr.end_line, 250.0f, true);

            bool has_line_sel = (st.sel_src_file == fr.file_idx && st.sel_src_fn == n.row_idx && st.sel_line_a > 0);
            uint32_t ls = has_line_sel ? std::min(st.sel_line_a, st.sel_line_b ? st.sel_line_b : st.sel_line_a) : 0;
            uint32_t le = has_line_sel ? std::max(st.sel_line_a, st.sel_line_b ? st.sel_line_b : st.sel_line_a) : 0;

            ImGui::Spacing();
            if (has_line_sel) {
                ImGui::TextColored(ImVec4(0.55f, 0.82f, 1.0f, 1.0f), "Lines %u-%u:", ls, le);
                ImGui::SameLine();
                if (ImGui::SmallButton("Clear range")) { st.sel_line_a = st.sel_line_b = 0; }
            }
            if (ImGui::Button("Explain"))
                viewer_add_note(st, st.selected_node, -1, INDEX_INVALID_IDX,
                                has_line_sel ? "Explain what these lines do and why."
                                             : "Explain what this function does and why.",
                                INDEX_INVALID_IDX, ls, le);
            ImGui::SameLine();
            if (ImGui::Button("Why?"))
                viewer_add_note(st, st.selected_node, -1, INDEX_INVALID_IDX,
                                has_line_sel ? "Why is this written this way?"
                                             : "Why is this function called / implemented this way?",
                                INDEX_INVALID_IDX, ls, le);
            ImGui::SameLine();
            if (ImGui::Button("Bugs?"))
                viewer_add_note(st, st.selected_node, -1, INDEX_INVALID_IDX,
                                "Check for bugs, memory/resource leaks, UB, or missed edge cases here.",
                                INDEX_INVALID_IDX, ls, le);
            ImGui::SameLine();
            if (ImGui::Button("Refactor"))
                viewer_add_note(st, st.selected_node, -1, INDEX_INVALID_IDX,
                                "Can this be simplified, decomposed, or refactored more cleanly?",
                                INDEX_INVALID_IDX, ls, le);
            if (n.is_unused) {
                if (ImGui::Button("Why unused?"))
                    viewer_add_note(st, st.selected_node, -1, INDEX_INVALID_IDX,
                                    "Why is this unused, and is it safe to delete or is it dead/missing wiring?",
                                    INDEX_INVALID_IDX, ls, le);
                ImGui::SameLine();
            }
            if ((size_t)st.selected_node < st.node_changed.size() && st.node_changed[st.selected_node]) {
                if (ImGui::Button("Review diff"))
                    viewer_add_note(st, st.selected_node, -1, INDEX_INVALID_IDX,
                                    "Review the recent changes here for bugs or unintended side effects.",
                                    INDEX_INVALID_IDX, ls, le);
                ImGui::SameLine();
            }
            if (ImGui::Button("Custom Note..."))
                viewer_open_note_popup(st, st.selected_node, -1, INDEX_INVALID_IDX, INDEX_INVALID_IDX, ls, le);
            if (node_has_any_notes(st, st.selected_node)) {
                ImGui::SameLine();
                if (ImGui::Button("Clear Notes"))
                    viewer_clear_node_notes(st, st.selected_node);
            }
        }
    } else if (st.selected_edge >= 0 && (uint32_t)st.selected_edge < st.idx.edge_count) {
        const EdgeRow &ed = st.idx.edges[st.selected_edge];
        const char *from_fn = (ed.from_fn < st.idx.function_count) ? st.idx.funcs[ed.from_fn].name : "?";
        ImGui::TextColored(edge_kind_color_v4(ed.kind), "Edge: %s", edge_kind_name(ed.kind));
        ImGui::SameLine();
        ImGui::Text("%s -> %s", from_fn, ed.target_name);
        if (ed.from_fn < st.idx.function_count) {
            const FuncRow &ff = st.idx.funcs[ed.from_fn];
            ImGui::TextDisabled("%s:%u", ff.file_sid, ed.line);
            if (ed.line > 0) {
                uint32_t s_ln = (ed.line > 4) ? (ed.line - 4) : 1;
                draw_real_source_box(st, ff.file_idx, ed.from_fn, s_ln, ed.line + 4, 175.0f, false);
            }
        }
        ImGui::Spacing();
        if (ImGui::Button("Explain"))
            viewer_add_note(st, -1, st.selected_edge, INDEX_INVALID_IDX, "Explain this interaction and why it happens here.");
        ImGui::SameLine();
        if (ImGui::Button("Why?"))
            viewer_add_note(st, -1, st.selected_edge, INDEX_INVALID_IDX, "Why does this call/access happen here?");
        ImGui::SameLine();
        if (ImGui::Button("Custom Note..."))
            viewer_open_note_popup(st, -1, st.selected_edge);
        bool has_en = false;
        for (const auto &an : st.annotations) if (an.edge_idx == st.selected_edge) { has_en = true; break; }
        if (has_en) {
            ImGui::SameLine();
            if (ImGui::Button("Clear Notes")) {
                st.annotations.erase(
                    std::remove_if(st.annotations.begin(), st.annotations.end(),
                                   [&](const Annotation &an) { return an.edge_idx == st.selected_edge; }),
                    st.annotations.end());
                viewer_rebuild_prompt(st);
            }
        }
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Codebase Overview  (Right-click any node/edge to annotate)");
        ImGui::PopStyleColor();
        ImGui::TextWrapped("%u files  |  %u structs  |  %u funcs (%d unused)",
                           st.idx.file_count, st.idx.struct_count, st.idx.function_count, st.cached_unused_count);
        if (st.git_history.ready && st.git_history.is_git_repo) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("Git: %zu commits | %zu authors | %d fossils | %d thrashing (%.0fms)",
                               st.git_history.commits.size(), st.git_history.authors.size(),
                               st.git_history.fossil_count, st.git_history.thrash_count,
                               st.git_history.last_load_ms);
            ImGui::PopStyleColor();
        }
        if (st.changed_file_count > 0 || !st.watchdog.deleted_files.empty()) {
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.38f, 1.0f), "Agent Watchdog (%s):", st.git_diff_summary.c_str());
            ImGui::Text("  Blast: %d clusters | Crossings: %d | Orphans: %d | Bloat: %dS/%dF",
                        st.watchdog.touched_subsystems, st.watchdog.wall_crossings,
                        st.watchdog.added_unused_count, st.watchdog.bloated_structs, st.watchdog.bloated_funcs);
            if (!st.watchdog.orphan_nodes.empty()) {
                ImGui::TextDisabled("  New unused:");
                for (size_t k = 0; k < std::min<size_t>(st.watchdog.orphan_nodes.size(), 5); k++) {
                    ImGui::SameLine();
                    int ni = st.watchdog.orphan_nodes[k];
                    ImGui::PushID(ni + 71000);
                    if (ImGui::SmallButton(viewer_node_name(st, ni))) viewer_select_node(st, ni, true);
                    ImGui::PopID();
                }
            }
            if (!st.watchdog.bloated_nodes.empty()) {
                ImGui::TextDisabled("  Large deltas:");
                for (size_t k = 0; k < std::min<size_t>(st.watchdog.bloated_nodes.size(), 5); k++) {
                    ImGui::SameLine();
                    int ni = st.watchdog.bloated_nodes[k];
                    ImGui::PushID(ni + 72000);
                    if (ImGui::SmallButton(viewer_node_name(st, ni))) viewer_select_node(st, ni, true);
                    ImGui::PopID();
                }
            }
            if (!st.watchdog.deleted_files.empty()) {
                ImGui::TextColored(ImVec4(0.92f, 0.45f, 0.45f, 1.0f), "  Deleted files (%zu): %s%s",
                                   st.watchdog.deleted_files.size(),
                                   st.watchdog.deleted_files[0].c_str(),
                                   st.watchdog.deleted_files.size() > 1 ? ", ..." : "");
            }
        }
        ImGui::Spacing();

        const auto &ep_nodes = st.cached_entry_points;
        if (!ep_nodes.empty()) {
            ImGui::TextDisabled("Entry Points (%zu):", ep_nodes.size());
            size_t ep_lim = std::min<size_t>(ep_nodes.size(), 10);
            for (size_t k = 0; k < ep_lim; k++) {
                int ni = ep_nodes[k];
                ImGui::PushID(ni + 30000);
                char lbl[128];
                snprintf(lbl, sizeof(lbl), "%s (%s, %dL)", viewer_node_name(st, ni),
                         viewer_node_file_base(st, ni), st.nodes[ni].loc);
                if (ImGui::SmallButton(lbl)) viewer_select_node(st, ni, true);
                ImGui::PopID();
            }
            if (ep_nodes.size() > ep_lim)
                ImGui::TextDisabled("... +%zu more (use Ctrl+K)", ep_nodes.size() - ep_lim);
            ImGui::Spacing();
        }

        const auto &s_nodes = st.cached_top_structs;
        float us = viewer_ui_scale(st);
        if (!s_nodes.empty()) {
            ImGui::TextDisabled("Key Structs (by size):");
            float top_h = std::max(72.0f * us, std::min(220.0f * us, ImGui::GetContentRegionAvail().y - 96.0f * us));
            ImGui::BeginChild("##top_structs", ImVec2(0, top_h), true);
            for (size_t k = 0; k < std::min<size_t>(s_nodes.size(), 12); k++) {
                int ni = s_nodes[k];
                const StructRow &sr = st.idx.structs[st.nodes[ni].row_idx];
                char bstr[32];
                viewer_format_bytes(sr.size_bytes, bstr, sizeof(bstr));
                ImGui::PushID(ni + 40000);
                if (ImGui::SmallButton(sr.name)) viewer_select_node(st, ni, true);
                ImGui::SameLine();
                ImGui::TextDisabled("%s | %u fields", bstr, sr.field_count);
                ImGui::PopID();
            }
            ImGui::EndChild();
        } else if (st.view_mode == ViewMode::Codepath && !st.nodes.empty()) {
            ImGui::TextDisabled("Codepath Functions (click to inspect, double-click on canvas to re-root):");
            ImGui::BeginChild("##cp_fns", ImVec2(0, 220.0f * us), true);
            for (size_t i = 0; i < st.nodes.size(); i++) {
                if (st.nodes[i].is_struct) continue;
                ImGui::PushID((int)i + 45000);
                if (ImGui::SmallButton(viewer_node_name(st, (int)i))) viewer_select_node(st, (int)i, true);
                ImGui::SameLine();
                ImGui::TextDisabled("depth %d | %dL", st.nodes[i].codepath_depth, st.nodes[i].loc);
                ImGui::PopID();
            }
            ImGui::EndChild();
        }
    }
}

void viewer_draw_prompt_tray(ViewerState &st) {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    /* Prominent bottom Pack & Copy action bar + bulk Clear All */
    const ImGuiStyle &style = ImGui::GetStyle();
    float us = viewer_ui_scale(st);
    float avail_w = ImGui::GetContentRegionAvail().x;
    float clear_w = st.annotations.empty() ? 0.0f : (ImGui::CalcTextSize("Clear All").x + style.FramePadding.x * 2.0f + 12.0f * us);
    float pack_w = std::max(120.0f * us, avail_w - (clear_w > 0.0f ? clear_w + style.ItemSpacing.x : 0.0f));
    float btn_h = ImGui::GetFrameHeight() + 6.0f * us;

    char full_lbl[96], pack_lbl[96];
    snprintf(full_lbl, sizeof(full_lbl), "Pack & Copy Prompt (%zu | ~%ld tok)  [Ctrl+C]",
             st.annotations.size(), st.prompt_tokens);
    if (ImGui::CalcTextSize(full_lbl).x + style.FramePadding.x * 2.0f > pack_w)
        snprintf(pack_lbl, sizeof(pack_lbl), "Pack & Copy (%zu | ~%ld tok)", st.annotations.size(), st.prompt_tokens);
    else
        snprintf(pack_lbl, sizeof(pack_lbl), "%s", full_lbl);

    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.19f, 0.42f, 0.68f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.50f, 0.80f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.15f, 0.35f, 0.58f, 1.0f));
    if (ImGui::Button(pack_lbl, ImVec2(pack_w, btn_h))) {
        viewer_rebuild_prompt(st);
        if (!st.packed_prompt.empty()) {
            int ok = (SDL_SetClipboardText(st.packed_prompt.c_str()) == 0);
            st.status_msg = ok ? "Copied prompt to clipboard" : "Clipboard copy failed";
            st.status_time = ImGui::GetTime();
        } else {
            st.status_msg = "No notes to pack (right-click any node/edge)";
            st.status_time = ImGui::GetTime();
        }
    }
    ImGui::PopStyleColor(3);

    if (!st.annotations.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Clear All", ImVec2(clear_w, btn_h))) {
            viewer_clear_all_notes(st);
        }
    }
    ImGui::Checkbox("Auto-copy clipboard on note", &st.auto_copy_prompt);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Automatically copy packed prompt to clipboard whenever you add or edit a note");

    ImGui::Spacing();
    int remove_idx = -1;
    for (size_t i = 0; i < st.annotations.size(); i++) {
        const Annotation &an = st.annotations[i];
        ImGui::PushID((int)i);
        if (ImGui::SmallButton("x")) remove_idx = (int)i;
        ImGui::SameLine();
        if (an.field_idx != INDEX_INVALID_IDX && an.field_idx < st.idx.field_count)
            ImGui::TextWrapped("%s: %s", st.idx.fields[an.field_idx].sid, an.note);
        else if (an.file_idx != INDEX_INVALID_IDX && an.file_idx < st.idx.file_count) {
            ImGui::TextWrapped("file %s: %s", viewer_basename_cstr(st.idx.files[an.file_idx].path), an.note);
        } else if (an.struct_idx != INDEX_INVALID_IDX && an.struct_idx < st.idx.struct_count)
            ImGui::TextWrapped("struct %s: %s", st.idx.structs[an.struct_idx].name, an.note);
        else if (an.fn_idx != INDEX_INVALID_IDX && an.fn_idx < st.idx.function_count) {
            if (an.line_start > 0 && an.line_end >= an.line_start)
                ImGui::TextWrapped("fn %s:%u-%u: %s", st.idx.funcs[an.fn_idx].name, an.line_start, an.line_end, an.note);
            else
                ImGui::TextWrapped("fn %s: %s", st.idx.funcs[an.fn_idx].name, an.note);
        } else if (an.edge_idx >= 0 && (uint32_t)an.edge_idx < st.idx.edge_count) {
            const EdgeRow &ed = st.idx.edges[an.edge_idx];
            const char *fn = (ed.from_fn < st.idx.function_count) ? st.idx.funcs[ed.from_fn].name : "?";
            ImGui::TextWrapped("%s %s->%s: %s", edge_kind_name(ed.kind), fn, ed.target_name, an.note);
        } else if (an.edge_idx >= 0)
            ImGui::TextWrapped("edge #%d: %s", an.edge_idx, an.note);
        ImGui::PopID();
    }
    if (remove_idx >= 0) {
        st.annotations.erase(st.annotations.begin() + remove_idx);
        viewer_rebuild_prompt(st);
        sync_clipboard_if_auto(st);
    }
}
