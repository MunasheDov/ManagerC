/*
 * core.c — Native binary index/diff/pins I/O (MCIDX/MCDIF/MCPIN),
 *          shared project scanner helpers, prompt packing, and mmap I/O.
 */
#include <ctype.h>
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

#define CHK(cond, msg) do { \
    if (!(cond)) { \
        if (errmsg && ecap) snprintf(errmsg, ecap, "%s", (msg)); \
        goto fail; \
    } \
} while (0)

/* ------------------------------------------------------------------ */
/* Little-endian encoding & growable byte/string buffers               */
/* ------------------------------------------------------------------ */

static inline void put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static inline void put_u64(uint8_t *p, uint64_t v) {
    put_u32(p, (uint32_t)(v & 0xFFFFFFFFu));
    put_u32(p + 4, (uint32_t)(v >> 32));
}

static inline uint32_t get_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t get_u64(const uint8_t *p) {
    return (uint64_t)get_u32(p) | ((uint64_t)get_u32(p + 4) << 32);
}

typedef struct {
    uint8_t *data;
    size_t   len;
    size_t   cap;
    int      oom;
} ByteBuf;

static int bb_reserve(ByteBuf *b, size_t extra) {
    if (b->oom) return 0;
    if (extra > SIZE_MAX - b->len) { b->oom = 1; return 0; }
    size_t need = b->len + extra;
    if (need <= b->cap) return 1;
    size_t nc = b->cap ? b->cap : 4096;
    while (nc < need) {
        if (nc > SIZE_MAX / 2) { nc = need; break; }
        nc *= 2;
    }
    uint8_t *p = (uint8_t *)realloc(b->data, nc);
    if (!p) { b->oom = 1; return 0; }
    b->data = p;
    b->cap = nc;
    return 1;
}

static void bb_u32(ByteBuf *b, uint32_t v) {
    if (!bb_reserve(b, 4)) return;
    put_u32(b->data + b->len, v);
    b->len += 4;
}

static void bb_bytes(ByteBuf *b, const void *src, size_t n) {
    if (!n || !bb_reserve(b, n)) return;
    memcpy(b->data + b->len, src, n);
    b->len += n;
}

/* Deduplicating NUL-terminated string pool (offset 0 is always ""). */
typedef struct {
    ByteBuf   buf;
    uint32_t *slots; /* hash table storing (offset + 1); 0 = empty */
    uint32_t  mask;
    uint32_t  count;
} StrPool;

static uint32_t fnv1a_mem(const char *s, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        h ^= (uint8_t)s[i];
        h *= 16777619u;
    }
    return h;
}

static int sp_init(StrPool *sp) {
    memset(sp, 0, sizeof(*sp));
    if (!bb_reserve(&sp->buf, 1024)) return 0;
    sp->buf.data[sp->buf.len++] = '\0'; /* offset 0 = "" */
    uint32_t cap = 1024;
    sp->slots = (uint32_t *)calloc(cap, sizeof(uint32_t));
    if (!sp->slots) { free(sp->buf.data); sp->buf.data = NULL; return 0; }
    sp->mask = cap - 1;
    return 1;
}

static void sp_free(StrPool *sp) {
    free(sp->buf.data);
    free(sp->slots);
    memset(sp, 0, sizeof(*sp));
}

static int sp_grow(StrPool *sp) {
    uint32_t ncap = (sp->mask + 1) * 2;
    uint32_t *ns = (uint32_t *)calloc(ncap, sizeof(uint32_t));
    if (!ns) { sp->buf.oom = 1; return 0; }
    uint32_t nmask = ncap - 1;
    for (uint32_t i = 0; i <= sp->mask; i++) {
        uint32_t v = sp->slots[i];
        if (!v) continue;
        uint32_t off = v - 1;
        const char *s = (const char *)sp->buf.data + off;
        uint32_t idx = fnv1a_mem(s, strlen(s)) & nmask;
        while (ns[idx]) idx = (idx + 1) & nmask;
        ns[idx] = v;
    }
    free(sp->slots);
    sp->slots = ns;
    sp->mask = nmask;
    return 1;
}

static uint32_t sp_intern(StrPool *sp, const char *s) {
    if (!s || !s[0] || sp->buf.oom) return 0;
    size_t n = strlen(s);
    if ((sp->count + 1) * 10 >= (sp->mask + 1) * 7) {
        if (!sp_grow(sp)) return 0;
    }
    uint32_t h = fnv1a_mem(s, n);
    uint32_t idx = h & sp->mask;
    while (sp->slots[idx]) {
        uint32_t off = sp->slots[idx] - 1;
        const char *cand = (const char *)sp->buf.data + off;
        if (memcmp(cand, s, n + 1) == 0) return off;
        idx = (idx + 1) & sp->mask;
    }
    if (sp->buf.len > UINT32_MAX - n - 1) { sp->buf.oom = 1; return 0; }
    uint32_t off = (uint32_t)sp->buf.len;
    bb_bytes(&sp->buf, s, n + 1);
    if (sp->buf.oom) return 0;
    sp->slots[idx] = off + 1;
    sp->count++;
    return off;
}

static int read_pool_str(const uint8_t *pool, size_t pool_size, uint32_t off,
                         char *dst, size_t dst_cap) {
    if (!dst || !dst_cap) return 0;
    if (off >= pool_size) return 0;
    const uint8_t *p = pool + off;
    size_t avail = pool_size - off;
    const uint8_t *nul = (const uint8_t *)memchr(p, 0, avail);
    if (!nul) return 0;
    size_t len = (size_t)(nul - p);
    if (len >= dst_cap) len = dst_cap - 1;
    if (len > 0) memcpy(dst, p, len);
    dst[len] = '\0';
    return 1;
}

/* Atomic file publish: write temp file, close, then replace destination. */
static int publish_file(const char *path, const void *buf, size_t len) {
#ifdef _WIN32
    static volatile LONG s_seq = 0;
    LONG seq = InterlockedIncrement(&s_seq);
    size_t n = strlen(path) + 48;
    char *tmp = (char *)malloc(n);
    if (!tmp) return 0;
    snprintf(tmp, n, "%s.%lu.%ld.tmp", path, (unsigned long)GetCurrentProcessId(), (long)seq);
    FILE *f = fopen(tmp, "wb");
    int ok = f && (len == 0 || fwrite(buf, 1, len, f) == len);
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
    size_t n = strlen(path) + sizeof(".XXXXXX");
    char *tmp = (char *)malloc(n);
    if (!tmp) return 0;
    snprintf(tmp, n, "%s.XXXXXX", path);
    int fd = mkstemp(tmp);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "wb");
    int ok = f && (len == 0 || fwrite(buf, 1, len, f) == len);
    if (f) { if (fclose(f) != 0) ok = 0; }
    else if (fd >= 0) close(fd);
    if (ok) ok = (rename(tmp, path) == 0);
    if (!ok && fd >= 0) unlink(tmp);
    free(tmp);
    return ok;
#endif
}

/* ------------------------------------------------------------------ */
/* MCIDX v3: CodebaseIndex binary serialization                        */
/* ------------------------------------------------------------------ */

enum {
    MCIDX_SEC_FILES    = 0,
    MCIDX_SEC_STRUCTS  = 1,
    MCIDX_SEC_FIELDS   = 2,
    MCIDX_SEC_FUNCS    = 3,
    MCIDX_SEC_EDGES    = 4,
    MCIDX_SEC_SOURCES  = 5,
    MCIDX_SEC_CLUSTERS = 6,
    MCIDX_SEC_GSTR     = 7,
    MCIDX_SEC_SSTR     = 8,
    MCIDX_NUM_SECTIONS = 9,
    MCIDX_HEADER_SIZE  = 48 + MCIDX_NUM_SECTIONS * 16 /* 192 bytes */
};

static const uint8_t k_mcidx_magic[8] = {'M','C','I','D','X',0,0,0};
static const uint8_t k_mcdif_magic[8] = {'M','C','D','I','F',0,0,0};
static const uint8_t k_mcpin_magic[8] = {'M','C','P','I','N',0,0,0};

static int check_section(size_t file_size, uint64_t off, uint64_t sz,
                         uint32_t count, size_t row_bytes) {
    if (off < MCIDX_HEADER_SIZE || off > file_size || sz > file_size - off) return 0;
    if (row_bytes > 0) {
        if ((uint64_t)count * (uint64_t)row_bytes != sz) return 0;
    }
    return 1;
}

static int load_index(const char *path, CodebaseIndex *out, char *errmsg, size_t ecap, int graph_only) {
    McMappedFile map = {0};
    int ok = 0;
    memset(out, 0, sizeof(*out));
    CHK(mc_mmap_open(path, &map) && map.size >= MCIDX_HEADER_SIZE, "cannot map or truncated index file");

    const uint8_t *base = (const uint8_t *)map.data;
    CHK(memcmp(base, k_mcidx_magic, 8) == 0, "invalid index magic");
    uint32_t version = get_u32(base + 8);
    CHK(version == INDEX_VERSION, "unsupported index version");
    out->generated_at = get_u32(base + 12);

    uint32_t counts[7];
    for (int i = 0; i < 7; i++) counts[i] = get_u32(base + 16 + (size_t)i * 4);

    uint64_t sec_off[MCIDX_NUM_SECTIONS], sec_sz[MCIDX_NUM_SECTIONS];
    for (int i = 0; i < MCIDX_NUM_SECTIONS; i++) {
        sec_off[i] = get_u64(base + 48 + (size_t)i * 16);
        sec_sz[i]  = get_u64(base + 48 + (size_t)i * 16 + 8);
    }

    static const size_t row_bytes[7] = {
        5 * 4, 12 * 4, 7 * 4, 14 * 4, 9 * 4, 9 * 4, 6 * 4
    };
    for (int i = 0; i < 7; i++) {
        CHK(check_section(map.size, sec_off[i], sec_sz[i], counts[i], row_bytes[i]),
            "corrupt table section bounds");
    }
    CHK(check_section(map.size, sec_off[MCIDX_SEC_SSTR], sec_sz[MCIDX_SEC_SSTR], 0, 0) &&
        sec_sz[MCIDX_SEC_SSTR] >= 1,
        "corrupt source string pool bounds");
    CHK(check_section(map.size, sec_off[MCIDX_SEC_GSTR], sec_sz[MCIDX_SEC_GSTR], 0, 0) &&
        sec_sz[MCIDX_SEC_GSTR] >= 1 &&
        base[sec_off[MCIDX_SEC_GSTR]] == 0 &&
        base[sec_off[MCIDX_SEC_GSTR] + sec_sz[MCIDX_SEC_GSTR] - 1] == 0,
        "corrupt graph string pool");

    const uint8_t *gstr = base + sec_off[MCIDX_SEC_GSTR];
    size_t gstr_sz = (size_t)sec_sz[MCIDX_SEC_GSTR];

    out->file_count     = counts[0];
    out->struct_count   = counts[1];
    out->field_count    = counts[2];
    out->function_count = counts[3];
    out->edge_count     = counts[4];
    out->source_count   = graph_only ? 0u : counts[5];
    out->cluster_count  = counts[6];

    if (out->file_count) {
        out->files = (FileRow *)calloc(out->file_count, sizeof(FileRow));
        CHK(out->files, "oom files");
        const uint8_t *p = base + sec_off[MCIDX_SEC_FILES];
        for (uint32_t i = 0; i < out->file_count; i++, p += 20) {
            FileRow *r = &out->files[i];
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 0), r->sid, sizeof(r->sid)), "bad file sid");
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 4), r->path, sizeof(r->path)), "bad file path");
            r->is_header = get_u32(p + 8);
            r->tu_count  = get_u32(p + 12);
            r->cluster   = get_u32(p + 16);
        }
    }

    if (out->struct_count) {
        out->structs = (StructRow *)calloc(out->struct_count, sizeof(StructRow));
        CHK(out->structs, "oom structs");
        const uint8_t *p = base + sec_off[MCIDX_SEC_STRUCTS];
        for (uint32_t i = 0; i < out->struct_count; i++, p += 48) {
            StructRow *r = &out->structs[i];
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 0), r->sid, sizeof(r->sid)), "bad struct sid");
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 4), r->name, sizeof(r->name)), "bad struct name");
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 8), r->file_sid, sizeof(r->file_sid)), "bad struct file_sid");
            r->file_idx    = get_u32(p + 12);
            r->line        = get_u32(p + 16);
            r->col         = get_u32(p + 20);
            r->is_public   = get_u32(p + 24);
            r->is_opaque   = get_u32(p + 28);
            r->size_bytes  = get_u32(p + 32);
            r->align_bytes = get_u32(p + 36);
            r->field_count = get_u32(p + 40);
            r->field_start = get_u32(p + 44);
        }
    }

    if (out->field_count) {
        out->fields = (FieldRow *)calloc(out->field_count, sizeof(FieldRow));
        CHK(out->fields, "oom fields");
        const uint8_t *p = base + sec_off[MCIDX_SEC_FIELDS];
        for (uint32_t i = 0; i < out->field_count; i++, p += 28) {
            FieldRow *r = &out->fields[i];
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 0), r->sid, sizeof(r->sid)), "bad field sid");
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 4), r->name, sizeof(r->name)), "bad field name");
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 8), r->type_spelling, sizeof(r->type_spelling)), "bad field type");
            r->offset         = get_u32(p + 12);
            r->size_bytes     = get_u32(p + 16);
            r->is_bitfield    = get_u32(p + 20);
            r->bitfield_width = get_u32(p + 24);
        }
    }

    if (out->function_count) {
        out->funcs = (FuncRow *)calloc(out->function_count, sizeof(FuncRow));
        CHK(out->funcs, "oom funcs");
        const uint8_t *p = base + sec_off[MCIDX_SEC_FUNCS];
        for (uint32_t i = 0; i < out->function_count; i++, p += 56) {
            FuncRow *r = &out->funcs[i];
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 0), r->sid, sizeof(r->sid)), "bad func sid");
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 4), r->name, sizeof(r->name)), "bad func name");
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 8), r->file_sid, sizeof(r->file_sid)), "bad func file_sid");
            r->file_idx      = get_u32(p + 12);
            r->line          = get_u32(p + 16);
            r->col           = get_u32(p + 20);
            r->end_line      = get_u32(p + 24);
            r->is_public     = get_u32(p + 28);
            r->is_static     = get_u32(p + 32);
            r->is_definition = get_u32(p + 36);
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 40), r->return_spelling, sizeof(r->return_spelling)), "bad func ret");
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 44), r->signature, sizeof(r->signature)), "bad func sig");
            r->src_start = graph_only ? 0u : get_u32(p + 48);
            r->src_count = graph_only ? 0u : get_u32(p + 52);
        }
    }

    if (out->edge_count) {
        out->edges = (EdgeRow *)calloc(out->edge_count, sizeof(EdgeRow));
        CHK(out->edges, "oom edges");
        const uint8_t *p = base + sec_off[MCIDX_SEC_EDGES];
        for (uint32_t i = 0; i < out->edge_count; i++, p += 36) {
            EdgeRow *r = &out->edges[i];
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 0), r->sid, sizeof(r->sid)), "bad edge sid");
            r->kind       = get_u32(p + 4);
            r->from_fn    = get_u32(p + 8);
            r->to_fn      = get_u32(p + 12);
            r->struct_idx = get_u32(p + 16);
            r->field_idx  = get_u32(p + 20);
            r->line       = get_u32(p + 24);
            r->col        = get_u32(p + 28);
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 32), r->target_name, sizeof(r->target_name)), "bad edge target");
        }
    }

    if (out->cluster_count) {
        out->clusters = (ClusterRow *)calloc(out->cluster_count, sizeof(ClusterRow));
        CHK(out->clusters, "oom clusters");
        const uint8_t *p = base + sec_off[MCIDX_SEC_CLUSTERS];
        for (uint32_t i = 0; i < out->cluster_count; i++, p += 24) {
            ClusterRow *r = &out->clusters[i];
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 0), r->sid, sizeof(r->sid)), "bad cluster sid");
            CHK(read_pool_str(gstr, gstr_sz, get_u32(p + 4), r->name, sizeof(r->name)), "bad cluster name");
            r->file_count       = get_u32(p + 8);
            r->internal_weight  = get_u32(p + 12);
            r->external_weight  = get_u32(p + 16);
            r->modularity_x1000 = get_u32(p + 20);
        }
    }

    if (!graph_only && out->source_count) {
        CHK(check_section(map.size, sec_off[MCIDX_SEC_SSTR], sec_sz[MCIDX_SEC_SSTR], 0, 0) &&
            sec_sz[MCIDX_SEC_SSTR] >= 1 &&
            base[sec_off[MCIDX_SEC_SSTR]] == 0 &&
            base[sec_off[MCIDX_SEC_SSTR] + sec_sz[MCIDX_SEC_SSTR] - 1] == 0,
            "corrupt source string pool");
        const uint8_t *sstr = base + sec_off[MCIDX_SEC_SSTR];
        size_t sstr_sz = (size_t)sec_sz[MCIDX_SEC_SSTR];
        out->sources = (SourceRow *)calloc(out->source_count, sizeof(SourceRow));
        CHK(out->sources, "oom sources");
        const uint8_t *p = base + sec_off[MCIDX_SEC_SOURCES];
        for (uint32_t i = 0; i < out->source_count; i++, p += 36) {
            SourceRow *r = &out->sources[i];
            CHK(read_pool_str(sstr, sstr_sz, get_u32(p + 0), r->sid, sizeof(r->sid)), "bad src sid");
            r->fn_idx        = get_u32(p + 4);
            r->kind          = get_u32(p + 8);
            r->line          = get_u32(p + 12);
            r->col           = get_u32(p + 16);
            r->in_loop       = get_u32(p + 20);
            r->in_branch     = get_u32(p + 24);
            r->grouped_count = get_u32(p + 28);
            CHK(read_pool_str(sstr, sstr_sz, get_u32(p + 32), r->text, sizeof(r->text)), "bad src text");
        }
    }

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

int core_write_index(const char *path, const CodebaseIndex *idx, char *errmsg, size_t ecap) {
    ByteBuf out = {0};
    StrPool gstr = {0}, sstr = {0};
    int ok = 0;

    CHK(idx && path && path[0], "invalid arguments");
    CHK(sp_init(&gstr) && sp_init(&sstr), "oom string pools");

    uint8_t zero_hdr[MCIDX_HEADER_SIZE];
    memset(zero_hdr, 0, sizeof(zero_hdr));
    bb_bytes(&out, zero_hdr, sizeof(zero_hdr));

    uint64_t sec_off[MCIDX_NUM_SECTIONS] = {0};
    uint64_t sec_sz[MCIDX_NUM_SECTIONS]  = {0};

    /* 0: files */
    sec_off[MCIDX_SEC_FILES] = out.len;
    for (uint32_t i = 0; i < idx->file_count; i++) {
        const FileRow *r = &idx->files[i];
        bb_u32(&out, sp_intern(&gstr, r->sid));
        bb_u32(&out, sp_intern(&gstr, r->path));
        bb_u32(&out, r->is_header);
        bb_u32(&out, r->tu_count);
        bb_u32(&out, r->cluster);
    }
    sec_sz[MCIDX_SEC_FILES] = out.len - sec_off[MCIDX_SEC_FILES];

    /* 1: structs */
    sec_off[MCIDX_SEC_STRUCTS] = out.len;
    for (uint32_t i = 0; i < idx->struct_count; i++) {
        const StructRow *r = &idx->structs[i];
        bb_u32(&out, sp_intern(&gstr, r->sid));
        bb_u32(&out, sp_intern(&gstr, r->name));
        bb_u32(&out, sp_intern(&gstr, r->file_sid));
        bb_u32(&out, r->file_idx);
        bb_u32(&out, r->line);
        bb_u32(&out, r->col);
        bb_u32(&out, r->is_public);
        bb_u32(&out, r->is_opaque);
        bb_u32(&out, r->size_bytes);
        bb_u32(&out, r->align_bytes);
        bb_u32(&out, r->field_count);
        bb_u32(&out, r->field_start);
    }
    sec_sz[MCIDX_SEC_STRUCTS] = out.len - sec_off[MCIDX_SEC_STRUCTS];

    /* 2: fields */
    sec_off[MCIDX_SEC_FIELDS] = out.len;
    for (uint32_t i = 0; i < idx->field_count; i++) {
        const FieldRow *r = &idx->fields[i];
        bb_u32(&out, sp_intern(&gstr, r->sid));
        bb_u32(&out, sp_intern(&gstr, r->name));
        bb_u32(&out, sp_intern(&gstr, r->type_spelling));
        bb_u32(&out, r->offset);
        bb_u32(&out, r->size_bytes);
        bb_u32(&out, r->is_bitfield);
        bb_u32(&out, r->bitfield_width);
    }
    sec_sz[MCIDX_SEC_FIELDS] = out.len - sec_off[MCIDX_SEC_FIELDS];

    /* 3: functions */
    sec_off[MCIDX_SEC_FUNCS] = out.len;
    for (uint32_t i = 0; i < idx->function_count; i++) {
        const FuncRow *r = &idx->funcs[i];
        bb_u32(&out, sp_intern(&gstr, r->sid));
        bb_u32(&out, sp_intern(&gstr, r->name));
        bb_u32(&out, sp_intern(&gstr, r->file_sid));
        bb_u32(&out, r->file_idx);
        bb_u32(&out, r->line);
        bb_u32(&out, r->col);
        bb_u32(&out, r->end_line);
        bb_u32(&out, r->is_public);
        bb_u32(&out, r->is_static);
        bb_u32(&out, r->is_definition);
        bb_u32(&out, sp_intern(&gstr, r->return_spelling));
        bb_u32(&out, sp_intern(&gstr, r->signature));
        bb_u32(&out, r->src_start);
        bb_u32(&out, r->src_count);
    }
    sec_sz[MCIDX_SEC_FUNCS] = out.len - sec_off[MCIDX_SEC_FUNCS];

    /* 4: edges */
    sec_off[MCIDX_SEC_EDGES] = out.len;
    for (uint32_t i = 0; i < idx->edge_count; i++) {
        const EdgeRow *r = &idx->edges[i];
        bb_u32(&out, sp_intern(&gstr, r->sid));
        bb_u32(&out, r->kind);
        bb_u32(&out, r->from_fn);
        bb_u32(&out, r->to_fn);
        bb_u32(&out, r->struct_idx);
        bb_u32(&out, r->field_idx);
        bb_u32(&out, r->line);
        bb_u32(&out, r->col);
        bb_u32(&out, sp_intern(&gstr, r->target_name));
    }
    sec_sz[MCIDX_SEC_EDGES] = out.len - sec_off[MCIDX_SEC_EDGES];

    /* 6: clusters (grouped before sources so graph pages stay contiguous) */
    sec_off[MCIDX_SEC_CLUSTERS] = out.len;
    for (uint32_t i = 0; i < idx->cluster_count; i++) {
        const ClusterRow *r = &idx->clusters[i];
        bb_u32(&out, sp_intern(&gstr, r->sid));
        bb_u32(&out, sp_intern(&gstr, r->name));
        bb_u32(&out, r->file_count);
        bb_u32(&out, r->internal_weight);
        bb_u32(&out, r->external_weight);
        bb_u32(&out, r->modularity_x1000);
    }
    sec_sz[MCIDX_SEC_CLUSTERS] = out.len - sec_off[MCIDX_SEC_CLUSTERS];

    /* 7: graph string pool */
    sec_off[MCIDX_SEC_GSTR] = out.len;
    bb_bytes(&out, gstr.buf.data, gstr.buf.len);
    sec_sz[MCIDX_SEC_GSTR] = gstr.buf.len;

    /* 5: sources (placed after graph so core_load_graph never faults these pages) */
    sec_off[MCIDX_SEC_SOURCES] = out.len;
    for (uint32_t i = 0; i < idx->source_count; i++) {
        const SourceRow *r = &idx->sources[i];
        bb_u32(&out, sp_intern(&sstr, r->sid));
        bb_u32(&out, r->fn_idx);
        bb_u32(&out, r->kind);
        bb_u32(&out, r->line);
        bb_u32(&out, r->col);
        bb_u32(&out, r->in_loop);
        bb_u32(&out, r->in_branch);
        bb_u32(&out, r->grouped_count ? r->grouped_count : 1u);
        bb_u32(&out, sp_intern(&sstr, r->text));
    }
    sec_sz[MCIDX_SEC_SOURCES] = out.len - sec_off[MCIDX_SEC_SOURCES];

    /* 8: source string pool */
    sec_off[MCIDX_SEC_SSTR] = out.len;
    bb_bytes(&out, sstr.buf.data, sstr.buf.len);
    sec_sz[MCIDX_SEC_SSTR] = sstr.buf.len;

    CHK(!out.oom && !gstr.buf.oom && !sstr.buf.oom, "out of memory serializing index");

    /* Patch header */
    memcpy(out.data, k_mcidx_magic, 8);
    put_u32(out.data + 8,  INDEX_VERSION);
    put_u32(out.data + 12, idx->generated_at);
    put_u32(out.data + 16, idx->file_count);
    put_u32(out.data + 20, idx->struct_count);
    put_u32(out.data + 24, idx->field_count);
    put_u32(out.data + 28, idx->function_count);
    put_u32(out.data + 32, idx->edge_count);
    put_u32(out.data + 36, idx->source_count);
    put_u32(out.data + 40, idx->cluster_count);
    put_u32(out.data + 44, 0u);
    for (int i = 0; i < MCIDX_NUM_SECTIONS; i++) {
        put_u64(out.data + 48 + (size_t)i * 16,     sec_off[i]);
        put_u64(out.data + 48 + (size_t)i * 16 + 8, sec_sz[i]);
    }

    CHK(publish_file(path, out.data, out.len), "failed to write index file");
    ok = 1;
fail:
    free(out.data);
    sp_free(&gstr);
    sp_free(&sstr);
    return ok;
}

/* ------------------------------------------------------------------ */
/* MCDIF v1 & MCPIN v1 binary I/O                                      */
/* ------------------------------------------------------------------ */

enum { SIMPLE_HDR_SIZE = 32 }; /* magic[8], ver(4), count(4), str_off(8), str_sz(8) */

int core_write_diff(const char *path, const DiffEvent *events, uint32_t count,
                    char *errmsg, size_t ecap) {
    ByteBuf out = {0};
    StrPool sp = {0};
    int ok = 0;
    CHK(path && path[0] && sp_init(&sp), "invalid args or oom");

    uint8_t hdr[SIMPLE_HDR_SIZE] = {0};
    bb_bytes(&out, hdr, sizeof(hdr));
    for (uint32_t i = 0; i < count; i++) {
        bb_u32(&out, events[i].kind);
        bb_u32(&out, sp_intern(&sp, events[i].sid));
        bb_u32(&out, sp_intern(&sp, events[i].detail));
    }
    uint64_t str_off = out.len;
    bb_bytes(&out, sp.buf.data, sp.buf.len);
    CHK(!out.oom && !sp.buf.oom, "oom writing diff");

    memcpy(out.data, k_mcdif_magic, 8);
    put_u32(out.data + 8,  1u);
    put_u32(out.data + 12, count);
    put_u64(out.data + 16, str_off);
    put_u64(out.data + 24, sp.buf.len);
    CHK(publish_file(path, out.data, out.len), "failed to write diff file");
    ok = 1;
fail:
    free(out.data);
    sp_free(&sp);
    return ok;
}

int core_load_diff(const char *path, DiffEvent **out_events, uint32_t *out_count,
                   char *errmsg, size_t ecap) {
    McMappedFile map = {0};
    DiffEvent *evs = NULL;
    int ok = 0;
    if (out_events) *out_events = NULL;
    if (out_count) *out_count = 0;

    CHK(mc_mmap_open(path, &map) && map.size >= SIMPLE_HDR_SIZE, "cannot map diff file");
    const uint8_t *base = (const uint8_t *)map.data;
    CHK(memcmp(base, k_mcdif_magic, 8) == 0 && get_u32(base + 8) == 1u, "invalid diff header");
    uint32_t count = get_u32(base + 12);
    uint64_t str_off = get_u64(base + 16);
    uint64_t str_sz  = get_u64(base + 24);
    uint64_t tbl_end = SIMPLE_HDR_SIZE + (uint64_t)count * 12u;
    CHK(tbl_end <= map.size && str_off >= tbl_end && str_off <= map.size &&
        str_sz <= map.size - str_off && str_sz >= 1 &&
        base[str_off] == 0 && base[str_off + str_sz - 1] == 0, "corrupt diff bounds");

    if (count) {
        evs = (DiffEvent *)calloc(count, sizeof(DiffEvent));
        CHK(evs, "oom diff events");
        const uint8_t *p = base + SIMPLE_HDR_SIZE;
        const uint8_t *sp = base + str_off;
        for (uint32_t i = 0; i < count; i++, p += 12) {
            evs[i].kind = get_u32(p + 0);
            CHK(read_pool_str(sp, (size_t)str_sz, get_u32(p + 4), evs[i].sid, sizeof(evs[i].sid)), "bad diff sid");
            CHK(read_pool_str(sp, (size_t)str_sz, get_u32(p + 8), evs[i].detail, sizeof(evs[i].detail)), "bad diff detail");
        }
    }
    if (out_events) *out_events = evs; else free(evs);
    if (out_count) *out_count = count;
    ok = 1;
fail:
    if (!ok) free(evs);
    mc_mmap_close(&map);
    return ok;
}

int core_write_pins(const char *path, const PinRow *pins, uint32_t count) {
    ByteBuf out = {0};
    StrPool sp = {0};
    int ok = 0;
    if (!path || !path[0] || !sp_init(&sp)) return 0;

    uint8_t hdr[SIMPLE_HDR_SIZE] = {0};
    bb_bytes(&out, hdr, sizeof(hdr));
    for (uint32_t i = 0; i < count; i++) {
        bb_u32(&out, sp_intern(&sp, pins[i].sid));
        bb_u32(&out, pins[i].x_bits);
        bb_u32(&out, pins[i].y_bits);
        bb_u32(&out, pins[i].pos_pinned);
        bb_u32(&out, pins[i].tray_pinned);
        bb_u32(&out, pins[i].is_sync);
    }
    uint64_t str_off = out.len;
    bb_bytes(&out, sp.buf.data, sp.buf.len);
    if (!out.oom && !sp.buf.oom) {
        memcpy(out.data, k_mcpin_magic, 8);
        put_u32(out.data + 8,  1u);
        put_u32(out.data + 12, count);
        put_u64(out.data + 16, str_off);
        put_u64(out.data + 24, sp.buf.len);
        ok = publish_file(path, out.data, out.len);
    }
    free(out.data);
    sp_free(&sp);
    return ok;
}

int core_load_pins(const char *path, PinRow **out_pins, uint32_t *out_count) {
    McMappedFile map = {0};
    PinRow *rows = NULL;
    int ok = 0;
    if (out_pins) *out_pins = NULL;
    if (out_count) *out_count = 0;
    if (!mc_mmap_open(path, &map) || map.size < SIMPLE_HDR_SIZE) goto fail;

    const uint8_t *base = (const uint8_t *)map.data;
    if (memcmp(base, k_mcpin_magic, 8) != 0 || get_u32(base + 8) != 1u) goto fail;
    uint32_t count = get_u32(base + 12);
    uint64_t str_off = get_u64(base + 16);
    uint64_t str_sz  = get_u64(base + 24);
    uint64_t tbl_end = SIMPLE_HDR_SIZE + (uint64_t)count * 24u;
    if (tbl_end > map.size || str_off < tbl_end || str_off > map.size ||
        str_sz > map.size - str_off || str_sz < 1 ||
        base[str_off] != 0 || base[str_off + str_sz - 1] != 0) goto fail;

    if (count) {
        rows = (PinRow *)calloc(count, sizeof(PinRow));
        if (!rows) goto fail;
        const uint8_t *p = base + SIMPLE_HDR_SIZE;
        const uint8_t *sp = base + str_off;
        for (uint32_t i = 0; i < count; i++, p += 24) {
            if (!read_pool_str(sp, (size_t)str_sz, get_u32(p + 0), rows[i].sid, sizeof(rows[i].sid)))
                goto fail;
            rows[i].x_bits      = get_u32(p + 4);
            rows[i].y_bits      = get_u32(p + 8);
            rows[i].pos_pinned  = get_u32(p + 12);
            rows[i].tray_pinned = get_u32(p + 16);
            rows[i].is_sync     = get_u32(p + 20);
        }
    }
    if (out_pins) *out_pins = rows; else free(rows);
    if (out_count) *out_count = count;
    ok = 1;
fail:
    if (!ok) free(rows);
    mc_mmap_close(&map);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Shared project directory & extension classification                 */
/* ------------------------------------------------------------------ */

static int str_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

int mc_skip_scan_dir(const char *name, int is_unity_root, int has_src_sibling) {
    if (!name || !name[0]) return 1;
    static const char *const k_common[] = {
        ".git", ".managerc_tucache", "build", "builds", "bin", "obj", "exportedobj",
        ".gradle", "gradle", "target", ".idea", ".vs", ".vscode", ".consulo",
        ".external-build-work", ".venv", "venv", "__pycache__", "third_party",
        "node_modules", "library", "library_external", "temp", "logs", "usersettings",
        "memorycaptures", "profilercaptures", "recordings", "artifacts",
        "codecoverage", "serverdata", "steamworks-sdk", NULL
    };
    for (int i = 0; k_common[i]; i++) {
        if (str_eq_ci(name, k_common[i])) return 1;
    }
    if (has_src_sibling && str_eq_ci(name, "samples")) return 1;
    if (is_unity_root) {
        static const char *const k_unity[] = {
            "_packages", "plugins", "unity-ui-extensions",
            "ingamedebugconsole", "shadercontrol", "packages", NULL
        };
        for (int i = 0; k_unity[i]; i++) {
            if (str_eq_ci(name, k_unity[i])) return 1;
        }
    }
    return 0;
}

int mc_classify_src_ext(const char *path) {
    if (!path) return 0;
    const char *base = path;
    for (const char *p = path; *p; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    const char *dot = strrchr(base, '.');
    if (!dot || dot == base) return 0;
    if (str_eq_ci(dot, ".c") || str_eq_ci(dot, ".cpp") ||
        str_eq_ci(dot, ".cc") || str_eq_ci(dot, ".cxx")) return 1;
    if (str_eq_ci(dot, ".asm") || str_eq_ci(dot, ".inc") || str_eq_ci(dot, ".s") ||
        str_eq_ci(dot, ".uasm") || str_eq_ci(dot, ".py") || str_eq_ci(dot, ".cs") ||
        str_eq_ci(dot, ".java")) return 2;
    if (str_eq_ci(dot, ".h") || str_eq_ci(dot, ".hpp")) return 3;
    return 0;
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
        const char *bs = strrchr(p, '\\');
        if (bs && (!s || bs > s)) s = bs;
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
    char *bs = strrchr(out, '\\');
    if (bs && (!sl || bs > sl)) sl = bs;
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
