#ifndef MANAGERC_SCHEMA_H
#define MANAGERC_SCHEMA_H

/*
 * codebase_index.marshal schema — the contract between `introspect`
 * (writer) and `viewer` / `diff_contracts` (readers).
 *
 * The schema is expressed as C-like text for marshal_parser_from_c_code()
 * (the same mechanism FastC uses for AppState/FrameInput schemas in
 * host/input_schema.h). Root struct: CodebaseIndex.
 *
 * Conventions:
 * - Strings are fixed TEXT buffers in the schema (vector = buffer size);
 *   `marshal_text_*_set/get` copies in/out. Buffers are sized generously
 *   (paths 512, symbols 256, type spellings 128, evidence lines 1024).
 * - Counts are explicit uint32 fields; arrays are allocated with
 *   marshal_allocation_allocate() and indexed with marshal_*_index_*.
 * - v2 adds Louvain subsystems: `clusters` rows (cid, name, file_count,
 *   internal/external weight, modularity) and a `cluster` field on every
 *   FileRow (INDEX_INVALID_IDX when unclustered / v1 files). The viewer
 *   groups L1 hulls and L2 wells by cluster, not by file.
 * - Allocations: `files`, `structs`, `fields`, `functions`, `edges`,
 *   `sources`, `clusters` are arrays of the row structs below, hung off the root by
 *   POINTER_NUMBER members (declared `uint32 *` in the schema text —
 *   marshal_parser_from_c_code maps C pointers to POINTER_NUMBER).
 *   `sources` are per-function port-row lines; keep them sorted by
 *   (fn_idx, line) inside each function's range.
 * - Stable Symbol IDs (design doc §3) are stored as text `sid` on each
 *   row: `file:<path>`, `struct:<Name>`, `field:<Struct>.<field>`,
 *   `fn:<name>`, `edge:<srcSid>-><dstSid>:<kind>`.
 * - Kind enums are uint32 slots with values below (marshal_enum_slot_*);
 *   the viewer maps them to labels. Keep these in sync with core.c.
 *
 * Enum slot values:
 *   EdgeKind:   CALL=0 READ=1 MUTATE=2 INIT=3 DESTROY=4 OUT=5
 *               CALLBACK=6 INDIRECT=7
 *   FuncKind:   FUNC=0
 *   SourceKind: PARAM=0 READ=1 WRITE=2 CALL=3 RETURN=4 ASSERT=5
 *               BRANCH=6 LOOP=7 OTHER=8 FIELDWRITE=9
 */

/* Field kinds stay in sync with FieldRow.kind below. */

/* ---- Row structs (ParseText renders these verbatim) ---- */

#define INDEX_SCHEMA_TEXT \
"typedef struct {\n" \
"  uint32 version;\n" \
"  uint32 file_count;\n" \
"  uint32 struct_count;\n" \
"  uint32 field_count;\n" \
"  uint32 function_count;\n" \
"  uint32 edge_count;\n" \
"  uint32 source_count;\n" \
"  uint32 cluster_count;\n" \
"  uint32 *files;\n" \
"  uint32 *structs;\n" \
"  uint32 *fields;\n" \
"  uint32 *functions;\n" \
"  uint32 *edges;\n" \
"  uint32 *sources;\n" \
"  uint32 *clusters;\n" \
"  uint32 generated_at;\n" \
"} CodebaseIndex;\n" \
"typedef struct {\n" \
"  char sid[256];\n" \
"  char path[512];\n" \
"  uint32 is_header;\n" \
"  uint32 tu_count;\n" \
"  uint32 cluster;\n" \
"} FileRow;\n" \
"typedef struct {\n" \
"  char sid[256];\n" \
"  char name[128];\n" \
"  char file_sid[256];\n" \
"  uint32 file_idx;\n" \
"  uint32 line;\n" \
"  uint32 col;\n" \
"  uint32 is_public;\n" \
"  uint32 is_opaque;\n" \
"  uint32 size_bytes;\n" \
"  uint32 align_bytes;\n" \
"  uint32 field_count;\n" \
"  uint32 field_start;\n" \
"} StructRow;\n" \
"typedef struct {\n" \
"  char sid[256];\n" \
"  char name[128];\n" \
"  char type_spelling[128];\n" \
"  uint32 offset;\n" \
"  uint32 size_bytes;\n" \
"  uint32 is_bitfield;\n" \
"  uint32 bitfield_width;\n" \
"} FieldRow;\n" \
"typedef struct {\n" \
"  char sid[256];\n" \
"  char name[128];\n" \
"  char file_sid[256];\n" \
"  uint32 file_idx;\n" \
"  uint32 line;\n" \
"  uint32 col;\n" \
"  uint32 end_line;\n" \
"  uint32 is_public;\n" \
"  uint32 is_static;\n" \
"  uint32 is_definition;\n" \
"  char return_spelling[128];\n" \
"  char signature[512];\n" \
"  uint32 src_start;\n" \
"  uint32 src_count;\n" \
"} FuncRow;\n" \
"typedef struct {\n" \
"  char sid[256];\n" \
"  uint32 kind;\n" \
"  uint32 from_fn;\n" \
"  uint32 to_fn;\n" \
"  uint32 struct_idx;\n" \
"  uint32 field_idx;\n" \
"  uint32 line;\n" \
"  uint32 col;\n" \
"  char target_name[128];\n" \
"} EdgeRow;\n" \
"typedef struct {\n" \
"  char sid[256];\n" \
"  uint32 fn_idx;\n" \
"  uint32 kind;\n" \
"  uint32 line;\n" \
"  uint32 col;\n" \
"  uint32 in_loop;\n" \
"  uint32 in_branch;\n" \
"  uint32 grouped_count;\n" \
"  char text[1024];\n" \
"} SourceRow;\n" \
"typedef struct {\n" \
"  char sid[256];\n" \
"  char name[128];\n" \
"  uint32 file_count;\n" \
"  uint32 internal_weight;\n" \
"  uint32 external_weight;\n" \
"  uint32 modularity_x1000;\n" \
"} ClusterRow;\n"

/* ---- C-side twins (must match INDEX_SCHEMA_TEXT field-for-field) ---- */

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
