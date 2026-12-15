#include <stdio.h>
#include <stdlib.h>
#include "core.h"
#include "marshal.h"

static char err[256];
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "index_contract:%d: %s: %s\n", __LINE__, #expr, err); \
    exit(1); \
} } while (0)

static void compare(const char *path, CodebaseIndex *full) {
    CodebaseIndex graph;
    CHECK(core_load_index(path, full, err, sizeof err));
    CHECK(core_load_graph(path, &graph, err, sizeof err));
    CHECK(!graph.sources && !graph.source_count);
    CHECK(full->generated_at == graph.generated_at);
#define SAME(rows, count) do { \
    CHECK(full->count == graph.count); \
    if (graph.count) CHECK(!memcmp(full->rows, graph.rows, graph.count * sizeof *graph.rows)); \
} while (0)
    SAME(files, file_count);
    SAME(structs, struct_count);
    SAME(fields, field_count);
    SAME(edges, edge_count);
    SAME(clusters, cluster_count);
#undef SAME
    CHECK(full->function_count == graph.function_count);
    for (uint32_t i = 0; i < graph.function_count; i++) {
        FuncRow expected = full->funcs[i];
        expected.src_start = expected.src_count = 0;
        CHECK(!memcmp(&expected, &graph.funcs[i], sizeof expected));
    }
    if (graph.function_count) {
        Annotation a = {.fn_idx = 0, .struct_idx = INDEX_INVALID_IDX,
                        .field_idx = INDEX_INVALID_IDX, .file_idx = INDEX_INVALID_IDX,
                        .edge_idx = -1, .note = "contract"};
        char x[4096], y[4096];
        long n = core_pack_prompt(full, &a, 1, x, sizeof x);
        CHECK(n > 0 && strstr(x, a.note));
        CHECK(core_pack_prompt(&graph, &a, 1, y, sizeof y) == n && !strcmp(x, y));
    }
    core_free(&graph);
}

static void rejected(const char *path) {
    CodebaseIndex graph = {0};
    err[0] = 0;
    CHECK(!core_load_graph(path, &graph, err, sizeof err) && err[0]);
    core_free(&graph);
    err[0] = 0;
}

int main(int argc, char **argv) {
    CHECK(argc == 3);
    CodebaseIndex full;
    compare(argv[1], &full);
    CHECK(full.function_count && full.source_count && full.sources);
    core_free(&full);

    char path[4096], next[4096];
    CHECK(snprintf(path, sizeof path, "%s/contract.marshal", argv[2]) < (int)sizeof path);
    CHECK(snprintf(next, sizeof next, "%s/contract.new", argv[2]) < (int)sizeof next);
    CodebaseIndex empty = {0};
    CHECK(core_write_index(path, &empty, err, sizeof err));
    compare(path, &full);
    CHECK(!full.file_count && !full.function_count && !full.source_count);
    core_free(&full);

    FileRow file = {.sid = "file:test", .cluster = INDEX_INVALID_IDX};
    FuncRow fn = {.sid = "fn:test", .name = "test", .file_sid = "file:test", .src_count = 1};
    SourceRow src = {.sid = "src:test"};
    memset(file.path, 'p', sizeof file.path - 1);
    memset(fn.signature, 's', sizeof fn.signature - 1);
    memset(src.text, 't', sizeof src.text - 1);
    CodebaseIndex sample = {.files = &file, .file_count = 1, .funcs = &fn,
        .function_count = 1, .sources = &src, .source_count = 1, .generated_at = 42};
    McMappedFile old;
    CHECK(mc_mmap_open(path, &old) && old.size);
    char *snapshot = malloc(old.size);
    CHECK(snapshot);
    memcpy(snapshot, old.data, old.size);
    CHECK(core_write_index(path, &sample, err, sizeof err));
    compare(path, &full);
    CHECK(!memcmp(old.data, snapshot, old.size));
    free(snapshot);
    mc_mmap_close(&old);
    CHECK(full.file_count == 1 && full.function_count == 1 && full.source_count == 1);
    CHECK(!strncmp(full.files[0].path, file.path, 255));
    CHECK(!strncmp(full.funcs[0].signature, fn.signature, 255));
    CHECK(!strncmp(full.sources[0].text, src.text, 255));
    core_free(&full);

    /* Exercise v1 defaults, then a valid Marshall file with an inflated count. */
    MarshalHandleHeader *h = marshal_handle_read_file(path, 0, MARSHAL_VL_VERIFY);
    CHECK(h);
    MarshalAccessReturnCode rc;
    MarshalAllocationID files = marshal_pointer_root_get(h, "files", &rc);
    CHECK(rc == MARSHAL_ARC_SUCCESS);
    MarshalTypeID type;
    size_t bytes, width, offset;
    CHECK(marshal_allocation_get(h, files, &bytes, &type, NULL, NULL));
    CHECK(marshal_struct_member_lookup_by_name(h, type, "path", NULL, NULL, NULL,
                                               NULL, NULL, NULL, &offset, &width));
    CHECK(offset == 256 && width == bytes && width == marshal_type_sizeof(h, type));
    /* The first row beyond the allocation must fail, not read the next table. */
    marshal_uint32_index_get(h, files, 1, "tu_count", 0, &rc);
    CHECK(rc == MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS);
    marshal_text_index_get(h, files, 1, "path", "", &rc);
    CHECK(rc == MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS);
    CHECK(marshal_uint32_index_set(h, files, 1, "cluster", 7) == MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS);
    CHECK(marshal_text_index_set(h, files, 1, "path", "bad") == MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS);
    CHECK(marshal_uint32_index_set(h, files, 0, "cluster", 7) == MARSHAL_ARC_SUCCESS);
    CHECK(marshal_uint32_root_set(h, "version", 1) == MARSHAL_ARC_SUCCESS);
    CHECK(marshal_handle_write_to_file(h, next));
    compare(next, &full);
    CHECK(!full.cluster_count && full.file_count == 1 && full.files[0].cluster == INDEX_INVALID_IDX);
    core_free(&full);
    CHECK(marshal_uint32_root_set(h, "file_count", 2) == MARSHAL_ARC_SUCCESS);
    CHECK(marshal_handle_write_to_file(h, next));
    marshal_handle_free(h);
    rejected(next);
    CHECK(remove(next) == 0);
    rejected(next);
    CHECK(remove(path) == 0);
    return 0;
}
