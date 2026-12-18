#include "viewer_state.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <unordered_map>

namespace fs = std::filesystem;

std::string viewer_pins_path(const ViewerState &st) {
    fs::path p(st.index_path);
    return (p.parent_path() / "pins.mcpin").string();
}

static const char *node_sid(const ViewerState &st, int ni) {
    const GraphNode &n = st.nodes[ni];
    return n.is_struct ? st.idx.structs[n.row_idx].sid : st.idx.funcs[n.row_idx].sid;
}

bool viewer_save_pins(const ViewerState &st, const std::string &pins_path) {
    std::vector<PinRow> rows;
    for (size_t i = 0; i < st.nodes.size(); i++) {
        const GraphNode &n = st.nodes[i];
        bool tray = viewer_is_pinned(st, (int)i);
        if (!n.pos_pinned && !n.is_sync_channel && !tray) continue;
        PinRow row = {};
        snprintf(row.sid, sizeof(row.sid), "%s", node_sid(st, (int)i));
        memcpy(&row.x_bits, &n.x, sizeof(row.x_bits));
        memcpy(&row.y_bits, &n.y, sizeof(row.y_bits));
        row.pos_pinned  = n.pos_pinned ? 1u : 0u;
        row.tray_pinned = tray ? 1u : 0u;
        row.is_sync     = n.is_sync_channel ? 1u : 0u;
        rows.push_back(row);
    }
    if (rows.empty()) return true;
    return core_write_pins(pins_path.c_str(), rows.data(), (uint32_t)rows.size()) != 0;
}

bool viewer_load_pins(ViewerState &st, const std::string &pins_path) {
    std::error_code ec;
    if (!fs::exists(pins_path, ec)) return false;
    PinRow *rows = nullptr;
    uint32_t count = 0;
    if (!core_load_pins(pins_path.c_str(), &rows, &count)) return false;

    std::unordered_map<std::string, int> sid_to_node;
    for (size_t i = 0; i < st.nodes.size(); i++) sid_to_node[node_sid(st, (int)i)] = (int)i;

    st.orphaned_pins = 0;
    for (uint32_t i = 0; i < count; i++) {
        auto it = sid_to_node.find(rows[i].sid);
        if (it == sid_to_node.end()) {
            st.orphaned_pins++;
            continue;
        }
        int ni = it->second;
        if (rows[i].pos_pinned) {
            memcpy(&st.nodes[ni].x, &rows[i].x_bits, sizeof(rows[i].x_bits));
            memcpy(&st.nodes[ni].y, &rows[i].y_bits, sizeof(rows[i].y_bits));
            st.nodes[ni].pos_pinned = true;
        }
        if (rows[i].tray_pinned && !viewer_is_pinned(st, ni)) st.pinned_nodes.push_back(ni);
        if (rows[i].is_sync) st.nodes[ni].is_sync_channel = true;
    }

    free(rows);
    viewer_analyze_boundaries(st);
    return true;
}

bool viewer_load_diff(ViewerState &st, const std::string &diff_path) {
    std::error_code ec;
    if (!fs::exists(diff_path, ec)) return false;
    DiffEvent *evs = nullptr;
    uint32_t count = 0;
    if (!core_load_diff(diff_path.c_str(), &evs, &count, nullptr, 0)) return false;

    std::unordered_map<std::string, int> sid_to_node;
    for (size_t i = 0; i < st.nodes.size(); i++) sid_to_node[node_sid(st, (int)i)] = (int)i;

    st.node_diff_flags.assign(st.nodes.size(), 0);
    st.diff_event_count = (int)count;
    st.has_diff = true;

    for (uint32_t i = 0; i < count; i++) {
        auto it = sid_to_node.find(evs[i].sid);
        if (it != sid_to_node.end() && evs[i].kind < 4) {
            st.node_diff_flags[it->second] |= (uint8_t)(1u << evs[i].kind);
        }
    }
    free(evs);
    return true;
}
