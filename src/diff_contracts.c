/*
 * diff_contracts — 4-Event Structural Diff between two codebase_index.marshal
 * snapshots (design doc §2, §4). Outputs diff.marshal (Marshall binary).
 *
 * Events:
 *   0 = NEW_MUTATOR     (function gained MUTATE/INIT/DESTROY access to a struct/field)
 *   1 = NEW_WALL        (new cross-file/cross-cluster edge)
 *   2 = LAYOUT_CHANGE   (struct size, alignment, or field count changed)
 *   3 = SIG_CHANGE      (public function signature changed)
 *
 * Usage: diff_contracts <prev.marshal> <curr.marshal> <diff.marshal>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"
#include "marshal.h"

typedef struct {
    uint32_t kind;
    char sid[256];
    char detail[256];
} DiffEvent;

static DiffEvent *g_events = NULL;
static uint32_t g_nevents = 0, g_cap = 0;

static void add_event(uint32_t kind, const char *sid, const char *detail) {
    if (g_nevents >= g_cap) {
        g_cap = g_cap ? g_cap * 2 : 64;
        g_events = realloc(g_events, g_cap * sizeof(DiffEvent));
    }
    DiffEvent *ev = &g_events[g_nevents++];
    ev->kind = kind;
    snprintf(ev->sid, sizeof(ev->sid), "%s", sid ? sid : "");
    snprintf(ev->detail, sizeof(ev->detail), "%s", detail ? detail : "");
}

static int find_struct_by_sid(const CodebaseIndex *idx, const char *sid) {
    for (uint32_t i = 0; i < idx->struct_count; i++)
        if (!strcmp(idx->structs[i].sid, sid)) return (int)i;
    return -1;
}

static int find_func_by_sid(const CodebaseIndex *idx, const char *sid) {
    for (uint32_t i = 0; i < idx->function_count; i++)
        if (!strcmp(idx->funcs[i].sid, sid)) return (int)i;
    return -1;
}

static int has_edge_sid(const CodebaseIndex *idx, const char *sid) {
    for (uint32_t i = 0; i < idx->edge_count; i++)
        if (!strcmp(idx->edges[i].sid, sid)) return 1;
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <prev.marshal> <curr.marshal> <diff.marshal>\n", argv[0]);
        return 2;
    }

    CodebaseIndex prev = {0}, curr = {0};
    char err[256] = {0};
    if (!core_load_graph(argv[1], &prev, err, sizeof(err))) {
        fprintf(stderr, "diff_contracts: cannot load prev '%s': %s\n", argv[1], err);
        return 1;
    }
    if (!core_load_graph(argv[2], &curr, err, sizeof(err))) {
        fprintf(stderr, "diff_contracts: cannot load curr '%s': %s\n", argv[2], err);
        core_free(&prev);
        return 1;
    }

    /* 1. Layout / Wire Changes (kind = 2) */
    for (uint32_t i = 0; i < curr.struct_count; i++) {
        const StructRow *cs = &curr.structs[i];
        int pi = find_struct_by_sid(&prev, cs->sid);
        if (pi < 0) continue;
        const StructRow *ps = &prev.structs[pi];
        if (cs->size_bytes != ps->size_bytes || cs->align_bytes != ps->align_bytes ||
            cs->field_count != ps->field_count) {
            char det[256];
            snprintf(det, sizeof(det), "size %u->%u align %u->%u fields %u->%u",
                     ps->size_bytes, cs->size_bytes, ps->align_bytes, cs->align_bytes,
                     ps->field_count, cs->field_count);
            add_event(2, cs->sid, det);
        }
    }

    /* 2. Public Signature Changes (kind = 3) */
    for (uint32_t i = 0; i < curr.function_count; i++) {
        const FuncRow *cf = &curr.funcs[i];
        if (cf->is_static) continue;
        int pi = find_func_by_sid(&prev, cf->sid);
        if (pi < 0) continue;
        const FuncRow *pf = &prev.funcs[pi];
        if (strcmp(cf->signature, pf->signature) != 0) {
            add_event(3, cf->sid, cf->signature);
        }
    }

    /* 3. New Mutators (kind = 0) and New Wall Crossings (kind = 1) */
    for (uint32_t i = 0; i < curr.edge_count; i++) {
        const EdgeRow *ce = &curr.edges[i];
        if (has_edge_sid(&prev, ce->sid)) continue;
        if (ce->kind == EDGE_MUTATE || ce->kind == EDGE_INIT || ce->kind == EDGE_DESTROY) {
            if (ce->struct_idx < curr.struct_count)
                add_event(0, curr.structs[ce->struct_idx].sid, ce->sid);
            if (ce->from_fn < curr.function_count)
                add_event(0, curr.funcs[ce->from_fn].sid, ce->sid);
        }
        if (ce->from_fn < curr.function_count && ce->to_fn < curr.function_count) {
            uint32_t f1 = curr.funcs[ce->from_fn].file_idx;
            uint32_t f2 = curr.funcs[ce->to_fn].file_idx;
            if (f1 != f2) add_event(1, curr.funcs[ce->from_fn].sid, ce->sid);
        }
    }

    /* Write diff.marshal */
    size_t est = (size_t)g_nevents * 1024u + (1u << 20);
    MarshalHandleHeader *h = marshal_handle_create_root(est, "DiffIndex", 0, "ManagerC 4-event diff v1");
    if (!h) {
        fprintf(stderr, "diff_contracts: marshal create_root failed\n");
        core_free(&prev); core_free(&curr); free(g_events);
        return 1;
    }

    MarshalStructMember m[3];
    memset(m, 0, sizeof(m));
    m[0].type = MARSHAL_TYPE_UINT32; m[0].vector = 1;   m[0].name = "kind";
    m[1].type = MARSHAL_TYPE_TEXT;   m[1].vector = 256; m[1].name = "sid";
    m[2].type = MARSHAL_TYPE_TEXT;   m[2].vector = 256; m[2].name = "detail";

    MarshalTypeID t_ev = marshal_struct_allocate(h, "DiffEventRow", "Structural diff event", 0, 3, m);
    MarshalAllocationID evs_id = MARSHAL_ALLOCATION_NULL;
    if (g_nevents > 0 && t_ev) {
        marshal_allocation_allocate(h, g_nevents, t_ev, &evs_id, NULL, 0, TRUE);
        marshal_pointer_root_set_create(h, "events", evs_id);
    }
    marshal_uint32_root_set_create(h, "version", 1);
    marshal_uint32_root_set_create(h, "event_count", g_nevents);

    for (uint32_t i = 0; i < g_nevents && evs_id; i++) {
        marshal_uint32_index_set(h, evs_id, i, "kind", g_events[i].kind);
        marshal_text_index_set(h, evs_id, i, "sid", g_events[i].sid);
        marshal_text_index_set(h, evs_id, i, "detail", g_events[i].detail);
    }

    int ok = marshal_handle_write_to_file(h, argv[3]) == TRUE;
    marshal_handle_free(h);
    printf("diff_contracts: %s -> %u structural diff events\n", argv[3], g_nevents);

    core_free(&prev);
    core_free(&curr);
    free(g_events);
    return ok ? 0 : 1;
}
