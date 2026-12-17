#ifndef MANAGERC_FRONTEND_H
#define MANAGERC_FRONTEND_H

#include <stdint.h>
#include "schema.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Language-agnostic IR builder interface implemented by introspect.c.
 * Any language frontend (libclang C/C++, Assembly, Python, Rust, etc.)
 * emits files, structs/fields, functions, and edges through this table
 * into the shared CodebaseIndex / .marshal pipeline.
 */
typedef struct IRBuilder {
    void *ctx;

    uint32_t (*add_file)(void *ctx, const char *abs_path, const char *rel_sid, int is_header);

    uint32_t (*add_struct)(void *ctx, const char *name, uint32_t file_idx,
                           const char *file_sid, uint32_t line,
                           uint32_t size_bytes, uint32_t align_bytes, int is_public);

    uint32_t (*add_field)(void *ctx, uint32_t struct_idx, const char *name,
                          const char *type_spelling, uint32_t offset, uint32_t size_bytes);

    uint32_t (*add_func)(void *ctx, const char *name, uint32_t file_idx,
                         const char *file_sid, uint32_t line, uint32_t end_line,
                         const char *signature, int is_public, int is_static);

    void (*add_edge)(void *ctx, uint32_t kind, uint32_t from_fn, uint32_t to_fn,
                     uint32_t struct_idx, uint32_t field_idx,
                     uint32_t line, const char *target_name);

    uint32_t (*find_func)(void *ctx, const char *name);
    int      (*find_field)(void *ctx, const char *field_name, uint32_t *out_struct_idx, uint32_t *out_field_idx);
} IRBuilder;

typedef struct LangFrontend {
    const char *name;
    int (*matches_path)(const char *path);
    int (*index_files)(const IRBuilder *ir, const char **files, uint32_t nfiles, const char *src_root);
} LangFrontend;

extern const LangFrontend g_fe_asm;
extern const LangFrontend g_fe_python;
extern const LangFrontend g_fe_csharp;
extern const LangFrontend g_fe_java;

#ifdef __cplusplus
}
#endif

#endif /* MANAGERC_FRONTEND_H */
