/* mc_dump — human-readable dump of a codebase_index.marshal.
 * Usage: mc_dump <index.marshal> [--grep TEXT] [--fn NAME]
 * Used by `make test` and handy for headless audits (design doc §"Inspectable"). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"
#include "mc_cli.h"

int mc_dump_main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: mc_dump <index.marshal> [--grep TEXT] [--fn NAME]\n");
        return 2;
    }
    const char *path = argv[1];
    const char *grep = NULL, *fnname = NULL;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--grep") && i + 1 < argc) grep = argv[++i];
        else if (!strcmp(argv[i], "--fn")) {
            if (++i == argc) {
                fprintf(stderr, "mc_dump: --fn requires a name\n");
                return 2;
            }
            fnname = argv[i];
        }
    }
    CodebaseIndex idx;
    char err[256];
    if (!core_load_index(path, &idx, err, sizeof(err))) {
        fprintf(stderr, "mc_dump: %s\n", err[0] ? err : "load failed");
        return 1;
    }
    printf("index: %s  generated_at=%u (~%ld tokens if packed 1:1)\n",
           path, idx.generated_at, (long)((idx.file_count + idx.struct_count + idx.field_count +
           idx.function_count + idx.edge_count + idx.source_count) * 8));
    printf("%u files, %u structs, %u fields, %u functions, %u edges, %u source rows\n\n",
           idx.file_count, idx.struct_count, idx.field_count,
           idx.function_count, idx.edge_count, idx.source_count);

    if (fnname) {
        uint32_t fi = core_find_func(&idx, fnname);
        if (fi == INDEX_INVALID_IDX) {
            fprintf(stderr, "mc_dump: no function %s\n", fnname);
            core_free(&idx);
            return 1;
        }
        const FuncRow *f = &idx.funcs[fi];
        printf("fn %s\n  sig: %s\n  file: %s:%u-%u public=%u static=%u def=%u\n",
               f->name, f->signature, f->file_sid, f->line, f->end_line,
               f->is_public, f->is_static, f->is_definition);
        printf("  port rows (%u):\n", f->src_count);
        for (uint32_t k = 0; k < f->src_count; k++) {
            uint32_t si = f->src_start + k;
            if (si >= idx.source_count) break;
            const SourceRow *s = &idx.sources[si];
            printf("    %s%u: [%s] %s%s\n",
                   s->in_loop ? "↻ " : (s->in_branch ? "? " : ""),
                   s->line, source_kind_name(s->kind), s->text,
                   s->grouped_count > 1 ? " (grouped)" : "");
        }
        printf("  edges:\n");
        for (uint32_t e = 0; e < idx.edge_count; e++) {
            const EdgeRow *ed = &idx.edges[e];
            if (ed->from_fn != fi) continue;
            printf("    %-8s line %u target=%s", edge_kind_name(ed->kind), ed->line, ed->target_name);
            if (ed->field_idx != INDEX_INVALID_IDX && ed->field_idx < idx.field_count)
                printf(" field=%s", idx.fields[ed->field_idx].sid);
            printf("\n");
        }
        core_free(&idx);
        return 0;
    }

    printf("== structs ==\n");
    for (uint32_t i = 0; i < idx.struct_count; i++) {
        const StructRow *s = &idx.structs[i];
        printf("%s (%s) %uB align %u pub=%u opaque=%u fields=%u\n",
               s->sid, s->file_sid, s->size_bytes, s->align_bytes,
               s->is_public, s->is_opaque, s->field_count);
        for (uint32_t k = 0; k < s->field_count; k++) {
            uint32_t fi = s->field_start + k;
            if (fi >= idx.field_count) break;
            const FieldRow *f = &idx.fields[fi];
            printf("  +%-4u %-28s %s\n", f->offset, f->name, f->type_spelling);
        }
    }
    printf("\n== functions ==\n");
    for (uint32_t i = 0; i < idx.function_count; i++) {
        const FuncRow *f = &idx.funcs[i];
        printf("%s%s %s  (%s:%u) pub=%u static=%u def=%u src=%u\n",
               f->is_static ? "static " : "", f->name, f->signature, f->file_sid, f->line,
               f->is_public, f->is_static, f->is_definition, f->src_count);
    }
    printf("\n== edges ==\n");
    for (uint32_t i = 0; i < idx.edge_count; i++) {
        const EdgeRow *e = &idx.edges[i];
        printf("%s", e->sid);
        if (grep && !strstr(e->sid, grep)) continue;
        printf("  kind=%s from=%u to=%u struct=%u field=%u line=%u\n",
               edge_kind_name(e->kind), e->from_fn, e->to_fn, e->struct_idx, e->field_idx, e->line);
    }
    core_free(&idx);
    return 0;
}
