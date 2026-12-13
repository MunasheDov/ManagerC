/*
 * core.c — Marshall load/write of codebase_index.marshal + prompt packing.
 * See include/schema.h for the on-disk contract and include/core.h.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include "core.h"
#include "marshal.h"

#define CHK(cond, msg) do { if (!(cond)) { if (errmsg && ecap) snprintf(errmsg, ecap, "%s", (msg)); goto fail; } } while (0)
#define CHKRC(rc, msg) do { if ((rc) != MARSHAL_ARC_SUCCESS && (rc) != MARSHAL_ARC_SUCCESS_CREATED) { if (errmsg && ecap) snprintf(errmsg, ecap, "%s (marshal rc=%d)", (msg), (int)(rc)); goto fail; } } while (0)

static char *xstrdup(const char *s) { return s ? strdup(s) : strdup(""); }

static void copy_str(char *dst, size_t cap, const char *src) {
    if (!src) src = "";
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* ------------------------------------------------------------------ */
/* Load                                                                */
/* ------------------------------------------------------------------ */

int core_load_index(const char *path, CodebaseIndex *out, char *errmsg, size_t ecap) {
    MarshalHandleHeader *h = NULL;
    int ok = 0;
    memset(out, 0, sizeof(*out));
    h = marshal_handle_read_file((char *)path, 0, MARSHAL_VL_VERIFY);
    CHK(h != NULL, "cannot read marshal file");

    MarshalAccessReturnCode rc;
    uint32_t version = marshal_uint32_root_get(h, "version", 0, &rc);
    CHK(rc == MARSHAL_ARC_SUCCESS && version >= INDEX_VERSION_MIN && version <= INDEX_VERSION,
        "bad or unsupported index version");

    uint32_t nfiles   = marshal_uint32_root_get(h, "file_count", 0, &rc);
    uint32_t nstructs = marshal_uint32_root_get(h, "struct_count", 0, &rc);
    uint32_t nfields  = marshal_uint32_root_get(h, "field_count", 0, &rc);
    uint32_t nfuncs   = marshal_uint32_root_get(h, "function_count", 0, &rc);
    uint32_t nedges   = marshal_uint32_root_get(h, "edge_count", 0, &rc);
    uint32_t nsrcs    = marshal_uint32_root_get(h, "source_count", 0, &rc);
    uint32_t nclusters = 0;
    if (version >= 2) nclusters = marshal_uint32_root_get(h, "cluster_count", 0, &rc);
    out->generated_at = marshal_uint32_root_get(h, "generated_at", 0, &rc);

    out->files   = calloc(nfiles   ? nfiles   : 1, sizeof(FileRow));
    out->structs = calloc(nstructs ? nstructs : 1, sizeof(StructRow));
    out->fields  = calloc(nfields  ? nfields  : 1, sizeof(FieldRow));
    out->funcs   = calloc(nfuncs   ? nfuncs   : 1, sizeof(FuncRow));
    out->edges   = calloc(nedges   ? nedges   : 1, sizeof(EdgeRow));
    out->sources = calloc(nsrcs    ? nsrcs    : 1, sizeof(SourceRow));
    out->clusters = calloc(nclusters ? nclusters : 1, sizeof(ClusterRow));
    CHK(out->files && out->structs && out->fields && out->funcs && out->edges && out->sources && out->clusters,
        "out of memory (load arrays)");
    out->file_count = nfiles; out->struct_count = nstructs; out->field_count = nfields;
    out->function_count = nfuncs; out->edge_count = nedges; out->source_count = nsrcs;
    out->cluster_count = nclusters;
    for (uint32_t ci = 0; ci < nfiles; ci++) out->files[ci].cluster = INDEX_INVALID_IDX;

    MarshalAllocationID files_id   = marshal_pointer_root_get(h, "files", &rc);
    MarshalAllocationID structs_id = marshal_pointer_root_get(h, "structs", &rc);
    MarshalAllocationID fields_id  = marshal_pointer_root_get(h, "fields", &rc);
    MarshalAllocationID funcs_id   = marshal_pointer_root_get(h, "functions", &rc);
    MarshalAllocationID edges_id   = marshal_pointer_root_get(h, "edges", &rc);
    MarshalAllocationID srcs_id    = marshal_pointer_root_get(h, "sources", &rc);
    MarshalAllocationID clusters_id = MARSHAL_ALLOCATION_NULL;
    if (version >= 2) clusters_id = marshal_pointer_root_get(h, "clusters", &rc);

    uint32_t i;
    for (i = 0; i < nfiles && files_id; i++) {
        FileRow *r = &out->files[i];
        copy_str(r->sid, sizeof(r->sid), marshal_text_index_get(h, files_id, i, "sid", "", &rc));
        copy_str(r->path, sizeof(r->path), marshal_text_index_get(h, files_id, i, "path", "", &rc)); /* marshal truncates to its 256 buffer */
        r->is_header = marshal_uint32_index_get(h, files_id, i, "is_header", 0, &rc);
        r->tu_count  = marshal_uint32_index_get(h, files_id, i, "tu_count", 0, &rc);
        if (version >= 2) r->cluster = marshal_uint32_index_get(h, files_id, i, "cluster", INDEX_INVALID_IDX, &rc);
    }
    for (i = 0; i < nstructs && structs_id; i++) {
        StructRow *r = &out->structs[i];
        copy_str(r->sid, sizeof(r->sid), marshal_text_index_get(h, structs_id, i, "sid", "", &rc));
        copy_str(r->name, sizeof(r->name), marshal_text_index_get(h, structs_id, i, "name", "", &rc));
        copy_str(r->file_sid, sizeof(r->file_sid), marshal_text_index_get(h, structs_id, i, "file_sid", "", &rc));
        r->file_idx     = marshal_uint32_index_get(h, structs_id, i, "file_idx", 0, &rc);
        r->line         = marshal_uint32_index_get(h, structs_id, i, "line", 0, &rc);
        r->col          = marshal_uint32_index_get(h, structs_id, i, "col", 0, &rc);
        r->is_public    = marshal_uint32_index_get(h, structs_id, i, "is_public", 0, &rc);
        r->is_opaque    = marshal_uint32_index_get(h, structs_id, i, "is_opaque", 0, &rc);
        r->size_bytes   = marshal_uint32_index_get(h, structs_id, i, "size_bytes", 0, &rc);
        r->align_bytes  = marshal_uint32_index_get(h, structs_id, i, "align_bytes", 0, &rc);
        r->field_count  = marshal_uint32_index_get(h, structs_id, i, "field_count", 0, &rc);
        r->field_start  = marshal_uint32_index_get(h, structs_id, i, "field_start", 0, &rc);
    }
    for (i = 0; i < nfields && fields_id; i++) {
        FieldRow *r = &out->fields[i];
        copy_str(r->sid, sizeof(r->sid), marshal_text_index_get(h, fields_id, i, "sid", "", &rc));
        copy_str(r->name, sizeof(r->name), marshal_text_index_get(h, fields_id, i, "name", "", &rc));
        copy_str(r->type_spelling, sizeof(r->type_spelling), marshal_text_index_get(h, fields_id, i, "type_spelling", "", &rc));
        r->offset          = marshal_uint32_index_get(h, fields_id, i, "offset", 0, &rc);
        r->size_bytes      = marshal_uint32_index_get(h, fields_id, i, "size_bytes", 0, &rc);
        r->is_bitfield     = marshal_uint32_index_get(h, fields_id, i, "is_bitfield", 0, &rc);
        r->bitfield_width  = marshal_uint32_index_get(h, fields_id, i, "bitfield_width", 0, &rc);
    }
    for (i = 0; i < nfuncs && funcs_id; i++) {
        FuncRow *r = &out->funcs[i];
        copy_str(r->sid, sizeof(r->sid), marshal_text_index_get(h, funcs_id, i, "sid", "", &rc));
        copy_str(r->name, sizeof(r->name), marshal_text_index_get(h, funcs_id, i, "name", "", &rc));
        copy_str(r->file_sid, sizeof(r->file_sid), marshal_text_index_get(h, funcs_id, i, "file_sid", "", &rc));
        r->file_idx       = marshal_uint32_index_get(h, funcs_id, i, "file_idx", 0, &rc);
        r->line           = marshal_uint32_index_get(h, funcs_id, i, "line", 0, &rc);
        r->col            = marshal_uint32_index_get(h, funcs_id, i, "col", 0, &rc);
        r->end_line       = marshal_uint32_index_get(h, funcs_id, i, "end_line", 0, &rc);
        r->is_public      = marshal_uint32_index_get(h, funcs_id, i, "is_public", 0, &rc);
        r->is_static      = marshal_uint32_index_get(h, funcs_id, i, "is_static", 0, &rc);
        r->is_definition  = marshal_uint32_index_get(h, funcs_id, i, "is_definition", 0, &rc);
        copy_str(r->return_spelling, sizeof(r->return_spelling), marshal_text_index_get(h, funcs_id, i, "return_spelling", "", &rc));
        copy_str(r->signature, sizeof(r->signature), marshal_text_index_get(h, funcs_id, i, "signature", "", &rc));
        r->src_start      = marshal_uint32_index_get(h, funcs_id, i, "src_start", 0, &rc);
        r->src_count      = marshal_uint32_index_get(h, funcs_id, i, "src_count", 0, &rc);
    }
    for (i = 0; i < nedges && edges_id; i++) {
        EdgeRow *r = &out->edges[i];
        copy_str(r->sid, sizeof(r->sid), marshal_text_index_get(h, edges_id, i, "sid", "", &rc));
        r->kind        = marshal_uint32_index_get(h, edges_id, i, "kind", 0, &rc);
        r->from_fn     = marshal_uint32_index_get(h, edges_id, i, "from_fn", 0, &rc);
        r->to_fn       = marshal_uint32_index_get(h, edges_id, i, "to_fn", 0, &rc);
        r->struct_idx  = marshal_uint32_index_get(h, edges_id, i, "struct_idx", 0, &rc);
        r->field_idx   = marshal_uint32_index_get(h, edges_id, i, "field_idx", 0, &rc);
        r->line        = marshal_uint32_index_get(h, edges_id, i, "line", 0, &rc);
        r->col         = marshal_uint32_index_get(h, edges_id, i, "col", 0, &rc);
        copy_str(r->target_name, sizeof(r->target_name), marshal_text_index_get(h, edges_id, i, "target_name", "", &rc));
    }
    for (i = 0; i < nsrcs && srcs_id; i++) {
        SourceRow *r = &out->sources[i];
        copy_str(r->sid, sizeof(r->sid), marshal_text_index_get(h, srcs_id, i, "sid", "", &rc));
        r->fn_idx        = marshal_uint32_index_get(h, srcs_id, i, "fn_idx", 0, &rc);
        r->kind          = marshal_uint32_index_get(h, srcs_id, i, "kind", 0, &rc);
        r->line          = marshal_uint32_index_get(h, srcs_id, i, "line", 0, &rc);
        r->col           = marshal_uint32_index_get(h, srcs_id, i, "col", 0, &rc);
        r->in_loop       = marshal_uint32_index_get(h, srcs_id, i, "in_loop", 0, &rc);
        r->in_branch     = marshal_uint32_index_get(h, srcs_id, i, "in_branch", 0, &rc);
        r->grouped_count = marshal_uint32_index_get(h, srcs_id, i, "grouped_count", 1, &rc);
        copy_str(r->text, sizeof(r->text), marshal_text_index_get(h, srcs_id, i, "text", "", &rc));
    }
    for (i = 0; i < nclusters && clusters_id; i++) {
        ClusterRow *r = &out->clusters[i];
        copy_str(r->sid, sizeof(r->sid), marshal_text_index_get(h, clusters_id, i, "sid", "", &rc));
        copy_str(r->name, sizeof(r->name), marshal_text_index_get(h, clusters_id, i, "name", "", &rc));
        r->file_count        = marshal_uint32_index_get(h, clusters_id, i, "file_count", 0, &rc);
        r->internal_weight   = marshal_uint32_index_get(h, clusters_id, i, "internal_weight", 0, &rc);
        r->external_weight   = marshal_uint32_index_get(h, clusters_id, i, "external_weight", 0, &rc);
        r->modularity_x1000  = marshal_uint32_index_get(h, clusters_id, i, "modularity_x1000", 0, &rc);
    }

    ok = 1;
fail:
    if (h) marshal_handle_free(h);
    if (!ok) core_free(out);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Write                                                               */
/* ------------------------------------------------------------------ */

/* Build one row struct type with the given members. */
static MarshalTypeID make_row_type(MarshalHandleHeader *h, const char *name,
                                   MarshalStructMember *mem, uint count) {
    return marshal_struct_allocate(h, (char *)name, "ManagerC index row", 0, count, mem);
}
static void row_mem(MarshalStructMember *m, MarshalTypeID type, uint32_t vector, const char *name) {
    memset(m, 0, sizeof(*m));
    m->type = type; m->vector = vector; m->name = (char *)name; m->comment = NULL;
    m->has_default = FALSE; m->has_range = FALSE;
}

int core_write_index(const char *path, const CodebaseIndex *idx, char *errmsg, size_t ecap) {
    MarshalHandleHeader *h = NULL;
    int ok = 0;
    MarshalAccessReturnCode rc;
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
           a ~2.4k-edge index). Estimate ~2KB/row + slack, min 64MiB. */
        size_t est = ((size_t)idx->file_count + idx->struct_count + idx->field_count +
                      idx->function_count + idx->edge_count + idx->source_count +
                      idx->cluster_count) * 2048u + (1u << 20);
        if (est < (64u << 20)) est = 64u << 20;
        h = marshal_handle_create_root(est, "CodebaseIndex", 0, "ManagerC codebase index v2");
    }
    CHK(h != NULL, "marshal create_root failed");

    {
        MarshalStructMember m[5];
        row_mem(&m[0], MARSHAL_TYPE_TEXT, 256, "sid");
        row_mem(&m[1], MARSHAL_TYPE_TEXT, 256, "path");
        row_mem(&m[2], MARSHAL_TYPE_UINT32, 1, "is_header");
        row_mem(&m[3], MARSHAL_TYPE_UINT32, 1, "tu_count");
        row_mem(&m[4], MARSHAL_TYPE_UINT32, 1, "cluster");
        t_file = make_row_type(h, "FileRow", m, 5);
    }
    {
        MarshalStructMember m[12];
        row_mem(&m[0], MARSHAL_TYPE_TEXT, 256, "sid");
        row_mem(&m[1], MARSHAL_TYPE_TEXT, 128, "name");
        row_mem(&m[2], MARSHAL_TYPE_TEXT, 256, "file_sid");
        row_mem(&m[3], MARSHAL_TYPE_UINT32, 1, "file_idx");
        row_mem(&m[4], MARSHAL_TYPE_UINT32, 1, "line");
        row_mem(&m[5], MARSHAL_TYPE_UINT32, 1, "col");
        row_mem(&m[6], MARSHAL_TYPE_UINT32, 1, "is_public");
        row_mem(&m[7], MARSHAL_TYPE_UINT32, 1, "is_opaque");
        row_mem(&m[8], MARSHAL_TYPE_UINT32, 1, "size_bytes");
        row_mem(&m[9], MARSHAL_TYPE_UINT32, 1, "align_bytes");
        row_mem(&m[10], MARSHAL_TYPE_UINT32, 1, "field_count");
        row_mem(&m[11], MARSHAL_TYPE_UINT32, 1, "field_start");
        t_struct = make_row_type(h, "StructRow", m, 12);
    }
    {
        MarshalStructMember m[7];
        row_mem(&m[0], MARSHAL_TYPE_TEXT, 256, "sid");
        row_mem(&m[1], MARSHAL_TYPE_TEXT, 128, "name");
        row_mem(&m[2], MARSHAL_TYPE_TEXT, 128, "type_spelling");
        row_mem(&m[3], MARSHAL_TYPE_UINT32, 1, "offset");
        row_mem(&m[4], MARSHAL_TYPE_UINT32, 1, "size_bytes");
        row_mem(&m[5], MARSHAL_TYPE_UINT32, 1, "is_bitfield");
        row_mem(&m[6], MARSHAL_TYPE_UINT32, 1, "bitfield_width");
        t_field = make_row_type(h, "FieldRow", m, 7);
    }
    {
        MarshalStructMember m[14];
        row_mem(&m[0], MARSHAL_TYPE_TEXT, 256, "sid");
        row_mem(&m[1], MARSHAL_TYPE_TEXT, 128, "name");
        row_mem(&m[2], MARSHAL_TYPE_TEXT, 256, "file_sid");
        row_mem(&m[3], MARSHAL_TYPE_UINT32, 1, "file_idx");
        row_mem(&m[4], MARSHAL_TYPE_UINT32, 1, "line");
        row_mem(&m[5], MARSHAL_TYPE_UINT32, 1, "col");
        row_mem(&m[6], MARSHAL_TYPE_UINT32, 1, "end_line");
        row_mem(&m[7], MARSHAL_TYPE_UINT32, 1, "is_public");
        row_mem(&m[8], MARSHAL_TYPE_UINT32, 1, "is_static");
        row_mem(&m[9], MARSHAL_TYPE_UINT32, 1, "is_definition");
        row_mem(&m[10], MARSHAL_TYPE_TEXT, 128, "return_spelling");
        row_mem(&m[11], MARSHAL_TYPE_TEXT, 256, "signature");
        row_mem(&m[12], MARSHAL_TYPE_UINT32, 1, "src_start");
        row_mem(&m[13], MARSHAL_TYPE_UINT32, 1, "src_count");
        t_func = make_row_type(h, "FuncRow", m, 14);
    }
    {
        MarshalStructMember m[9];
        row_mem(&m[0], MARSHAL_TYPE_TEXT, 256, "sid");
        row_mem(&m[1], MARSHAL_TYPE_UINT32, 1, "kind");
        row_mem(&m[2], MARSHAL_TYPE_UINT32, 1, "from_fn");
        row_mem(&m[3], MARSHAL_TYPE_UINT32, 1, "to_fn");
        row_mem(&m[4], MARSHAL_TYPE_UINT32, 1, "struct_idx");
        row_mem(&m[5], MARSHAL_TYPE_UINT32, 1, "field_idx");
        row_mem(&m[6], MARSHAL_TYPE_UINT32, 1, "line");
        row_mem(&m[7], MARSHAL_TYPE_UINT32, 1, "col");
        row_mem(&m[8], MARSHAL_TYPE_TEXT, 128, "target_name");
        t_edge = make_row_type(h, "EdgeRow", m, 9);
    }
    {
        MarshalStructMember m[9];
        row_mem(&m[0], MARSHAL_TYPE_TEXT, 256, "sid");
        row_mem(&m[1], MARSHAL_TYPE_UINT32, 1, "fn_idx");
        row_mem(&m[2], MARSHAL_TYPE_UINT32, 1, "kind");
        row_mem(&m[3], MARSHAL_TYPE_UINT32, 1, "line");
        row_mem(&m[4], MARSHAL_TYPE_UINT32, 1, "col");
        row_mem(&m[5], MARSHAL_TYPE_UINT32, 1, "in_loop");
        row_mem(&m[6], MARSHAL_TYPE_UINT32, 1, "in_branch");
        row_mem(&m[7], MARSHAL_TYPE_UINT32, 1, "grouped_count");
        row_mem(&m[8], MARSHAL_TYPE_TEXT, 256, "text");
        t_src = make_row_type(h, "SourceRow", m, 9);
    }
    {
        MarshalStructMember m[6];
        row_mem(&m[0], MARSHAL_TYPE_TEXT, 256, "sid");
        row_mem(&m[1], MARSHAL_TYPE_TEXT, 128, "name");
        row_mem(&m[2], MARSHAL_TYPE_UINT32, 1, "file_count");
        row_mem(&m[3], MARSHAL_TYPE_UINT32, 1, "internal_weight");
        row_mem(&m[4], MARSHAL_TYPE_UINT32, 1, "external_weight");
        row_mem(&m[5], MARSHAL_TYPE_UINT32, 1, "modularity_x1000");
        t_cluster = make_row_type(h, "ClusterRow", m, 6);
    }
    CHK(t_file && t_struct && t_field && t_func && t_edge && t_src && t_cluster, "marshal row type alloc failed");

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

    CHKRC(marshal_uint32_root_set_create(h, "version", INDEX_VERSION), "set version");
    CHKRC(marshal_uint32_root_set_create(h, "file_count", idx->file_count), "set file_count");
    CHKRC(marshal_uint32_root_set_create(h, "struct_count", idx->struct_count), "set struct_count");
    CHKRC(marshal_uint32_root_set_create(h, "field_count", idx->field_count), "set field_count");
    CHKRC(marshal_uint32_root_set_create(h, "function_count", idx->function_count), "set function_count");
    CHKRC(marshal_uint32_root_set_create(h, "edge_count", idx->edge_count), "set edge_count");
    CHKRC(marshal_uint32_root_set_create(h, "source_count", idx->source_count), "set source_count");
    CHKRC(marshal_uint32_root_set_create(h, "cluster_count", idx->cluster_count), "set cluster_count");
    CHKRC(marshal_uint32_root_set_create(h, "generated_at", idx->generated_at), "set generated_at");

    uint32_t i;
    for (i = 0; i < idx->file_count; i++) {
        const FileRow *r = &idx->files[i];
        CHKRC(marshal_text_index_set(h, files_id, i, "sid", r->sid), "file sid");
        CHKRC(marshal_text_index_set(h, files_id, i, "path", r->path), "file path");
        CHKRC(marshal_uint32_index_set(h, files_id, i, "is_header", r->is_header), "file is_header");
        CHKRC(marshal_uint32_index_set(h, files_id, i, "tu_count", r->tu_count), "file tu_count");
        CHKRC(marshal_uint32_index_set(h, files_id, i, "cluster", r->cluster), "file cluster");
    }
    for (i = 0; i < idx->struct_count; i++) {
        const StructRow *r = &idx->structs[i];
        CHKRC(marshal_text_index_set(h, structs_id, i, "sid", r->sid), "struct sid");
        CHKRC(marshal_text_index_set(h, structs_id, i, "name", r->name), "struct name");
        CHKRC(marshal_text_index_set(h, structs_id, i, "file_sid", r->file_sid), "struct file_sid");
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
        CHKRC(marshal_text_index_set(h, fields_id, i, "sid", r->sid), "field sid");
        CHKRC(marshal_text_index_set(h, fields_id, i, "name", r->name), "field name");
        CHKRC(marshal_text_index_set(h, fields_id, i, "type_spelling", r->type_spelling), "field type");
        CHKRC(marshal_uint32_index_set(h, fields_id, i, "offset", r->offset), "field offset");
        CHKRC(marshal_uint32_index_set(h, fields_id, i, "size_bytes", r->size_bytes), "field size");
        CHKRC(marshal_uint32_index_set(h, fields_id, i, "is_bitfield", r->is_bitfield), "field bitfield");
        CHKRC(marshal_uint32_index_set(h, fields_id, i, "bitfield_width", r->bitfield_width), "field bitfield width");
    }
    for (i = 0; i < idx->function_count; i++) {
        const FuncRow *r = &idx->funcs[i];
        CHKRC(marshal_text_index_set(h, funcs_id, i, "sid", r->sid), "func sid");
        CHKRC(marshal_text_index_set(h, funcs_id, i, "name", r->name), "func name");
        CHKRC(marshal_text_index_set(h, funcs_id, i, "file_sid", r->file_sid), "func file_sid");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "file_idx", r->file_idx), "func file_idx");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "line", r->line), "func line");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "col", r->col), "func col");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "end_line", r->end_line), "func end_line");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "is_public", r->is_public), "func is_public");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "is_static", r->is_static), "func is_static");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "is_definition", r->is_definition), "func is_definition");
        CHKRC(marshal_text_index_set(h, funcs_id, i, "return_spelling", r->return_spelling), "func return");
        CHKRC(marshal_text_index_set(h, funcs_id, i, "signature", r->signature), "func signature");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "src_start", r->src_start), "func src_start");
        CHKRC(marshal_uint32_index_set(h, funcs_id, i, "src_count", r->src_count), "func src_count");
    }
    for (i = 0; i < idx->edge_count; i++) {
        const EdgeRow *r = &idx->edges[i];
        CHKRC(marshal_text_index_set(h, edges_id, i, "sid", r->sid), "edge sid");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "kind", r->kind), "edge kind");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "from_fn", r->from_fn), "edge from_fn");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "to_fn", r->to_fn), "edge to_fn");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "struct_idx", r->struct_idx), "edge struct_idx");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "field_idx", r->field_idx), "edge field_idx");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "line", r->line), "edge line");
        CHKRC(marshal_uint32_index_set(h, edges_id, i, "col", r->col), "edge col");
        CHKRC(marshal_text_index_set(h, edges_id, i, "target_name", r->target_name), "edge target_name");
    }
    for (i = 0; i < idx->source_count; i++) {
        const SourceRow *r = &idx->sources[i];
        CHKRC(marshal_text_index_set(h, srcs_id, i, "sid", r->sid), "src sid");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "fn_idx", r->fn_idx), "src fn_idx");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "kind", r->kind), "src kind");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "line", r->line), "src line");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "col", r->col), "src col");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "in_loop", r->in_loop), "src in_loop");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "in_branch", r->in_branch), "src in_branch");
        CHKRC(marshal_uint32_index_set(h, srcs_id, i, "grouped_count", r->grouped_count ? r->grouped_count : 1), "src grouped_count");
        CHKRC(marshal_text_index_set(h, srcs_id, i, "text", r->text), "src text");
    }

    for (i = 0; i < idx->cluster_count; i++) {
        const ClusterRow *r = &idx->clusters[i];
        CHKRC(marshal_text_index_set(h, clusters_id, i, "sid", r->sid), "cluster sid");
        CHKRC(marshal_text_index_set(h, clusters_id, i, "name", r->name), "cluster name");
        CHKRC(marshal_uint32_index_set(h, clusters_id, i, "file_count", r->file_count), "cluster file_count");
        CHKRC(marshal_uint32_index_set(h, clusters_id, i, "internal_weight", r->internal_weight), "cluster internal_weight");
        CHKRC(marshal_uint32_index_set(h, clusters_id, i, "external_weight", r->external_weight), "cluster external_weight");
        CHKRC(marshal_uint32_index_set(h, clusters_id, i, "modularity_x1000", r->modularity_x1000), "cluster modularity");
    }

    CHK(marshal_handle_write_to_file(h, (char *)path) == TRUE, "marshal write to file failed");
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

static void sb_append_source_slice(StrBuf *sb, const char *path, uint32_t start_ln, uint32_t end_ln) {
    if (!path || !path[0] || start_ln == 0 || end_ln < start_ln) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    sb_puts(sb, "```c\n");
    char line[1024];
    uint32_t ln = 0;
    while (fgets(line, sizeof(line), f)) {
        ln++;
        if (ln > end_ln) break;
        if (ln >= start_ln) sb_puts(sb, line);
    }
    sb_puts(sb, "```\n");
    fclose(f);
}

long core_pack_prompt(const CodebaseIndex *idx, const Annotation *annots, int n_annots,
                      char *out_buf, size_t out_cap) {
    if (!idx || !annots || n_annots <= 0 || !out_buf || out_cap == 0) return -1;
    StrBuf sb = { out_buf, out_cap, 0 };
    out_buf[0] = '\0';
    sb_puts(&sb, "# Codebase Context\n\n");

    uint8_t *mentioned_fn = calloc(idx->function_count ? idx->function_count : 1, 1);

    for (int a = 0; a < n_annots; a++) {
        const Annotation *an = &annots[a];
        if (an->field_idx != INDEX_INVALID_IDX && an->field_idx < idx->field_count) {
            const FieldRow *f = &idx->fields[an->field_idx];
            sb_printf(&sb, "## Field `%s` (`%s`, +%u, %uB)\n", f->sid, f->type_spelling, f->offset, f->size_bytes);
            if (an->note[0]) sb_printf(&sb, "> **Note:** %s\n\n", an->note);
            uint8_t *seen_fn = calloc(idx->function_count ? idx->function_count : 1, 1);
            int any = 0;
            for (uint32_t e = 0; e < idx->edge_count; e++) {
                const EdgeRow *ed = &idx->edges[e];
                if (ed->field_idx == an->field_idx && ed->from_fn < idx->function_count) {
                    if (seen_fn && seen_fn[ed->from_fn]) continue;
                    if (seen_fn) seen_fn[ed->from_fn] = 1;
                    if (!any) { sb_puts(&sb, "- **Accessed by:** "); any = 1; }
                    else sb_puts(&sb, ", ");
                    const FuncRow *ff = &idx->funcs[ed->from_fn];
                    sb_printf(&sb, "%s `%s` (`%s:%u`)", edge_kind_name(ed->kind), ff->name,
                              short_file_label(idx, ff->file_idx, ff->file_sid), ed->line);
                }
            }
            if (any) sb_puts(&sb, "\n");
            free(seen_fn);
        } else if (an->struct_idx != INDEX_INVALID_IDX && an->struct_idx < idx->struct_count) {
            const StructRow *s = &idx->structs[an->struct_idx];
            sb_printf(&sb, "## Struct `%s` — `%s:%u` (%u bytes)\n",
                      s->name, short_file_label(idx, s->file_idx, s->file_sid), s->line, s->size_bytes);
            if (an->note[0]) sb_printf(&sb, "> **Note:** %s\n\n", an->note);
            sb_puts(&sb, "```c\nstruct ");
            sb_puts(&sb, s->name);
            sb_puts(&sb, " {\n");
            for (uint32_t k = 0; k < s->field_count; k++) {
                uint32_t fi = s->field_start + k;
                if (fi < idx->field_count)
                    sb_printf(&sb, "    %s %s; /* +%u, %uB */\n", idx->fields[fi].type_spelling,
                              idx->fields[fi].name, idx->fields[fi].offset, idx->fields[fi].size_bytes);
            }
            sb_puts(&sb, "};\n```\n");
        } else if (an->fn_idx != INDEX_INVALID_IDX && an->fn_idx < idx->function_count) {
            const FuncRow *fn = &idx->funcs[an->fn_idx];
            if (mentioned_fn) mentioned_fn[an->fn_idx] = 1;
            sb_printf(&sb, "## Function `%s` — `%s:%u-%u`\n",
                      fn->name, short_file_label(idx, fn->file_idx, fn->file_sid), fn->line, fn->end_line);
            if (an->note[0]) sb_printf(&sb, "> **Note:** %s\n\n", an->note);

            if (fn->file_idx < idx->file_count && fn->line > 0 && fn->end_line >= fn->line) {
                sb_append_source_slice(&sb, idx->files[fn->file_idx].path, fn->line, fn->end_line);
            } else {
                sb_printf(&sb, "```c\n%s;\n```\n", fn->signature);
            }

            /* Deduplicated Callers & Callees with file paths */
            uint8_t *seen_caller = calloc(idx->function_count ? idx->function_count : 1, 1);
            uint8_t *seen_callee = calloc(idx->function_count ? idx->function_count : 1, 1);
            int n_callers = 0, n_callees = 0;
            for (uint32_t e = 0; e < idx->edge_count; e++) {
                const EdgeRow *ed = &idx->edges[e];
                if (ed->kind != EDGE_CALL) continue;
                if (ed->to_fn == an->fn_idx && ed->from_fn < idx->function_count &&
                    ed->from_fn != an->fn_idx && seen_caller && !seen_caller[ed->from_fn]) {
                    seen_caller[ed->from_fn] = 1;
                    if (mentioned_fn) mentioned_fn[ed->from_fn] = 1;
                    const FuncRow *c = &idx->funcs[ed->from_fn];
                    sb_puts(&sb, n_callers == 0 ? "- **Called by:** " : ", ");
                    sb_printf(&sb, "`%s` (`%s`)", c->name, short_file_label(idx, c->file_idx, c->file_sid));
                    n_callers++;
                }
            }
            if (n_callers > 0) sb_puts(&sb, "\n");
            for (uint32_t e = 0; e < idx->edge_count; e++) {
                const EdgeRow *ed = &idx->edges[e];
                if (ed->kind != EDGE_CALL) continue;
                if (ed->from_fn == an->fn_idx && ed->to_fn < idx->function_count &&
                    ed->to_fn != an->fn_idx && seen_callee && !seen_callee[ed->to_fn]) {
                    seen_callee[ed->to_fn] = 1;
                    if (mentioned_fn) mentioned_fn[ed->to_fn] = 1;
                    const FuncRow *c = &idx->funcs[ed->to_fn];
                    sb_puts(&sb, n_callees == 0 ? "- **Calls:** " : ", ");
                    sb_printf(&sb, "`%s` (`%s`)", c->name, short_file_label(idx, c->file_idx, c->file_sid));
                    n_callees++;
                }
            }
            if (n_callees > 0) sb_puts(&sb, "\n");
            free(seen_caller);
            free(seen_callee);
        } else if (an->edge_idx >= 0 && (uint32_t)an->edge_idx < idx->edge_count) {
            const EdgeRow *ed = &idx->edges[an->edge_idx];
            sb_printf(&sb, "## Edge `%s` (%s at line %u)\n", ed->sid, edge_kind_name(ed->kind), ed->line);
            if (an->note[0]) sb_printf(&sb, "> **Note:** %s\n\n", an->note);
            if (ed->from_fn < idx->function_count) {
                const FuncRow *f = &idx->funcs[ed->from_fn];
                sb_printf(&sb, "- **From:** `%s` (`%s`)\n", f->name, short_file_label(idx, f->file_idx, f->file_sid));
            }
            if (ed->to_fn < idx->function_count) {
                const FuncRow *t = &idx->funcs[ed->to_fn];
                sb_printf(&sb, "- **To:** `%s` (`%s`)\n", t->name, short_file_label(idx, t->file_idx, t->file_sid));
            }
        }
        sb_puts(&sb, "\n");
    }

    /* Personalized PageRank context ranking — strictly excluding already-mentioned functions */
    if (idx->function_count > 1) {
        uint32_t nf = idx->function_count;
        double *pr = calloc(nf, sizeof(double));
        double *next = calloc(nf, sizeof(double));
        double *seed = calloc(nf, sizeof(double));
        uint32_t *outdeg = calloc(nf, sizeof(uint32_t));
        if (pr && next && seed && outdeg) {
            int nseed = 0;
            for (int a = 0; a < n_annots; a++) {
                if (annots[a].fn_idx < nf) { seed[annots[a].fn_idx] = 1.0; nseed++; }
            }
            if (nseed > 0) {
                for (uint32_t i = 0; i < nf; i++) { seed[i] /= (double)nseed; pr[i] = seed[i]; }
                for (uint32_t e = 0; e < idx->edge_count; e++) {
                    const EdgeRow *ed = &idx->edges[e];
                    if (ed->kind == EDGE_CALL && ed->from_fn < nf && ed->to_fn < nf) {
                        outdeg[ed->from_fn]++;
                        outdeg[ed->to_fn]++;
                    }
                }
                for (int it = 0; it < 12; it++) {
                    for (uint32_t i = 0; i < nf; i++) next[i] = 0.15 * seed[i];
                    for (uint32_t e = 0; e < idx->edge_count; e++) {
                        const EdgeRow *ed = &idx->edges[e];
                        if (ed->kind == EDGE_CALL && ed->from_fn < nf && ed->to_fn < nf) {
                            if (outdeg[ed->from_fn]) next[ed->to_fn] += 0.85 * pr[ed->from_fn] / (double)outdeg[ed->from_fn];
                            if (outdeg[ed->to_fn])   next[ed->from_fn] += 0.85 * pr[ed->to_fn] / (double)outdeg[ed->to_fn];
                        }
                    }
                    memcpy(pr, next, nf * sizeof(double));
                }
                int header_printed = 0;
                for (int top = 0; top < 5; top++) {
                    uint32_t best = INDEX_INVALID_IDX;
                    double best_v = 1e-6;
                    for (uint32_t i = 0; i < nf; i++) {
                        if (mentioned_fn && mentioned_fn[i]) continue;
                        if (pr[i] > best_v) { best_v = pr[i]; best = i; }
                    }
                    if (best == INDEX_INVALID_IDX) break;
                    if (!header_printed) {
                        sb_puts(&sb, "## Related Context (PageRank)\n");
                        header_printed = 1;
                    }
                    const FuncRow *bf = &idx->funcs[best];
                    sb_printf(&sb, "- `%s` (`%s`) — `%s`\n", bf->name,
                              short_file_label(idx, bf->file_idx, bf->file_sid), bf->signature);
                    if (mentioned_fn) mentioned_fn[best] = 1;
                    pr[best] = 0.0;
                }
                if (header_printed) sb_puts(&sb, "\n");
            }
        }
        free(pr); free(next); free(seed); free(outdeg);
    }
    free(mentioned_fn);
    return (long)sb.len;
}

long core_estimate_tokens(const char *text) {
    return text ? (long)(strlen(text) / 4) : 0;
}

int core_clipboard_copy(const char *text) {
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
}
