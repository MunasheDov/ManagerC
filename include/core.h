#ifndef MANAGERC_CORE_H
#define MANAGERC_CORE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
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

/* ---- Unified read-only mmap file loader (zero-copy, shared by introspect/frontends/viewer) ---- */

typedef struct {
    const char *data;   /* read-only mmap'd bytes (NOT NUL-terminated!) */
    size_t      size;   /* exact file size in bytes */
    int         is_mmap;/* 1 if munmap() required on close, 0 for empty file */
} McMappedFile;

typedef struct {
    const char *ptr;    /* slice pointing directly into McMappedFile.data (zero strdup) */
    uint32_t    len;    /* line length excluding trailing \r\n */
} McLineView;

typedef struct {
    McMappedFile map;
    McLineView  *lines; /* single contiguous line-slice array */
    uint32_t     nlines;
} McMappedLines;

/* Map a regular file read-only (PROT_READ, MAP_PRIVATE). Returns 1 on success, 0 on error. */
int  mc_mmap_open(const char *path, McMappedFile *out);
void mc_mmap_close(McMappedFile *mf);

/* Map a regular file read-only and index all line slices via memchr. Returns 1 on success, 0 on error. */
int  mc_mmap_open_lines(const char *path, McMappedLines *out);
void mc_mmap_close_lines(McMappedLines *ml);

/* Zero-allocation line iterator over [cursor, end). Returns 1 if a line was yielded, 0 at EOF. */
static inline int mc_next_line(const char **cursor, const char *end,
                               const char **out_ptr, uint32_t *out_len) {
    const char *p = *cursor;
    if (!p || p >= end) return 0;
    const char *nl = (const char *)memchr(p, '\n', (size_t)(end - p));
    const char *line_end = nl ? nl : end;
    *cursor = nl ? (nl + 1) : end;
    while (line_end > p && line_end[-1] == '\r') line_end--;
    *out_ptr = p;
    *out_len = (uint32_t)(line_end - p);
    return 1;
}

static inline size_t mc_line_copy(McLineView lv, char *dst, size_t cap) {
    if (!dst || cap == 0) return 0;
    size_t n = lv.len;
    if (n >= cap) n = cap - 1;
    if (n > 0 && lv.ptr) memcpy(dst, lv.ptr, n);
    dst[n] = '\0';
    return n;
}

#ifdef __cplusplus
}
#endif

#endif /* MANAGERC_CORE_H */
