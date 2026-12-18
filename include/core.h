#ifndef MANAGERC_CORE_H
#define MANAGERC_CORE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "schema.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Owned tables with inline strings. Release all rows with core_free. */
typedef struct {
    FileRow    *files;     uint32_t file_count;
    StructRow  *structs;   uint32_t struct_count;
    FieldRow   *fields;    uint32_t field_count;
    FuncRow    *funcs;     uint32_t function_count;
    EdgeRow    *edges;     uint32_t edge_count;
    SourceRow  *sources;   uint32_t source_count;
    ClusterRow *clusters;  uint32_t cluster_count;
    uint32_t    generated_at;
} CodebaseIndex;

/* Load + verify a .mcidx index. Returns 1 on success. On failure
   returns 0 and (if errmsg non-NULL) writes a short message. */
int core_load_index(const char *path, CodebaseIndex *out, char *errmsg, size_t ecap);

/** Load only the graph. No source table; function source ranges are zero. */
int core_load_graph(const char *path, CodebaseIndex *out, char *errmsg, size_t ecap);

/* Write an in-memory index to `path` atomically. Returns 1 on success. */
int core_write_index(const char *path, const CodebaseIndex *idx, char *errmsg, size_t ecap);

/* ---- Structural diff (.mcdiff) & Pins (.mcpin) binary I/O ---- */

int core_write_diff(const char *path, const DiffEvent *events, uint32_t count,
                    char *errmsg, size_t ecap);
int core_load_diff(const char *path, DiffEvent **out_events, uint32_t *out_count,
                   char *errmsg, size_t ecap);

int core_write_pins(const char *path, const PinRow *pins, uint32_t count);
int core_load_pins(const char *path, PinRow **out_pins, uint32_t *out_count);

/* ---- Shared project directory & extension classification ---- */

/* Returns 1 if directory `name` should be skipped during recursive scans. */
int mc_skip_scan_dir(const char *name, int is_unity_root, int has_src_sibling);

/* Classify a file path by extension:
   0 = unsupported, 1 = C/C++ source, 2 = non-C frontend source, 3 = C/C++ header. */
int mc_classify_src_ext(const char *path);

/* ---- Lookup helpers & labels ---- */

uint32_t core_file_cluster(const CodebaseIndex *idx, uint32_t file_idx);
uint32_t core_find_func(const CodebaseIndex *idx, const char *name);
uint32_t core_find_struct(const CodebaseIndex *idx, const char *name);
uint32_t core_find_field(const CodebaseIndex *idx, const char *name, uint32_t struct_idx);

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

long core_pack_prompt(const CodebaseIndex *idx, const Annotation *annots, int n_annots,
                      char *out_buf, size_t out_cap);
long core_estimate_tokens(const char *text);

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

int  mc_mmap_open(const char *path, McMappedFile *out);
void mc_mmap_close(McMappedFile *mf);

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
