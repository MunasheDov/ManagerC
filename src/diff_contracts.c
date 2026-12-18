/*
 * diff_contracts — 4-Event Structural Diff between two codebase indexes.
 * Outputs a native MCDIF binary file.
 *
 * Events:
 *   0 = NEW_MUTATOR     (function gained MUTATE/INIT/DESTROY access to a struct/field)
 *   1 = NEW_WALL        (new cross-file/cross-cluster edge)
 *   2 = LAYOUT_CHANGE   (struct size, alignment, or field count changed)
 *   3 = SIG_CHANGE      (public function signature changed)
 *
 * Usage: diff_contracts <prev.mcidx> <curr.mcidx> <diff.mcdiff>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"
#include "mc_cli.h"

typedef struct {
    DiffEvent *items;
    uint32_t   count;
    uint32_t   cap;
} EventList;

static void add_event(EventList *el, uint32_t kind, const char *sid, const char *detail) {
    if (el->count >= el->cap) {
        el->cap = el->cap ? el->cap * 2 : 64;
        DiffEvent *n = (DiffEvent *)realloc(el->items, el->cap * sizeof(DiffEvent));
        if (!n) { fprintf(stderr, "diff_contracts: out of memory\n"); exit(1); }
        el->items = n;
    }
    DiffEvent *ev = &el->items[el->count++];
    ev->kind = kind;
    snprintf(ev->sid, sizeof(ev->sid), "%s", sid ? sid : "");
    snprintf(ev->detail, sizeof(ev->detail), "%s", detail ? detail : "");
}

typedef struct {
    uint32_t *slots; /* stores index + 1; 0 = empty */
    uint32_t  mask;
} SidIndex;

static uint32_t sid_hash(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) { h ^= (uint8_t)*s; h *= 16777619u; }
    return h;
}

static void sid_index_init(SidIndex *ix, uint32_t count) {
    uint32_t cap = 64;
    while (cap < count * 2) cap *= 2;
    ix->slots = (uint32_t *)calloc(cap, sizeof(uint32_t));
    ix->mask = cap - 1;
}

static int find_struct_by_sid(const CodebaseIndex *idx, const SidIndex *ix, const char *sid) {
    if (!ix->slots) return -1;
    uint32_t pos = sid_hash(sid) & ix->mask;
    while (ix->slots[pos]) {
        uint32_t i = ix->slots[pos] - 1;
        if (!strcmp(idx->structs[i].sid, sid)) return (int)i;
        pos = (pos + 1) & ix->mask;
    }
    return -1;
}

static int find_func_by_sid(const CodebaseIndex *idx, const SidIndex *ix, const char *sid) {
    if (!ix->slots) return -1;
    uint32_t pos = sid_hash(sid) & ix->mask;
    while (ix->slots[pos]) {
        uint32_t i = ix->slots[pos] - 1;
        if (!strcmp(idx->funcs[i].sid, sid)) return (int)i;
        pos = (pos + 1) & ix->mask;
    }
    return -1;
}

static int has_edge_sid(const CodebaseIndex *idx, const SidIndex *ix, const char *sid) {
    if (!ix->slots) return 0;
    uint32_t pos = sid_hash(sid) & ix->mask;
    while (ix->slots[pos]) {
        uint32_t i = ix->slots[pos] - 1;
        if (!strcmp(idx->edges[i].sid, sid)) return 1;
        pos = (pos + 1) & ix->mask;
    }
    return 0;
}

int mc_diff_contracts_main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <prev.mcidx> <curr.mcidx> <diff.mcdiff>\n", argv[0]);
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

    SidIndex prev_structs = {0}, prev_funcs = {0}, prev_edges = {0};
    if (prev.struct_count) {
        sid_index_init(&prev_structs, prev.struct_count);
        for (uint32_t i = 0; i < prev.struct_count; i++) {
            uint32_t pos = sid_hash(prev.structs[i].sid) & prev_structs.mask;
            while (prev_structs.slots[pos]) pos = (pos + 1) & prev_structs.mask;
            prev_structs.slots[pos] = i + 1;
        }
    }
    if (prev.function_count) {
        sid_index_init(&prev_funcs, prev.function_count);
        for (uint32_t i = 0; i < prev.function_count; i++) {
            uint32_t pos = sid_hash(prev.funcs[i].sid) & prev_funcs.mask;
            while (prev_funcs.slots[pos]) pos = (pos + 1) & prev_funcs.mask;
            prev_funcs.slots[pos] = i + 1;
        }
    }
    if (prev.edge_count) {
        sid_index_init(&prev_edges, prev.edge_count);
        for (uint32_t i = 0; i < prev.edge_count; i++) {
            uint32_t pos = sid_hash(prev.edges[i].sid) & prev_edges.mask;
            while (prev_edges.slots[pos]) pos = (pos + 1) & prev_edges.mask;
            prev_edges.slots[pos] = i + 1;
        }
    }

    EventList evs = {0};

    /* 1. Layout / Wire Changes (kind = 2) */
    for (uint32_t i = 0; i < curr.struct_count; i++) {
        const StructRow *cs = &curr.structs[i];
        int pi = find_struct_by_sid(&prev, &prev_structs, cs->sid);
        if (pi < 0) continue;
        const StructRow *ps = &prev.structs[pi];
        if (cs->size_bytes != ps->size_bytes || cs->align_bytes != ps->align_bytes ||
            cs->field_count != ps->field_count) {
            char det[256];
            snprintf(det, sizeof(det), "size %u->%u align %u->%u fields %u->%u",
                     ps->size_bytes, cs->size_bytes, ps->align_bytes, cs->align_bytes,
                     ps->field_count, cs->field_count);
            add_event(&evs, 2, cs->sid, det);
        }
    }

    /* 2. Public Signature Changes (kind = 3) */
    for (uint32_t i = 0; i < curr.function_count; i++) {
        const FuncRow *cf = &curr.funcs[i];
        if (cf->is_static) continue;
        int pi = find_func_by_sid(&prev, &prev_funcs, cf->sid);
        if (pi < 0) continue;
        const FuncRow *pf = &prev.funcs[pi];
        if (strcmp(cf->signature, pf->signature) != 0) {
            add_event(&evs, 3, cf->sid, cf->signature);
        }
    }

    /* 3. New Mutators (kind = 0) and New Wall Crossings (kind = 1) */
    for (uint32_t i = 0; i < curr.edge_count; i++) {
        const EdgeRow *ce = &curr.edges[i];
        if (has_edge_sid(&prev, &prev_edges, ce->sid)) continue;
        if (ce->kind == EDGE_MUTATE || ce->kind == EDGE_INIT || ce->kind == EDGE_DESTROY) {
            if (ce->struct_idx < curr.struct_count)
                add_event(&evs, 0, curr.structs[ce->struct_idx].sid, ce->sid);
            if (ce->from_fn < curr.function_count)
                add_event(&evs, 0, curr.funcs[ce->from_fn].sid, ce->sid);
        }
        if (ce->from_fn < curr.function_count && ce->to_fn < curr.function_count) {
            uint32_t f1 = curr.funcs[ce->from_fn].file_idx;
            uint32_t f2 = curr.funcs[ce->to_fn].file_idx;
            if (f1 != f2) add_event(&evs, 1, curr.funcs[ce->from_fn].sid, ce->sid);
        }
    }

    int ok = core_write_diff(argv[3], evs.items, evs.count, err, sizeof(err));
    if (!ok) fprintf(stderr, "diff_contracts: %s\n", err);
    else printf("diff_contracts: %s -> %u structural diff events\n", argv[3], evs.count);

    free(prev_structs.slots);
    free(prev_funcs.slots);
    free(prev_edges.slots);
    core_free(&prev);
    core_free(&curr);
    free(evs.items);
    return ok ? 0 : 1;
}
