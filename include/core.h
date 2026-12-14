#ifndef MANAGERC_CORE_H
#define MANAGERC_CORE_H

#include <stddef.h>
#include <stdint.h>
#include "schema.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * In-memory, Marshall-free view of a codebase_index.marshal file.
 * core_load() unpacks a .marshal index into plain C arrays (the viewer
 * and diff_contracts work on these); core_write_* marshals back out.
 * All strings are owned copies (strdup'd), freed by core_free().
 */

typedef struct {
    FileRow   *files;      uint32_t file_count;
    StructRow *structs;    uint32_t struct_count;
    FieldRow  *fields;     uint32_t field_count;
    FuncRow   *funcs;      uint32_t function_count;
    EdgeRow   *edges;      uint32_t edge_count;
    SourceRow *sources;    uint32_t source_count;
    ClusterRow *clusters;  uint32_t cluster_count; /* v2; 0 for v1 files */
    uint32_t   generated_at;
} CodebaseIndex;

/* Load + verify a .marshal index. Returns 1 on success. On failure
   returns 0 and (if errmsg non-NULL) writes a short message. */
int core_load_index(const char *path, CodebaseIndex *out, char *errmsg, size_t ecap);

/* Write an in-memory index to `path` as .marshal. Returns 1 on success. */
int core_write_index(const char *path, const CodebaseIndex *idx, char *errmsg, size_t ecap);

/* ---- Clustering helpers (Louvain results live in the index) ---- */

/* Cluster id for a file row (INDEX_INVALID_IDX if unclustered/v1). */
uint32_t core_file_cluster(const CodebaseIndex *idx, uint32_t file_idx);

/* Find a function row by name (first match). INDEX_INVALID_IDX if none. */
uint32_t core_find_func(const CodebaseIndex *idx, const char *name);

/* Find a struct row by name (first match). INDEX_INVALID_IDX if none. */
uint32_t core_find_struct(const CodebaseIndex *idx, const char *name);

/* Find a field row by "Struct.field" sid or plain field name within struct_idx
   (pass INDEX_INVALID_IDX for struct_idx to search all fields by name). */
uint32_t core_find_field(const CodebaseIndex *idx, const char *name, uint32_t struct_idx);

/* Human-readable labels. */
const char *edge_kind_name(uint32_t kind);
const char *source_kind_name(uint32_t kind);

/* Free all owned memory in `idx` and zero it. */
void core_free(CodebaseIndex *idx);

/* ---- Prompt packing (viewer) ---- */

typedef struct {
    uint32_t fn_idx;      /* annotated function, or INDEX_INVALID_IDX */
    uint32_t struct_idx;  /* annotated struct (field annots set field_idx) */
    uint32_t field_idx;
    uint32_t file_idx;    /* annotated file/module, or INDEX_INVALID_IDX */
    uint32_t line_start;  /* optional exact line range start (0 = whole symbol) */
    uint32_t line_end;    /* optional exact line range end (0 = whole symbol) */
    int32_t  edge_idx;    /* annotated edge, -1 = none */
    char     note[512];   /* user note, may be "" */
    int      level;       /* 0=signature 1=port skeleton 2=full body */
} Annotation;

/* Build a deduplicated Markdown prompt from `annots` and copy it to the
   system clipboard (xclip/wl-copy/xsel fallback: attempts in order).
   Returns number of characters generated (prompt length), or -1 on error.
   The prompt is also returned via out_buf (truncated to out_cap-1). */
long core_pack_prompt(const CodebaseIndex *idx, const Annotation *annots, int n_annots,
                      char *out_buf, size_t out_cap);

/* Estimate tokens as chars/4 (design doc §5 live counter). */
long core_estimate_tokens(const char *text);

/* Copy `text` to the system clipboard. Returns 1 on success. */
int core_clipboard_copy(const char *text);

#ifdef __cplusplus
}
#endif

#endif /* MANAGERC_CORE_H */
