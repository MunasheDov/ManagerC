#ifndef MANAGERC_SCHEMA_H
#define MANAGERC_SCHEMA_H

/*
 * codebase_index.marshal schema — the contract between `introspect`
 * (writer) and `viewer` / `diff_contracts` (readers).
 *
 * The on-disk Marshall schema is constructed programmatically in
 * src/core.c (core_write_index) to match these C-side row structs.
 *
 * Conventions:
 * - Strings are fixed TEXT buffers in Marshall (currently capped at 256
 *   bytes in the Marshall build; C-side structs keep room for more).
 * - Counts are explicit uint32 fields; arrays are allocated with
 *   marshal_allocation_allocate() and indexed with marshal_*_index_*.
 * - v2 adds Louvain subsystems: `clusters` rows and a `cluster` field on
 *   every FileRow (INDEX_INVALID_IDX when unclustered / v1 files).
 * - Stable Symbol IDs (design doc §3) are stored as text `sid` on each
 *   row: `file:<path>`, `struct:<Name>`, `field:<Struct>.<field>`,
 *   `fn:<name>`, `edge:<srcSid>-><dstSid>:<kind>`.
 *
 * Enum slot values:
 *   EdgeKind:   CALL=0 READ=1 MUTATE=2 INIT=3 DESTROY=4 OUT=5
 *               CALLBACK=6 INDIRECT=7
 *   SourceKind: PARAM=0 READ=1 WRITE=2 CALL=3 RETURN=4 ASSERT=5
 *               BRANCH=6 LOOP=7 OTHER=8 FIELDWRITE=9
 */

/* ---- C-side row structs (must match core.c Marshall layout) ---- */

typedef struct {
    char sid[256];
    char path[512];
    uint32_t is_header;
    uint32_t tu_count;
    uint32_t cluster; /* v2: Louvain cluster id, or INDEX_INVALID_IDX */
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

#define INDEX_VERSION 2u
#define INDEX_VERSION_MIN 1u
#define INDEX_INVALID_IDX 0xFFFFFFFFu

#endif /* MANAGERC_SCHEMA_H */
