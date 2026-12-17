/*
 * core.c — Marshall load/write of codebase_index.marshal + prompt packing.
 * See include/schema.h for the on-disk contract and include/core.h.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#endif
#include "core.h"
#include "marshal.h"

#define CHK(cond, msg) do { if (!(cond)) { if (errmsg && ecap) snprintf(errmsg, ecap, "%s", (msg)); goto fail; } } while (0)
#define CHKRC(rc, msg) do { MarshalAccessReturnCode _rc = (rc); if (_rc != MARSHAL_ARC_SUCCESS && _rc != MARSHAL_ARC_SUCCESS_CREATED) { if (errmsg && ecap) snprintf(errmsg, ecap, "%s (marshal rc=%d)", (msg), (int)_rc); goto fail; } } while (0)
#define SET_TEXT(h, id, idx, field, val) CHKRC(marshal_text_index_set((h), (id), (idx), (char *)(field), (char *)(val)), field)

/** v1/v2 store only uint32 scalars and fixed text. Share the wire widths
 * between the writer and reader; native text buffers can be wider. */
typedef struct {
    char *name;
    size_t offset, capacity;
    uint32_t vector;
} Column;
#define COL(T, field, n) {#field, offsetof(T, field), sizeof(((T *)0)->field), n}
#define COLUMNS(k) k##_cols, (sizeof k##_cols / sizeof *k##_cols)
static const Column file_cols[] = {
    COL(FileRow, sid, 256),
    COL(FileRow, path, 256),
    COL(FileRow, is_header, 1),
    COL(FileRow, tu_count, 1),
    COL(FileRow, cluster, 1),
};
static const Column struct_cols[] = {
    COL(StructRow, sid, 256),
    COL(StructRow, name, 128),
    COL(StructRow, file_sid, 256),
    COL(StructRow, file_idx, 1),
    COL(StructRow, line, 1),
    COL(StructRow, col, 1),
    COL(StructRow, is_public, 1),
    COL(StructRow, is_opaque, 1),
    COL(StructRow, size_bytes, 1),
    COL(StructRow, align_bytes, 1),
    COL(StructRow, field_count, 1),
    COL(StructRow, field_start, 1),
};
static const Column field_cols[] = {
    COL(FieldRow, sid, 256),
    COL(FieldRow, name, 128),
    COL(FieldRow, type_spelling, 128),
    COL(FieldRow, offset, 1),
    COL(FieldRow, size_bytes, 1),
    COL(FieldRow, is_bitfield, 1),
    COL(FieldRow, bitfield_width, 1),
};
static const Column func_cols[] = {
    COL(FuncRow, sid, 256),
    COL(FuncRow, name, 128),
    COL(FuncRow, file_sid, 256),
    COL(FuncRow, file_idx, 1),
    COL(FuncRow, line, 1),
    COL(FuncRow, col, 1),
    COL(FuncRow, end_line, 1),
    COL(FuncRow, is_public, 1),
    COL(FuncRow, is_static, 1),
    COL(FuncRow, is_definition, 1),
    COL(FuncRow, return_spelling, 128),
    COL(FuncRow, signature, 256),
    COL(FuncRow, src_start, 1),
    COL(FuncRow, src_count, 1),
};
static const Column edge_cols[] = {
    COL(EdgeRow, sid, 256),
    COL(EdgeRow, kind, 1),
    COL(EdgeRow, from_fn, 1),
    COL(EdgeRow, to_fn, 1),
    COL(EdgeRow, struct_idx, 1),
    COL(EdgeRow, field_idx, 1),
    COL(EdgeRow, line, 1),
    COL(EdgeRow, col, 1),
    COL(EdgeRow, target_name, 128),
};
static const Column src_cols[] = {
    COL(SourceRow, sid, 256),
    COL(SourceRow, fn_idx, 1),
    COL(SourceRow, kind, 1),
    COL(SourceRow, line, 1),
    COL(SourceRow, col, 1),
    COL(SourceRow, in_loop, 1),
    COL(SourceRow, in_branch, 1),
    COL(SourceRow, grouped_count, 1),
    COL(SourceRow, text, 256),
};
static const Column cluster_cols[] = {
    COL(ClusterRow, sid, 256),
    COL(ClusterRow, name, 128),
    COL(ClusterRow, file_count, 1),
    COL(ClusterRow, internal_weight, 1),
    COL(ClusterRow, external_weight, 1),
    COL(ClusterRow, modularity_x1000, 1),
};

static MarshalTypeID row_type(MarshalHandleHeader *h, char *name, const Column *cols, size_t n) {
    MarshalStructMember m[16] = {0};
    if (n > sizeof m / sizeof *m) return 0;
    for (size_t j = 0; j < n; j++) {
        m[j].name = cols[j].name;
        m[j].vector = cols[j].vector;
        m[j].type = m[j].vector == 1 ? MARSHAL_TYPE_UINT32 : MARSHAL_TYPE_TEXT;
    }
    return marshal_struct_allocate(h, name, "ManagerC index row", 0, n, m);
}

/** Bind fields once per table. Never cast packed bytes to possibly unaligned C rows. */
static void *read_rows(MarshalHandleHeader *h, char *name, uint32_t count,
                       size_t stride, const Column *cols, size_t n, int bulk) {
    MarshalAccessReturnCode rc;
    MarshalAllocationID id = marshal_pointer_root_get(h, name, &rc);
    if (rc != MARSHAL_ARC_SUCCESS || !id || n > 16) return NULL;
    size_t bytes, offsets[16];
    MarshalTypeID type;
    const uint8 *src = marshal_allocation_get(h, id, &bytes, &type, NULL, NULL);
    if (!src || !MARSHAL_TYPE_IS_STRUCT(type)) return NULL;
    size_t width = marshal_type_sizeof(h, type);
    if (!width || bytes % width || bytes / width != count) return NULL;
    const uint32_t one = 1;
    int direct = bulk && *(const uint8 *)&one && width == stride;
    for (size_t j = 0; j < n; j++) {
        const Column *c = cols + j;
        MarshalTypeID kind;
        uint32_t vector;
        if (!marshal_struct_member_lookup_by_name(h, type, c->name, &kind, NULL, &vector,
                                                 NULL, NULL, NULL, &offsets[j], NULL)) return NULL;
        size_t size = c->vector == 1 ? 4 : c->vector;
        if (kind != (c->vector == 1 ? MARSHAL_TYPE_UINT32 : MARSHAL_TYPE_TEXT) ||
            vector != c->vector || size > c->capacity || size > width || offsets[j] > width - size)
            return NULL;
        if (offsets[j] != c->offset || size != c->capacity) direct = 0;
    }
    uint8 *dst = calloc(count, stride);
    if (!dst) return NULL;
    if (direct) memcpy(dst, src, bytes);
    for (uint32_t i = 0; i < count; i++, src += width) {
        for (size_t j = 0; j < n; j++) {
            const Column *c = cols + j;
            const uint8 *p = src + offsets[j];
            uint8 *q = dst + i * stride + c->offset;
            if (c->vector != 1) {
                const uint8 *end = memchr(p, 0, c->vector);
                if (!end) { free(dst); return NULL; }
                if (!direct) memcpy(q, p, end - p);
            } else if (!direct) {
                uint32_t value = p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
                memcpy(q, &value, sizeof value);
            }
        }
    }
    return dst;
}

/** Keep the map local. Completed indexes own every row even after a file replacement. */
static int load_index(const char *path, CodebaseIndex *out, char *errmsg, size_t ecap, int graph) {
    McMappedFile map = {0};
    MarshalHandleHeader header = {0};
    int ok = 0;
    memset(out, 0, sizeof(*out));
    CHK(mc_mmap_open(path, &map) && map.size, "cannot map marshal file");
    MarshalHandleHeader *h = marshal_handle_create_static(&header, (uint8 *)map.data, map.size, MARSHAL_VL_VERIFY);
    CHK(h, "invalid marshal file");
    MarshalAccessReturnCode rc;
    uint32_t version = marshal_uint32_root_get(h, "version", 0, &rc);
    CHK(rc == MARSHAL_ARC_SUCCESS && version >= INDEX_VERSION_MIN && version <= INDEX_VERSION,
        "bad or unsupported index version");
    out->generated_at = marshal_uint32_root_get(h, "generated_at", 0, &rc);
    CHK(rc == MARSHAL_ARC_SUCCESS, "missing generated_at");
#define LOAD(k, key, rows, count, T) do { \
    out->count = marshal_uint32_root_get(h, #count, 0, &rc); \
    CHK(rc == MARSHAL_ARC_SUCCESS, "missing " #count); \
    if (out->count) { \
        size_t skip = version == 1 && k##_cols == &file_cols[0]; \
        out->rows = read_rows(h, #key, out->count, sizeof(T), COLUMNS(k) - skip, graph); \
        CHK(out->rows, "invalid or unavailable " #key); \
    } \
} while (0)
    LOAD(file, files, files, file_count, FileRow);
    LOAD(struct, structs, structs, struct_count, StructRow);
    LOAD(field, fields, fields, field_count, FieldRow);
    LOAD(func, functions, funcs, function_count, FuncRow);
    LOAD(edge, edges, edges, edge_count, EdgeRow);
    if (!graph) LOAD(src, sources, sources, source_count, SourceRow);
    if (version >= 2) LOAD(cluster, clusters, clusters, cluster_count, ClusterRow);
#undef LOAD
    if (version == 1)
        for (uint32_t i = 0; i < out->file_count; i++) out->files[i].cluster = INDEX_INVALID_IDX;
    if (graph)
        for (uint32_t i = 0; i < out->function_count; i++) out->funcs[i].src_start = out->funcs[i].src_count = 0;
    ok = 1;
fail:
    mc_mmap_close(&map);
    if (!ok) core_free(out);
    return ok;
}

int core_load_graph(const char *path, CodebaseIndex *out, char *errmsg, size_t ecap) {
    return load_index(path, out, errmsg, ecap, 1);
}

int core_load_index(const char *path, CodebaseIndex *out, char *errmsg, size_t ecap) {
    return load_index(path, out, errmsg, ecap, 0);
}

/** Replacing the name rather than truncating the file protects active readers. */
static int publish_index(MarshalHandleHeader *h, const char *path) {
#ifdef _WIN32
    static volatile LONG s_seq = 0;
    LONG seq = InterlockedIncrement(&s_seq);
    size_t n = strlen(path) + 48;
    char *tmp = (char *)malloc(n);
    if (!tmp) return 0;
    snprintf(tmp, n, "%s.%lu.%ld.tmp", path, (unsigned long)GetCurrentProcessId(), (long)seq);
    FILE *f = fopen(tmp, "wb");
    int ok = f && marshal_handle_write_to_handle(h, f);
    if (f && fclose(f) != 0) ok = 0;
    if (ok) {
        ok = 0;
        for (int attempt = 0; attempt < 10; attempt++) {
            if (MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING) != 0) {
                ok = 1;
                break;
            }
            DWORD e = GetLastError();
            if (e != ERROR_SHARING_VIOLATION && e != ERROR_ACCESS_DENIED) break;
            Sleep(50);
        }
    }
    if (!ok) DeleteFileA(tmp);
    free(tmp);
    return ok;
#else
    size_t n = strlen(path) + sizeof ".XXXXXX";
    char *tmp = malloc(n);
    if (!tmp) return 0;
    snprintf(tmp, n, "%s.XXXXXX", path);
    int fd = mkstemp(tmp);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "wb");
    int ok = f && marshal_handle_write_to_handle(h, f);
    if (f) { if (fclose(f)) ok = 0; }
    else if (fd >= 0) close(fd);
    if (ok) ok = rename(tmp, path) == 0;
    if (!ok && fd >= 0) unlink(tmp);
    free(tmp);
    return ok;
#endif
}

int core_write_index(const char *path, const CodebaseIndex *idx, char *errmsg, size_t ecap) {
    MarshalHandleHeader *h = NULL;
    int ok = 0;
    MarshalAllocationID files_id, structs_id, fields_id, funcs_id, edges_id, srcs_id, clusters_id;
    MarshalTypeID t_file, t_struct, t_field, t_func, t_edge, t_src, t_cluster;

    /* Programmatic schema (FastC weather-demo pattern):
       create_root + marshal_struct_allocate + *_root_set_create.
       The C-text parser path caps TEXT vectors at 256 and mis-declares
       pointer members without a typed pointee, so we build the schema
       through the API instead. See include/schema.h. */
    {
        /* Size the handle generously up front: Marshall handles that must
           grow mid-write can fail member adds (observed rc=7 at 1MiB for
           a ~2.4k-edge index). Estimate 4 KiB/row + slack, min 128 MiB. */
        size_t est = ((size_t)idx->file_count + idx->struct_count + idx->field_count +
                      idx->function_count + idx->edge_count + idx->source_count +
                      idx->cluster_count) * 4096u + (4u << 20);
        if (est < (128u << 20)) est = 128u << 20;
        h = marshal_handle_create_root(est, "CodebaseIndex", 0, "ManagerC codebase index v2");
    }
    CHK(h != NULL, "marshal create_root failed");

    t_file = row_type(h, "FileRow", COLUMNS(file));
    t_struct = row_type(h, "StructRow", COLUMNS(struct));
    t_field = row_type(h, "FieldRow", COLUMNS(field));
    t_func = row_type(h, "FuncRow", COLUMNS(func));
    t_edge = row_type(h, "EdgeRow", COLUMNS(edge));
    t_src = row_type(h, "SourceRow", COLUMNS(src));
    t_cluster = row_type(h, "ClusterRow", COLUMNS(cluster));
    CHK(t_file && t_struct && t_field && t_func && t_edge && t_src && t_cluster, "marshal row type alloc failed");

    /* Add all scalar root members BEFORE allocating large row arrays so Marshall's
       schema-growth walk runs while section 4 only contains the root struct. */
    CHKRC(marshal_uint32_root_set_create(h, "version", INDEX_VERSION), "set version");
    CHKRC(marshal_uint32_root_set_create(h, "file_count", idx->file_count), "set file_count");
    CHKRC(marshal_uint32_root_set_create(h, "struct_count", idx->struct_count), "set struct_count");
    CHKRC(marshal_uint32_root_set_create(h, "field_count", idx->field_count), "set field_count");
    CHKRC(marshal_uint32_root_set_create(h, "function_count", idx->function_count), "set function_count");
    CHKRC(marshal_uint32_root_set_create(h, "edge_count", idx->edge_count), "set edge_count");
    CHKRC(marshal_uint32_root_set_create(h, "source_count", idx->source_count), "set source_count");
    CHKRC(marshal_uint32_root_set_create(h, "cluster_count", idx->cluster_count), "set cluster_count");
    CHKRC(marshal_uint32_root_set_create(h, "generated_at", idx->generated_at), "set generated_at");

    files_id = structs_id = fields_id = funcs_id = edges_id = srcs_id = clusters_id = MARSHAL_ALLOCATION_NULL;
    if (idx->file_count)
        CHK(marshal_allocation_allocate(h, idx->file_count, t_file, &files_id, NULL, 0, TRUE) != NULL, "alloc files failed");
    if (idx->struct_count)
        CHK(marshal_allocation_allocate(h, idx->struct_count, t_struct, &structs_id, NULL, 0, TRUE) != NULL, "alloc structs failed");
    if (idx->field_count)
        CHK(marshal_allocation_allocate(h, idx->field_count, t_field, &fields_id, NULL, 0, TRUE) != NULL, "alloc fields failed");
    if (idx->function_count)
        CHK(marshal_allocation_allocate(h, idx->function_count, t_func, &funcs_id, NULL, 0, TRUE) != NULL, "alloc functions failed");
    if (idx->edge_count)
        CHK(marshal_allocation_allocate(h, idx->edge_count, t_edge, &edges_id, NULL, 0, TRUE) != NULL, "alloc edges failed");
    if (idx->source_count)
        CHK(marshal_allocation_allocate(h, idx->source_count, t_src, &srcs_id, NULL, 0, TRUE) != NULL, "alloc sources failed");
    if (idx->cluster_count)
        CHK(marshal_allocation_allocate(h, idx->cluster_count, t_cluster, &clusters_id, NULL, 0, TRUE) != NULL, "alloc clusters failed");

    {
        struct { const char *name; MarshalAllocationID id; } ps[7] = {
            {"files", files_id}, {"structs", structs_id}, {"fields", fields_id},
            {"functions", funcs_id}, {"edges", edges_id}, {"sources", srcs_id},
            {"clusters", clusters_id}
        };
        for (int pi = 0; pi < 7; pi++) {
            if (!ps[pi].id) continue;
            MarshalAccessReturnCode prc = marshal_pointer_root_set_create(h, (char *)ps[pi].name, ps[pi].id);
            CHKRC(prc, "set row ptr");
        }
    }

    uint32_t i;
    for (i = 0; i < idx->file_count; i++) {
        const FileRow *r = &idx->files[i];
        SET_TEXT(h, files_id, i, "sid", r->sid);
        SET_TEXT(h, files_id, i, "path", r->path);
        CHKRC(marshal_uint32_index_set(h, files_id, i, "is_header", r->is_header), "file is_header");
        CHKRC(marshal_uint32_index_set(h, files_id, i, "tu_count", r->tu_count), "file tu_count");
        CHKRC(marshal_uint32_index_set(h, files_id, i, "cluster", r->cluster), "file cluster");
    }
    for (i = 0; i < idx->struct_count; i++) {
        const StructRow *r = &idx->structs[i];
        SET_TEXT(h, structs_id, i, "sid", r->sid);
        SET_TEXT(h, structs_id, i, "name", r->name);
        SET_TEXT(h, structs_id, i, "file_sid", r->file_sid);
        CHKRC(marshal_uint32_index_set(h, structs_id, i, "file_idx", r->file_idx), "struct file_idx");
        CHKRC(marshal_uint32_index_set(h, structs_id, i, "line", r->line), "struct line");
        CHKRC(marshal_uint32_index_set(h, structs_id, i, "col", r->col), "struct col");
        CHKRC(marshal_uint32_index_set(h, structs_id, i, "is_public", r->is_public), "struct is_public");
        CHKRC(marshal_uint32_index_set(h, structs_id, i, "is_opaque", r->is_opaque), "struct is_opaque");
        CHKRC(marshal_uint32_index_set(h, structs_id, i, "size_bytes", r->size_bytes), "struct size");
        CHKRC(marshal_uint32_index_set(h, structs_id, i, "align_bytes", r->align_bytes), "struct align");
        CHKRC(marshal_uint32_index_set(h, structs_id, i, "field_count", r->field_count), "struct field_count");
        CHKRC(marshal_uint32_index_set(h, structs_id, i, "field_start", r->field_start), "struct field_start");
    }
    for (i = 0; i < idx->field_count; i++) {
        const FieldRow *r = &idx->fields[i];
        SET_TEXT(h, fields_id, i, "sid", r->sid);
        SET_TEXT(h, fields_id, i, "name", r->name);
        SET_TEXT(h, fields_id, i, "type_spelling", r->type_spelling);
        CHKRC(marshal_uint32_index_set(h, fields_id, i, "offset", r->offset), "field offset");
        CHKRC(marshal_uint32_index_set(h, fields_id, i, "size_bytes", r->size_bytes), "field size");
        CHKRC(marshal_uint32_index_set(h, fields_id, i, "is_bitfield", r->is_bitfield), "field bitfield");
        CHKRC(marshal_uint32_index_set(h, fields_id, i, "bitfield_width", r->bitfield_width), "field bitfield width");
    }
    for (i = 0; i < idx->function_count; i++) {
        const FuncRow *r = &idx->funcs[i];
        SET_TEXT(h, funcs_id, i, "sid", r->sid);
        SET_TEXT(h, funcs_id, i, "name", r->name);
        SET_TEXT(h, funcs_id, i, "file_sid", r->file_sid);
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "file_idx", r->file_idx), "func file_idx");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "line", r->line), "func line");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "col", r->col), "func col");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "end_line", r->end_line), "func end_line");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "is_public", r->is_public), "func is_public");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "is_static", r->is_static), "func is_static");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "is_definition", r->is_definition), "func is_definition");
        SET_TEXT(h, funcs_id, i, "return_spelling", r->return_spelling);
        SET_TEXT(h, funcs_id, i, "signature", r->signature);
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "src_start", r->src_start), "func src_start");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "src_count", r->src_count), "func src_count");
    }
    for (i = 0; i < idx->edge_count; i++) {
        const EdgeRow *r = &idx->edges[i];
        SET_TEXT(h, edges_id, i, "sid", r->sid);
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "kind", r->kind), "edge kind");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "from_fn", r->from_fn), "edge from_fn");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "to_fn", r->to_fn), "edge to_fn");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "struct_idx", r->struct_idx), "edge struct_idx");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "field_idx", r->field_idx), "edge field_idx");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "line", r->line), "edge line");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "col", r->col), "edge col");
        SET_TEXT(h, edges_id, i, "target_name", r->target_name);
    }
    for (i = 0; i < idx->source_count; i++) {
        const SourceRow *r = &idx->sources[i];
        SET_TEXT(h, srcs_id, i, "sid", r->sid);
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "fn_idx", r->fn_idx), "src fn_idx");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "kind", r->kind), "src kind");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "line", r->line), "src line");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "col", r->col), "src col");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "in_loop", r->in_loop), "src in_loop");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "in_branch", r->in_branch), "src in_branch");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "grouped_count", r->grouped_count ? r->grouped_count : 1), "src grouped_count");
        SET_TEXT(h, srcs_id, i, "text", r->text);
    }

    for (i = 0; i < idx->cluster_count; i++) {
        const ClusterRow *r = &idx->clusters[i];
        SET_TEXT(h, clusters_id, i, "sid", r->sid);
        SET_TEXT(h, clusters_id, i, "name", r->name);
        CHKRC(marshal_uint32_index_set(h, clusters_id, i, "file_count", r->file_count), "cluster file_count");
        CHKRC(marshal_uint32_index_set(h, clusters_id, i, "internal_weight", r->internal_weight), "cluster internal_weight");
        CHKRC(marshal_uint32_index_set(h, clusters_id, i, "external_weight", r->external_weight), "cluster external_weight");
        CHKRC(marshal_uint32_index_set(h, clusters_id, i, "modularity_x1000", r->modularity_x1000), "cluster modularity");
    }

    CHK(publish_index(h, path), "marshal write to file failed");
    ok = 1;
fail:
    if (h) marshal_handle_free(h);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Lookup helpers + labels                                             */
/* ------------------------------------------------------------------ */

uint32_t core_file_cluster(const CodebaseIndex *idx, uint32_t file_idx) {
    if (file_idx >= idx->file_count) return INDEX_INVALID_IDX;
    return idx->files[file_idx].cluster;
}

uint32_t core_find_func(const CodebaseIndex *idx, const char *name) {
    for (uint32_t i = 0; i < idx->function_count; i++)
        if (!strcmp(idx->funcs[i].name, name)) return i;
    return INDEX_INVALID_IDX;
}

uint32_t core_find_struct(const CodebaseIndex *idx, const char *name) {
    for (uint32_t i = 0; i < idx->struct_count; i++)
        if (!strcmp(idx->structs[i].name, name)) return i;
    return INDEX_INVALID_IDX;
}

uint32_t core_find_field(const CodebaseIndex *idx, const char *name, uint32_t struct_idx) {
    /* name may be "Struct.field" or plain "field" */
    const char *dot = strchr(name, '.');
    if (struct_idx == INDEX_INVALID_IDX && dot) {
        char sname[128];
        size_t n = (size_t)(dot - name);
        if (n >= sizeof(sname)) n = sizeof(sname) - 1;
        memcpy(sname, name, n); sname[n] = '\0';
        struct_idx = core_find_struct(idx, sname);
        if (struct_idx == INDEX_INVALID_IDX) return INDEX_INVALID_IDX;
        name = dot + 1;
    }
    if (struct_idx != INDEX_INVALID_IDX && struct_idx < idx->struct_count) {
        const StructRow *s = &idx->structs[struct_idx];
        for (uint32_t k = 0; k < s->field_count; k++) {
            uint32_t fi = s->field_start + k;
            if (fi < idx->field_count && !strcmp(idx->fields[fi].name, name)) return fi;
        }
        return INDEX_INVALID_IDX;
    }
    for (uint32_t i = 0; i < idx->field_count; i++)
        if (!strcmp(idx->fields[i].name, name)) return i;
    return INDEX_INVALID_IDX;
}

const char *edge_kind_name(uint32_t kind) {
    static const char *names[] = {"CALL", "READ", "MUTATE", "INIT", "DESTROY", "OUT", "CALLBACK", "INDIRECT"};
    return kind < 8 ? names[kind] : "?";
}

const char *source_kind_name(uint32_t kind) {
    static const char *names[] = {"PARAM", "READ", "WRITE", "CALL", "RETURN",
                                  "ASSERT", "BRANCH", "LOOP", "OTHER", "FIELDWRITE"};
    return kind < 10 ? names[kind] : "?";
}

void core_free(CodebaseIndex *idx) {
    if (!idx) return;
    free(idx->files); free(idx->structs); free(idx->fields);
    free(idx->funcs); free(idx->edges); free(idx->sources); free(idx->clusters);
    memset(idx, 0, sizeof(*idx));
}

/* ------------------------------------------------------------------ */
/* Prompt packing                                                      */
/* ------------------------------------------------------------------ */

typedef struct { char *buf; size_t cap, len; } StrBuf;
static void sb_puts(StrBuf *b, const char *s) {
    if (!s) return;
    size_t n = strlen(s);
    if (b->len + n >= b->cap) n = (b->cap > b->len + 1) ? b->cap - b->len - 1 : 0;
    memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = '\0';
}
static void sb_printf(StrBuf *b, const char *fmt, ...) {
    char tmp[2048];
    va_list ap; va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    sb_puts(b, tmp);
}

static const char *short_file_label(const CodebaseIndex *idx, uint32_t file_idx, const char *fallback_sid) {
    if (fallback_sid && strncmp(fallback_sid, "file:", 5) == 0 && fallback_sid[5])
        return fallback_sid + 5;
    if (file_idx < idx->file_count) {
        const char *p = idx->files[file_idx].path;
        const char *s = strrchr(p, '/');
        return s ? s + 1 : p;
    }
    return "?";
}

static void compute_project_root(const CodebaseIndex *idx, char *out, size_t cap) {
    out[0] = '\0';
    if (!idx || idx->file_count == 0 || cap == 0) return;
    const char *first = idx->files[0].path;
    size_t plen = strlen(first);
    if (plen >= cap) plen = cap - 1;
    memcpy(out, first, plen);
    out[plen] = '\0';
    for (uint32_t i = 1; i < idx->file_count; i++) {
        const char *p = idx->files[i].path;
        size_t j = 0;
        while (j < plen && p[j] && out[j] == p[j]) j++;
        plen = j;
        out[plen] = '\0';
    }
    char *sl = strrchr(out, '/');
    if (sl) {
        if (sl == out) out[1] = '\0';
        else *sl = '\0';
    } else {
        out[0] = '\0';
    }
}

long core_pack_prompt(const CodebaseIndex *idx, const Annotation *annots, int n_annots,
                      char *out_buf, size_t out_cap) {
    if (!idx || !annots || n_annots <= 0 || !out_buf || out_cap == 0) return -1;
    StrBuf sb = { out_buf, out_cap, 0 };
    out_buf[0] = '\0';
    char proj_root[512];
    compute_project_root(idx, proj_root, sizeof(proj_root));
    if (proj_root[0]) sb_printf(&sb, "Project: `%s`\n\n", proj_root);

    for (int a = 0; a < n_annots; a++) {
        const Annotation *an = &annots[a];
        const char *req_txt = an->note[0] ? an->note : "Explain this item in context.";
        if (an->field_idx != INDEX_INVALID_IDX && an->field_idx < idx->field_count) {
            const FieldRow *f = &idx->fields[an->field_idx];
            const char *flbl = "?";
            uint32_t sln = 0;
            if (an->struct_idx != INDEX_INVALID_IDX && an->struct_idx < idx->struct_count) {
                const StructRow *s = &idx->structs[an->struct_idx];
                flbl = short_file_label(idx, s->file_idx, s->file_sid);
                sln = s->line;
            }
            sb_printf(&sb, "%d. **Field `%s`** (`%s:%u`, `%s`, +%u, %uB) — %s\n",
                      a + 1, f->sid, flbl, sln, f->type_spelling, f->offset, f->size_bytes, req_txt);
        } else if (an->struct_idx != INDEX_INVALID_IDX && an->struct_idx < idx->struct_count) {
            const StructRow *s = &idx->structs[an->struct_idx];
            sb_printf(&sb, "%d. **Struct `%s`** (`%s:%u`, %uB, %u fields) — %s\n",
                      a + 1, s->name, short_file_label(idx, s->file_idx, s->file_sid),
                      s->line, s->size_bytes, s->field_count, req_txt);
        } else if (an->fn_idx != INDEX_INVALID_IDX && an->fn_idx < idx->function_count) {
            const FuncRow *fn = &idx->funcs[an->fn_idx];
            if (an->line_start > 0 && an->line_end >= an->line_start) {
                sb_printf(&sb, "%d. **Lines `%s:%u-%u`** (in `%s`) — %s\n",
                          a + 1, short_file_label(idx, fn->file_idx, fn->file_sid),
                          an->line_start, an->line_end, fn->name, req_txt);
            } else {
                uint32_t loc = (fn->end_line >= fn->line && fn->line > 0) ? (fn->end_line - fn->line + 1) : 1;
                sb_printf(&sb, "%d. **Function `%s`** (`%s:%u-%u`, %uL) — %s\n",
                          a + 1, fn->name, short_file_label(idx, fn->file_idx, fn->file_sid),
                          fn->line, fn->end_line, loc, req_txt);
            }
        } else if (an->edge_idx >= 0 && (uint32_t)an->edge_idx < idx->edge_count) {
            const EdgeRow *ed = &idx->edges[an->edge_idx];
            const char *from_name = (ed->from_fn < idx->function_count) ? idx->funcs[ed->from_fn].name : "?";
            const char *from_file = (ed->from_fn < idx->function_count)
                ? short_file_label(idx, idx->funcs[ed->from_fn].file_idx, idx->funcs[ed->from_fn].file_sid) : "?";
            char target_desc[256];
            if (ed->struct_idx < idx->struct_count) {
                const StructRow *s = &idx->structs[ed->struct_idx];
                if (ed->field_idx < idx->field_count)
                    snprintf(target_desc, sizeof(target_desc), "%s.%s", s->name, idx->fields[ed->field_idx].name);
                else
                    snprintf(target_desc, sizeof(target_desc), "struct %s", s->name);
            } else if (ed->to_fn < idx->function_count) {
                snprintf(target_desc, sizeof(target_desc), "%s", idx->funcs[ed->to_fn].name);
            } else {
                snprintf(target_desc, sizeof(target_desc), "%s", ed->target_name);
            }
            sb_printf(&sb, "%d. **Edge `%s`** `%s` -> `%s` (`%s:%u`) — %s\n",
                      a + 1, edge_kind_name(ed->kind), from_name, target_desc, from_file, ed->line, req_txt);
        } else if (an->file_idx != INDEX_INVALID_IDX && an->file_idx < idx->file_count) {
            const FileRow *fl = &idx->files[an->file_idx];
            uint32_t n_structs = 0, n_funcs = 0;
            for (uint32_t s = 0; s < idx->struct_count; s++)
                if (idx->structs[s].file_idx == an->file_idx) n_structs++;
            for (uint32_t f = 0; f < idx->function_count; f++)
                if (idx->funcs[f].file_idx == an->file_idx) n_funcs++;
            sb_printf(&sb, "%d. **File `%s`** (%u structs, %u funcs) — %s\n",
                      a + 1, short_file_label(idx, an->file_idx, fl->sid), n_structs, n_funcs, req_txt);
        }
    }

    return (long)sb.len;
}

long core_estimate_tokens(const char *text) {
    return text ? (long)(strlen(text) / 4) : 0;
}

int core_clipboard_copy(const char *text) {
#ifdef _WIN32
    if (!text) return 0;
    size_t len = strlen(text) + 1;
    if (!OpenClipboard(NULL)) return 0;
    EmptyClipboard();
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, len);
    if (!hmem) { CloseClipboard(); return 0; }
    void *dst = GlobalLock(hmem);
    if (dst) {
        memcpy(dst, text, len);
        GlobalUnlock(hmem);
    }
    int ok = SetClipboardData(CF_TEXT, hmem) != NULL;
    if (!ok) GlobalFree(hmem);
    CloseClipboard();
    return ok;
#else
    /* Try common clipboard tools in order; first success wins. */
    static const char *cmds[] = {
        "wl-copy", "xclip -selection clipboard", "xsel --clipboard --input", "pbcopy", NULL
    };
    char tmpl[] = "/tmp/managerc_clip_XXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) return 0;
    FILE *f = fdopen(fd, "w");
    if (!f) { unlink(tmpl); return 0; }
    fputs(text, f);
    fclose(f);
    for (int i = 0; cmds[i]; i++) {
        char cmd[512];
        snprintf(cmd, sizeof(cmd), "%s < %s >/dev/null 2>&1", cmds[i], tmpl);
        if (system(cmd) == 0) { unlink(tmpl); return 1; }
    }
    unlink(tmpl);
    return 0;
#endif
}

/* ------------------------------------------------------------------ */
/* Unified read-only mmap file loader                                  */
/* ------------------------------------------------------------------ */

int mc_mmap_open(const char *path, McMappedFile *out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!path || !path[0]) return 0;

#ifdef _WIN32
    HANDLE hf = CreateFileA(path, GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(hf, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        CloseHandle(hf);
        return 0;
    }
    LARGE_INTEGER fsz;
    if (!GetFileSizeEx(hf, &fsz)) {
        CloseHandle(hf);
        return 0;
    }
    if (fsz.QuadPart <= 0) {
        CloseHandle(hf);
        out->data = "";
        out->size = 0;
        out->is_mmap = 0;
        return 1;
    }
    HANDLE hm = CreateFileMappingA(hf, NULL, PAGE_READONLY, 0, 0, NULL);
    CloseHandle(hf);
    if (!hm) return 0;
    void *addr = MapViewOfFile(hm, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(hm);
    if (!addr) return 0;
    out->data = (const char *)addr;
    out->size = (size_t)fsz.QuadPart;
    out->is_mmap = 1;
    return 1;
#else
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;

    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        return 0;
    }

    if (st.st_size <= 0) {
        close(fd);
        out->data = "";
        out->size = 0;
        out->is_mmap = 0;
        return 1;
    }

    size_t sz = (size_t)st.st_size;
    void *addr = mmap(NULL, sz, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (addr == MAP_FAILED) return 0;

    out->data = (const char *)addr;
    out->size = sz;
    out->is_mmap = 1;
    return 1;
#endif
}

void mc_mmap_close(McMappedFile *mf) {
    if (!mf) return;
    if (mf->is_mmap && mf->data && mf->size > 0) {
#ifdef _WIN32
        UnmapViewOfFile(mf->data);
#else
        munmap((void *)mf->data, mf->size);
#endif
    }
    memset(mf, 0, sizeof(*mf));
}

int mc_mmap_open_lines(const char *path, McMappedLines *out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!mc_mmap_open(path, &out->map)) return 0;
    if (out->map.size == 0) return 1;

    uint32_t cap = (uint32_t)(out->map.size / 36) + 32;
    out->lines = (McLineView *)malloc(cap * sizeof(McLineView));
    if (!out->lines) {
        mc_mmap_close(&out->map);
        return 0;
    }

    const char *cur = out->map.data;
    const char *end = out->map.data + out->map.size;
    const char *lp = NULL;
    uint32_t ll = 0;
    while (mc_next_line(&cur, end, &lp, &ll)) {
        if (out->nlines >= cap) {
            cap *= 2;
            McLineView *nl = (McLineView *)realloc(out->lines, cap * sizeof(McLineView));
            if (!nl) {
                mc_mmap_close_lines(out);
                return 0;
            }
            out->lines = nl;
        }
        out->lines[out->nlines].ptr = lp;
        out->lines[out->nlines].len = ll;
        out->nlines++;
    }
    return 1;
}

void mc_mmap_close_lines(McMappedLines *ml) {
    if (!ml) return;
    free(ml->lines);
    mc_mmap_close(&ml->map);
    memset(ml, 0, sizeof(*ml));
}
