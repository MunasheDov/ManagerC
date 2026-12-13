#include "viewer_state.h"
#include "imgui.h"
#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

static void add_or_update_annotation(ViewerState &st, const Annotation &an) {
    st.annotations.push_back(an);
    viewer_rebuild_prompt(st);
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

void viewer_draw_toolbar(ViewerState &st, float canvas_w, float canvas_h) {
    bool has_bar2 = !st.breadcrumbs.empty() || !st.pinned_nodes.empty();
    ImGui::BeginChild("##toolbar", ImVec2(0, has_bar2 ? 64.0f : 34.0f), false, ImGuiWindowFlags_NoScrollbar);

    if (ImGui::SmallButton("Open...")) {
        viewer_request_open_dialog(st);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Open project directory or .marshal index (Ctrl+O)");
    if (!st.recent_paths.empty()) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Recent")) ImGui::OpenPopup("##recent_popup");
        if (ImGui::BeginPopup("##recent_popup")) {
            int rm_idx = -1;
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
                if (ImGui::MenuItem(lbl)) {
                    st.pending_open_path = rp;
                }
                ImGui::PopID();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Open Project or Index...  (Ctrl+O)")) {
                viewer_request_open_dialog(st);
            }
            if (rm_idx >= 0) viewer_remove_recent(st, (size_t)rm_idx);
            ImGui::EndPopup();
        }
    }
    ImGui::SameLine(); ImGui::TextDisabled("|"); ImGui::SameLine();

    if (ImGui::RadioButton("File / TU", st.view_mode == ViewMode::FileTU)) {
        st.view_mode = ViewMode::FileTU;
        viewer_build_layout(st);
        viewer_fit_view(st, canvas_w, canvas_h);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Structs", st.view_mode == ViewMode::StructPrimacy)) {
        st.view_mode = ViewMode::StructPrimacy;
        viewer_build_layout(st);
        viewer_fit_view(st, canvas_w, canvas_h);
    }

    ImGui::SameLine(); ImGui::TextDisabled("|"); ImGui::SameLine();
    if (!st.targets.empty()) {
        const char *cur_tgt = (st.active_target >= 0 && st.active_target < (int)st.targets.size())
                            ? st.targets[st.active_target].name.c_str() : "All Targets";
        ImGui::SetNextItemWidth(112.0f);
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
            ImGui::Checkbox("Hide others", &st.hide_out_of_target);
        }
        ImGui::SameLine(); ImGui::TextDisabled("|"); ImGui::SameLine();
    }
    ImGui::TextDisabled("%.0f%%", st.cam.zoom * 100.0f);
    ImGui::SameLine();
    if (ImGui::SmallButton("Fit")) viewer_fit_view(st, canvas_w, canvas_h);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Fit all to view (F)");
    ImGui::SameLine();
    ImGui::Checkbox("Hide unused", &st.hide_unused);
    ImGui::SameLine();
    ImGui::Checkbox("Hide static", &st.hide_static);
    ImGui::SameLine();
    ImGui::Checkbox("All Edges", &st.show_all_edges);

    ImGui::SameLine(); ImGui::TextDisabled("|"); ImGui::SameLine();
    ImGui::SetNextItemWidth(128.0f);
    if (st.focus_search) { ImGui::SetKeyboardFocusHere(); st.focus_search = false; }
    if (ImGui::InputTextWithHint("##search", "Search (/)...", st.search_buf, sizeof(st.search_buf), ImGuiInputTextFlags_EnterReturnsTrue)) {
        if (st.search_buf[0]) {
            for (size_t i = 0; i < st.nodes.size(); i++) {
                if (strstr(viewer_node_name(st, (int)i), st.search_buf)) {
                    viewer_select_node(st, (int)i, true);
                    break;
                }
            }
        }
    }

    ImGui::SameLine(); ImGui::TextDisabled("|"); ImGui::SameLine();
    char pack_lbl[64];
    snprintf(pack_lbl, sizeof(pack_lbl), "Pack & Copy (%zu | ~%ld tok)", st.annotations.size(), st.prompt_tokens);
    if (ImGui::SmallButton(pack_lbl)) {
        viewer_rebuild_prompt(st);
        if (!st.packed_prompt.empty()) {
            int ok = (SDL_SetClipboardText(st.packed_prompt.c_str()) == 0);
            st.status_msg = ok ? "Copied prompt to clipboard" : "Clipboard copy failed";
            st.status_time = ImGui::GetTime();
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Save Pins")) {
        bool ok = viewer_save_pins(st, viewer_pins_path(st));
        st.status_msg = ok ? "Saved pins.marshal" : "Failed to save pins.marshal";
        st.status_time = ImGui::GetTime();
    }
    if (!st.status_msg.empty() && (ImGui::GetTime() - st.status_time) < 3.5) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.55f, 1.0f), "%s", st.status_msg.c_str());
    }

    if (has_bar2) {
        if (!st.breadcrumbs.empty()) {
            ImGui::TextDisabled("Path:");
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear##path")) {
                st.breadcrumbs.clear();
            }
            for (size_t i = 0; i < st.breadcrumbs.size(); i++) {
                int ni = st.breadcrumbs[i];
                ImGui::SameLine();
                if (i > 0) { ImGui::TextDisabled(">"); ImGui::SameLine(); }
                ImGui::PushID((int)i + 1000);
                if (ImGui::SmallButton(viewer_node_name(st, ni))) viewer_select_node(st, ni, true);
                ImGui::PopID();
            }
        }
        if (!st.pinned_nodes.empty()) {
            if (!st.breadcrumbs.empty()) { ImGui::SameLine(); ImGui::TextDisabled(" | "); ImGui::SameLine(); }
            ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.35f, 1.0f), "Pins:");
            for (size_t i = 0; i < st.pinned_nodes.size(); i++) {
                int ni = st.pinned_nodes[i];
                ImGui::SameLine();
                ImGui::PushID((int)i + 2000);
                if (ImGui::SmallButton(viewer_node_name(st, ni))) viewer_select_node(st, ni, true);
                ImGui::PopID();
            }
        }
    }

    ImGui::EndChild();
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

    if (!inbound.empty()) {
        ImGui::TextDisabled(st.nodes[node_idx].is_struct ? "Accessed By (%zu):" : "Callers (%zu):", inbound.size());
        ImGui::BeginChild("##in_links", ImVec2(0, std::min(100.0f, 22.0f * (float)inbound.size() + 8.0f)), true);
        for (int ei : inbound) {
            const AggEdge &ae = st.agg_edges[ei];
            ImGui::PushID(ei + 10000);
            if (ImGui::SmallButton(viewer_node_name(st, ae.from_node))) viewer_select_node(st, ae.from_node, true);
            ImGui::SameLine();
            ImGui::TextColored(edge_kind_color_v4(ae.kind), "%s", ae.label.c_str());
            ImGui::PopID();
        }
        ImGui::EndChild();
    }

    if (!outbound.empty()) {
        ImGui::TextDisabled("Calls / Touches (%zu):", outbound.size());
        ImGui::BeginChild("##out_links", ImVec2(0, std::min(100.0f, 22.0f * (float)outbound.size() + 8.0f)), true);
        for (int ei : outbound) {
            const AggEdge &ae = st.agg_edges[ei];
            ImGui::PushID(ei + 20000);
            if (ImGui::SmallButton(viewer_node_name(st, ae.to_node))) viewer_select_node(st, ae.to_node, true);
            ImGui::SameLine();
            ImGui::TextColored(edge_kind_color_v4(ae.kind), "%s", ae.label.c_str());
            ImGui::PopID();
        }
        ImGui::EndChild();
    }
}

static void draw_real_source_box(const ViewerState &st, uint32_t file_idx, uint32_t start_ln, uint32_t end_ln, float height) {
    if (file_idx >= st.idx.file_count) return;
    ImGui::TextDisabled("Source (%s:%u-%u):", st.idx.files[file_idx].path, start_ln, end_ln);
    ImGui::BeginChild("##real_src", ImVec2(0, height), true, ImGuiWindowFlags_HorizontalScrollbar);
    if (st.code_font) ImGui::PushFont(st.code_font);
    FILE *f = fopen(st.idx.files[file_idx].path, "r");
    if (f) {
        char lbuf[1024];
        uint32_t ln = 0;
        while (fgets(lbuf, sizeof(lbuf), f)) {
            ln++;
            if (ln >= start_ln && ln <= end_ln) {
                ImGui::Text("%4u | %s", ln, lbuf);
            }
        }
        fclose(f);
    } else {
        ImGui::TextDisabled("Cannot open %s", st.idx.files[file_idx].path);
    }
    if (st.code_font) ImGui::PopFont();
    ImGui::EndChild();
}

void viewer_draw_inspector(ViewerState &st) {
    ImGui::Text("Inspector");
    if (st.selected_node >= 0 && st.selected_node < (int)st.nodes.size()) {
        ImGui::SameLine();
        if (ImGui::SmallButton(viewer_is_pinned(st, st.selected_node) ? "Unpin" : "Pin"))
            viewer_toggle_pin(st, st.selected_node);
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
            draw_flow_links(st, st.selected_node);
            ImGui::Spacing();

            if (ImGui::BeginTable("fields", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 210))) {
                ImGui::TableSetupColumn("Field");
                ImGui::TableSetupColumn("Type");
                ImGui::TableSetupColumn("Off/Sz", ImGuiTableColumnFlags_WidthFixed, 78.0f);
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
                    if (valid_layout && fr.offset > cursor) {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.35f, 1.0f), "[padding]");
                        ImGui::TableSetColumnIndex(1); ImGui::TextDisabled("-");
                        ImGui::TableSetColumnIndex(2); ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.35f, 1.0f), "+%u/%uB", cursor, fr.offset - cursor);
                    }
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    bool sel = (st.note_field_idx == fi);
                    if (ImGui::Selectable(fr.name, sel, ImGuiSelectableFlags_SpanAllColumns))
                        st.note_field_idx = sel ? INDEX_INVALID_IDX : fi;
                    ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(fr.type_spelling);
                    ImGui::TableSetColumnIndex(2);
                    if (valid_layout) {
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
            ImGui::Text("Annotate %s:", st.note_field_idx != INDEX_INVALID_IDX ? st.idx.fields[st.note_field_idx].sid : sr.name);
            ImGui::InputTextMultiline("##note", st.note_buf, sizeof(st.note_buf), ImVec2(-1, 50));
            if (ImGui::Button("Add Annotation")) {
                Annotation an = {};
                an.fn_idx = INDEX_INVALID_IDX; an.struct_idx = n.row_idx;
                an.field_idx = st.note_field_idx; an.edge_idx = -1; an.level = 1;
                snprintf(an.note, sizeof(an.note), "%s", st.note_buf);
                add_or_update_annotation(st, an);
                st.note_buf[0] = '\0';
            }
        } else {
            const FuncRow &fr = st.idx.funcs[n.row_idx];
            const char *role_tag = (n.role == NodeRole::EntryPoint) ? "ENTRY"
                                 : (n.role == NodeRole::PublicFunc) ? "PUBLIC" : "static";
            ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.45f, 1.0f), "[%s] %s", role_tag, fr.name);
            ImGui::TextDisabled("%d LOC  |  %d callsites%s", n.loc, n.callsite_count, n.is_unused ? " (UNUSED)" : "");
            draw_flow_links(st, st.selected_node);
            ImGui::Spacing();

            /* Real C Source Code (replaces opaque port-row skeleton!) */
            draw_real_source_box(st, fr.file_idx, fr.line, fr.end_line, 260.0f);

            ImGui::Spacing();
            ImGui::InputTextMultiline("##note", st.note_buf, sizeof(st.note_buf), ImVec2(-1, 46));
            if (ImGui::Button("Annotate Function")) {
                Annotation an = {};
                an.fn_idx = n.row_idx; an.struct_idx = INDEX_INVALID_IDX;
                an.field_idx = INDEX_INVALID_IDX; an.edge_idx = -1; an.level = 2;
                snprintf(an.note, sizeof(an.note), "%s", st.note_buf);
                add_or_update_annotation(st, an);
                st.note_buf[0] = '\0';
            }
        }
    } else if (st.selected_edge >= 0 && (uint32_t)st.selected_edge < st.idx.edge_count) {
        const EdgeRow &ed = st.idx.edges[st.selected_edge];
        ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.45f, 1.0f), "Edge: %s -> %s", edge_kind_name(ed.kind), ed.target_name);
        ImGui::InputTextMultiline("##note", st.note_buf, sizeof(st.note_buf), ImVec2(-1, 56));
        if (ImGui::Button("Annotate Edge")) {
            Annotation an = {};
            an.fn_idx = INDEX_INVALID_IDX; an.struct_idx = INDEX_INVALID_IDX;
            an.field_idx = INDEX_INVALID_IDX; an.edge_idx = st.selected_edge; an.level = 1;
            snprintf(an.note, sizeof(an.note), "%s", st.note_buf);
            add_or_update_annotation(st, an);
            st.note_buf[0] = '\0';
        }
    } else {
        int unused_cnt = 0;
        for (const auto &n : st.nodes) if (n.is_unused) unused_cnt++;
        ImGui::TextDisabled("Codebase Overview");
        ImGui::Text("%u files  |  %u structs  |  %u funcs (%d unused)",
                    st.idx.file_count, st.idx.struct_count, st.idx.function_count, unused_cnt);
        ImGui::Spacing();

        ImGui::TextDisabled("Entry Points:");
        for (size_t i = 0; i < st.nodes.size(); i++) {
            if (st.nodes[i].role == NodeRole::EntryPoint) {
                ImGui::PushID((int)i + 30000);
                char lbl[128];
                snprintf(lbl, sizeof(lbl), "%s (%s, %dL)", viewer_node_name(st, (int)i),
                         viewer_node_file_base(st, (int)i), st.nodes[i].loc);
                if (ImGui::SmallButton(lbl)) viewer_select_node(st, (int)i, true);
                ImGui::PopID();
            }
        }
        ImGui::Spacing();

        ImGui::TextDisabled("Key Structs (by size):");
        std::vector<int> s_nodes;
        for (size_t i = 0; i < st.nodes.size(); i++)
            if (st.nodes[i].is_struct) s_nodes.push_back((int)i);
        std::sort(s_nodes.begin(), s_nodes.end(), [&](int a, int b) {
            return st.idx.structs[st.nodes[a].row_idx].size_bytes > st.idx.structs[st.nodes[b].row_idx].size_bytes;
        });
        ImGui::BeginChild("##top_structs", ImVec2(0, 220), true);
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
    }
}

void viewer_draw_prompt_tray(ViewerState &st) {
    ImGui::Separator();
    ImGui::Text("Annotations (%zu)  |  ~%ld tokens", st.annotations.size(), st.prompt_tokens);
    int remove_idx = -1;
    for (size_t i = 0; i < st.annotations.size(); i++) {
        const Annotation &an = st.annotations[i];
        ImGui::PushID((int)i);
        if (ImGui::SmallButton("x")) remove_idx = (int)i;
        ImGui::SameLine();
        if (an.field_idx != INDEX_INVALID_IDX && an.field_idx < st.idx.field_count)
            ImGui::Text("%s: %s", st.idx.fields[an.field_idx].sid, an.note);
        else if (an.struct_idx != INDEX_INVALID_IDX && an.struct_idx < st.idx.struct_count)
            ImGui::Text("struct %s: %s", st.idx.structs[an.struct_idx].name, an.note);
        else if (an.fn_idx != INDEX_INVALID_IDX && an.fn_idx < st.idx.function_count)
            ImGui::Text("fn %s: %s", st.idx.funcs[an.fn_idx].name, an.note);
        else if (an.edge_idx >= 0)
            ImGui::Text("edge #%d: %s", an.edge_idx, an.note);
        ImGui::PopID();
    }
    if (remove_idx >= 0) {
        st.annotations.erase(st.annotations.begin() + remove_idx);
        viewer_rebuild_prompt(st);
    }
}
