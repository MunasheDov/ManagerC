#include "viewer_state.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <unordered_map>

extern "C" {
#include "marshal.h"
}

namespace fs = std::filesystem;

std::string viewer_pins_path(const ViewerState &st) {
    fs::path p(st.index_path);
    return (p.parent_path() / "pins.marshal").string();
}

static const char *node_sid(const ViewerState &st, int ni) {
    const GraphNode &n = st.nodes[ni];
    return n.is_struct ? st.idx.structs[n.row_idx].sid : st.idx.funcs[n.row_idx].sid;
}

bool viewer_save_pins(const ViewerState &st, const std::string &pins_path) {
    std::vector<int> to_save;
    for (size_t i = 0; i < st.nodes.size(); i++) {
        if (st.nodes[i].pos_pinned || st.nodes[i].is_sync_channel || viewer_is_pinned(st, (int)i)) {
            to_save.push_back((int)i);
        }
    }
    if (to_save.empty()) return true;

    size_t est = to_save.size() * 1024u + (1u << 20);
    MarshalHandleHeader *h = marshal_handle_create_root(est, (char *)"PinsIndex", 0, (char *)"ManagerC pins v1");
    if (!h) return false;

    MarshalStructMember m[6];
    memset(m, 0, sizeof(m));
    m[0].type = MARSHAL_TYPE_TEXT;   m[0].vector = 256; m[0].name = (char *)"sid";
    m[1].type = MARSHAL_TYPE_UINT32; m[1].vector = 1;   m[1].name = (char *)"x_bits";
    m[2].type = MARSHAL_TYPE_UINT32; m[2].vector = 1;   m[2].name = (char *)"y_bits";
    m[3].type = MARSHAL_TYPE_UINT32; m[3].vector = 1;   m[3].name = (char *)"pos_pinned";
    m[4].type = MARSHAL_TYPE_UINT32; m[4].vector = 1;   m[4].name = (char *)"tray_pinned";
    m[5].type = MARSHAL_TYPE_UINT32; m[5].vector = 1;   m[5].name = (char *)"is_sync";

    MarshalTypeID t_pin = marshal_struct_allocate(h, (char *)"PinRow", (char *)"Pinned node", 0, 6, m);
    MarshalAllocationID pins_id = MARSHAL_ALLOCATION_NULL;
    bool ok = false;
    if (t_pin && marshal_allocation_allocate(h, (uint)to_save.size(), t_pin, &pins_id, NULL, 0, TRUE)) {
        marshal_pointer_root_set_create(h, (char *)"pins", pins_id);
        marshal_uint32_root_set_create(h, (char *)"version", 1);
        marshal_uint32_root_set_create(h, (char *)"pin_count", (uint32)to_save.size());
        for (size_t i = 0; i < to_save.size(); i++) {
            int ni = to_save[i];
            const GraphNode &n = st.nodes[ni];
            uint32_t xb = 0, yb = 0;
            memcpy(&xb, &n.x, sizeof(xb));
            memcpy(&yb, &n.y, sizeof(yb));
            marshal_text_index_set(h, pins_id, (uint32)i, (char *)"sid", (char *)node_sid(st, ni));
            marshal_uint32_index_set(h, pins_id, (uint32)i, (char *)"x_bits", xb);
            marshal_uint32_index_set(h, pins_id, (uint32)i, (char *)"y_bits", yb);
            marshal_uint32_index_set(h, pins_id, (uint32)i, (char *)"pos_pinned", n.pos_pinned ? 1u : 0u);
            marshal_uint32_index_set(h, pins_id, (uint32)i, (char *)"tray_pinned", viewer_is_pinned(st, ni) ? 1u : 0u);
            marshal_uint32_index_set(h, pins_id, (uint32)i, (char *)"is_sync", n.is_sync_channel ? 1u : 0u);
        }
        ok = (marshal_handle_write_to_file(h, (char *)pins_path.c_str()) == TRUE);
    }
    marshal_handle_free(h);
    return ok;
}

bool viewer_load_pins(ViewerState &st, const std::string &pins_path) {
    std::error_code ec;
    if (!fs::exists(pins_path, ec)) return false;
    MarshalHandleHeader *h = marshal_handle_read_file((char *)pins_path.c_str(), 0, MARSHAL_VL_VERIFY);
    if (!h) return false;

    std::unordered_map<std::string, int> sid_to_node;
    for (size_t i = 0; i < st.nodes.size(); i++) sid_to_node[node_sid(st, (int)i)] = (int)i;

    MarshalAccessReturnCode rc;
    uint32_t count = marshal_uint32_root_get(h, (char *)"pin_count", 0, &rc);
    MarshalAllocationID pins_id = marshal_pointer_root_get(h, (char *)"pins", &rc);
    st.orphaned_pins = 0;

    for (uint32_t i = 0; i < count && pins_id; i++) {
        const char *sid = marshal_text_index_get(h, pins_id, i, (char *)"sid", (char *)"", &rc);
        auto it = sid_to_node.find(sid ? sid : "");
        if (it == sid_to_node.end()) {
            st.orphaned_pins++;
            continue;
        }
        int ni = it->second;
        uint32_t pos_p = marshal_uint32_index_get(h, pins_id, i, (char *)"pos_pinned", 0, &rc);
        uint32_t tray_p = marshal_uint32_index_get(h, pins_id, i, (char *)"tray_pinned", 0, &rc);
        uint32_t sync_p = marshal_uint32_index_get(h, pins_id, i, (char *)"is_sync", 0, &rc);
        if (pos_p) {
            uint32_t xb = marshal_uint32_index_get(h, pins_id, i, (char *)"x_bits", 0, &rc);
            uint32_t yb = marshal_uint32_index_get(h, pins_id, i, (char *)"y_bits", 0, &rc);
            memcpy(&st.nodes[ni].x, &xb, sizeof(xb));
            memcpy(&st.nodes[ni].y, &yb, sizeof(yb));
            st.nodes[ni].pos_pinned = true;
        }
        if (tray_p && !viewer_is_pinned(st, ni)) st.pinned_nodes.push_back(ni);
        if (sync_p) st.nodes[ni].is_sync_channel = true;
    }

    marshal_handle_free(h);
    viewer_analyze_boundaries(st);
    return true;
}

bool viewer_load_diff(ViewerState &st, const std::string &diff_path) {
    std::error_code ec;
    if (!fs::exists(diff_path, ec)) return false;
    MarshalHandleHeader *h = marshal_handle_read_file((char *)diff_path.c_str(), 0, MARSHAL_VL_VERIFY);
    if (!h) return false;

    std::unordered_map<std::string, int> sid_to_node;
    for (size_t i = 0; i < st.nodes.size(); i++) sid_to_node[node_sid(st, (int)i)] = (int)i;

    MarshalAccessReturnCode rc;
    uint32_t count = marshal_uint32_root_get(h, (char *)"event_count", 0, &rc);
    MarshalAllocationID evs_id = marshal_pointer_root_get(h, (char *)"events", &rc);

    st.node_diff_flags.assign(st.nodes.size(), 0);
    st.diff_event_count = (int)count;
    st.has_diff = true;

    for (uint32_t i = 0; i < count && evs_id; i++) {
        uint32_t kind = marshal_uint32_index_get(h, evs_id, i, (char *)"kind", 0, &rc);
        const char *sid = marshal_text_index_get(h, evs_id, i, (char *)"sid", (char *)"", &rc);
        auto it = sid_to_node.find(sid ? sid : "");
        if (it != sid_to_node.end() && kind < 4) {
            st.node_diff_flags[it->second] |= (uint8_t)(1u << kind);
        }
    }
    marshal_handle_free(h);
    return true;
}
