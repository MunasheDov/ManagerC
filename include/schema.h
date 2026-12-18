#ifndef MANAGERC_SCHEMA_H
#define MANAGERC_SCHEMA_H

#include <stdint.h>

/*
 * Native codebase index schema — contract between the indexer (`--introspect`)
 * and readers (`ManagerC`, `--dump`, `--diff-contracts`).
 *
 * On-disk format (MCIDX v3, implemented in src/core.c):
 * - Fixed little-endian header with magic "MCIDX\0\0\0", version, timestamp,
 *   row counts, and 9 section descriptors (7 row tables + graph string pool +
 *   source string pool).
 * - Selective loading (`core_load_graph`) reads only sections 0..4, 6, and 7,
 *   never touching the source table or source strings.
 * - Stable Symbol IDs: `file:<path>`, `struct:<Name>`,
 *   `field:<Struct>.<field>`, `fn:<name>`, `edge:<srcSid>-><dstSid>:<kind>`.
 *
 * Enum slot values:
 *   EdgeKind:   CALL=0 READ=1 MUTATE=2 INIT=3 DESTROY=4 OUT=5
 *               CALLBACK=6 INDIRECT=7
 *   SourceKind: PARAM=0 READ=1 WRITE=2 CALL=3 RETURN=4 ASSERT=5
 *               BRANCH=6 LOOP=7 OTHER=8 FIELDWRITE=9
 */

typedef struct {
    char sid[256];
    char path[512];
    uint32_t is_header;
    uint32_t tu_count;
    uint32_t cluster; /* Louvain cluster id, or INDEX_INVALID_IDX */
} FileRow;

typedef struct {
    char sid[256];
    char name[128];
    char file_sid[256];
    uint32_t file_idx;
    uint32_t line;
    uint32_t col;
    uint32_t is_public;
    uint32_t is_opaque;
    uint32_t size_bytes;
    uint32_t align_bytes;
    uint32_t field_count;
    uint32_t field_start;
} StructRow;

typedef struct {
    char sid[256];
    char name[128];
    char type_spelling[128];
    uint32_t offset;
    uint32_t size_bytes;
    uint32_t is_bitfield;
    uint32_t bitfield_width;
} FieldRow;

typedef struct {
    char sid[256];
    char name[128];
    char file_sid[256];
    uint32_t file_idx;
    uint32_t line;
    uint32_t col;
    uint32_t end_line;
    uint32_t is_public;
    uint32_t is_static;
    uint32_t is_definition;
    char return_spelling[128];
    char signature[512];
    uint32_t src_start;
    uint32_t src_count;
} FuncRow;

typedef struct {
    char sid[256];
    uint32_t kind;
    uint32_t from_fn;
    uint32_t to_fn;
    uint32_t struct_idx;
    uint32_t field_idx;
    uint32_t line;
    uint32_t col;
    char target_name[128];
} EdgeRow;

typedef struct {
    char sid[256];
    char name[128];
    uint32_t file_count;
    uint32_t internal_weight;
    uint32_t external_weight;
    uint32_t modularity_x1000;
} ClusterRow;

typedef struct {
    char sid[256];
    uint32_t fn_idx;
    uint32_t kind;
    uint32_t line;
    uint32_t col;
    uint32_t in_loop;
    uint32_t in_branch;
    uint32_t grouped_count;
    char text[1024];
} SourceRow;

typedef struct {
    uint32_t kind;
    char sid[256];
    char detail[256];
} DiffEvent;

typedef struct {
    char sid[256];
    uint32_t x_bits;
    uint32_t y_bits;
    uint32_t pos_pinned;
    uint32_t tray_pinned;
    uint32_t is_sync;
} PinRow;

/* EdgeRow.kind values */
enum {
    EDGE_CALL = 0,
    EDGE_READ = 1,
    EDGE_MUTATE = 2,
    EDGE_INIT = 3,
    EDGE_DESTROY = 4,
    EDGE_OUT = 5,
    EDGE_CALLBACK = 6,
    EDGE_INDIRECT = 7
};

/* SourceRow.kind values */
enum {
    SRC_PARAM = 0,
    SRC_READ = 1,
    SRC_WRITE = 2,
    SRC_CALL = 3,
    SRC_RETURN = 4,
    SRC_ASSERT = 5,
    SRC_BRANCH = 6,
    SRC_LOOP = 7,
    SRC_OTHER = 8,
    SRC_FIELDWRITE = 9
};

#define INDEX_VERSION 3u
#define INDEX_INVALID_IDX 0xFFFFFFFFu

#endif /* MANAGERC_SCHEMA_H */
