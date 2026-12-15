/* Print one fact per row for check_graph.py. Resolve edges through the row
 * indices used by consumers, not the redundant text in the edge SID. */
#include <stdio.h>
#include "core.h"
#include "marshal.h"

static int graph(const CodebaseIndex *g) {
    for (uint32_t i = 0; i < g->file_count; i++)
        puts(g->files[i].sid);
    for (uint32_t i = 0; i < g->function_count; i++) {
        const FuncRow *f = &g->funcs[i];
        if (f->file_idx >= g->file_count) return 1;
        printf("fn %s %s%s%s\n", g->files[f->file_idx].sid, f->name,
               f->is_static ? " static" : "", f->is_definition ? "" : " decl");
    }
    printf("fields %u\n", g->field_count);
    for (uint32_t i = 0; i < g->struct_count; i++) {
        const StructRow *s = &g->structs[i];
        if (s->file_idx >= g->file_count || s->field_start > g->field_count ||
            s->field_count > g->field_count - s->field_start) return 1;
        printf("struct %s %s\n", g->files[s->file_idx].sid, s->name);
        for (uint32_t j = 0; j < s->field_count; j++) {
            const FieldRow *f = &g->fields[s->field_start + j];
            printf("field %s.%s %s\n", s->name, f->name, f->type_spelling);
        }
    }
    for (uint32_t i = 0; i < g->edge_count; i++) {
        const EdgeRow *e = &g->edges[i];
        if (e->from_fn >= g->function_count) return 1;
        printf("%s %s %u ", edge_kind_name(e->kind), g->funcs[e->from_fn].name, e->line);
        if (e->field_idx != INDEX_INVALID_IDX) {
            if (e->struct_idx >= g->struct_count || e->to_fn != INDEX_INVALID_IDX) return 1;
            const StructRow *s = &g->structs[e->struct_idx];
            if (e->field_idx - s->field_start >= s->field_count) return 1;
            printf("%s.%s\n", s->name, g->fields[e->field_idx].name);
        } else if (e->struct_idx != INDEX_INVALID_IDX) {
            return 1;
        } else if (e->to_fn < g->function_count) {
            puts(g->funcs[e->to_fn].name);
        } else if (e->to_fn == INDEX_INVALID_IDX) {
            printf("?%s\n", e->target_name);
        } else return 1;
    }
    return 0;
}

static int events(MarshalHandleHeader *h) {
    MarshalAccessReturnCode rc;
    uint32_t version = marshal_uint32_root_get(h, "version", 0, &rc);
    if (rc != MARSHAL_ARC_SUCCESS || version != 1) return 1;
    uint32_t count = marshal_uint32_root_get(h, "event_count", 0, &rc);
    if (rc != MARSHAL_ARC_SUCCESS) return 1;
    if (!count) return 0;
    MarshalAllocationID id = marshal_pointer_root_get(h, "events", &rc);
    if (rc != MARSHAL_ARC_SUCCESS || !id) return 1;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t kind = marshal_uint32_index_get(h, id, i, "kind", 0, &rc);
        if (rc != MARSHAL_ARC_SUCCESS) return 1;
        printf("%u %s ", kind, marshal_text_index_get(h, id, i, "sid", "", &rc));
        if (rc != MARSHAL_ARC_SUCCESS) return 1;
        puts(marshal_text_index_get(h, id, i, "detail", "", &rc));
        if (rc != MARSHAL_ARC_SUCCESS) return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--diff")) {
        MarshalHandleHeader *h = marshal_handle_read_file(argv[2], 0, MARSHAL_VL_VERIFY);
        if (!h) return 1;
        int status = events(h);
        marshal_handle_free(h);
        return status;
    }
    if (argc != 2) return 2;
    CodebaseIndex g;
    char err[256];
    if (!core_load_index(argv[1], &g, err, sizeof(err))) {
        fprintf(stderr, "%s: %s\n", argv[1], err);
        return 1;
    }
    int status = graph(&g);
    core_free(&g);
    return status;
}
