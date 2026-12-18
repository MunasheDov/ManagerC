#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"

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

static void write_raw(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    CHECK(n == 0 || fwrite(data, 1, n, f) == n);
    CHECK(fclose(f) == 0);
}

int main(int argc, char **argv) {
    CHECK(argc == 3);
    CodebaseIndex full;
    compare(argv[1], &full);
    CHECK(full.function_count && full.source_count && full.sources);
    core_free(&full);

    char path[4096], bad[4096];
    CHECK(snprintf(path, sizeof path, "%s/contract.mcidx", argv[2]) < (int)sizeof path);
    CHECK(snprintf(bad, sizeof bad, "%s/contract.bad", argv[2]) < (int)sizeof bad);

    /* Empty index round-trip */
    CodebaseIndex empty = {0};
    CHECK(core_write_index(path, &empty, err, sizeof err));
    compare(path, &full);
    CHECK(!full.file_count && !full.function_count && !full.source_count);
    core_free(&full);

    /* Full-width strings + atomic replace while previous file is mmapped */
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
    CHECK(!strcmp(full.files[0].path, file.path));
    CHECK(!strcmp(full.funcs[0].signature, fn.signature));
    CHECK(!strcmp(full.sources[0].text, src.text));
    core_free(&full);

    /* Corruption / fuzz resistance checks */
    McMappedFile raw;
    CHECK(mc_mmap_open(path, &raw) && raw.size > 192);
    unsigned char *mut = malloc(raw.size);
    CHECK(mut);

    /* 1. Truncated header */
    write_raw(bad, raw.data, 64);
    rejected(bad);

    /* 2. Bad magic */
    memcpy(mut, raw.data, raw.size);
    mut[0] = 'X';
    write_raw(bad, mut, raw.size);
    rejected(bad);

    /* 3. Unsupported version */
    memcpy(mut, raw.data, raw.size);
    mut[8] = 99;
    write_raw(bad, mut, raw.size);
    rejected(bad);

    /* 4. Inflated file_count mismatching table section size */
    memcpy(mut, raw.data, raw.size);
    mut[16] = 2;
    write_raw(bad, mut, raw.size);
    rejected(bad);

    /* 5. Truncated payload */
    write_raw(bad, raw.data, raw.size - 1);
    rejected(bad);

    free(mut);
    mc_mmap_close(&raw);

    /* Pins round-trip */
    PinRow pin = {.sid = "fn:test", .x_bits = 0x42280000u, .y_bits = 0x42c80000u,
                  .pos_pinned = 1, .tray_pinned = 1, .is_sync = 0};
    CHECK(core_write_pins(bad, &pin, 1));
    PinRow *loaded_pins = NULL;
    uint32_t npins = 0;
    CHECK(core_load_pins(bad, &loaded_pins, &npins) && npins == 1);
    CHECK(!memcmp(&pin, &loaded_pins[0], sizeof pin));
    free(loaded_pins);

    CHECK(remove(bad) == 0);
    rejected(bad);
    CHECK(remove(path) == 0);
    puts("index_contract: MCIDX + MCPIN round-trip & corruption checks OK");
    return 0;
}
