/*
 * introspect — parse C translation units with libclang and write a
 * codebase_index.marshal (schema: include/schema.h, design doc §3).
 *
 * Usage:
 *   introspect <compile_commands.json> <out.marshal> [--src-root DIR]
 *   introspect --files a.c b.c ... --out out.marshal
 *
 * From compile_commands.json each entry's file is parsed with its
 * command's args (minus -o/-c). Files are deduplicated by canonical
 * path; the same file appearing in several TUs is parsed once but its
 * FileRow.tu_count records how many TUs referenced it.
 *
 * Discovered per the design doc with Phase-1 scope flags:
 *   structs + fields (offset/sizeof/align/bitfields) from CXType layout,
 *   functions (decls + definitions, public vs static), call edges,
 *   field READ/MUTATE edges from body walks (member exprs on the LHS of
 *   assignments / ++/-- count as MUTATE, other member reads as READ),
 *   indirect edges for &fn taken as a value (function-pointer stores),
 *   port-row source lines (params, reads/writes, calls, returns,
 *   asserts) grouped by target with ?/↻ context flags.
 * Thread/process boundary colouring and clustering are Phase 2.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <limits.h>
#include <libgen.h>
#include <sys/stat.h>
#include <clang-c/Index.h>
#include "core.h"
#include "frontend.h"

/* ------------------------------------------------------------------ */
/* Small utilities                                                     */
/* ------------------------------------------------------------------ */

static void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) { fprintf(stderr, "introspect: out of memory\n"); exit(1); } return p; }
static void *xrealloc(void *p, size_t n) { void *q = realloc(p, n ? n : 1); if (!q) { fprintf(stderr, "introspect: out of memory\n"); exit(1); } return q; }
static char *xstrdup(const char *s) { char *p = strdup(s ? s : ""); if (!p) { fprintf(stderr, "introspect: out of memory\n"); exit(1); } return p; }
static char *xstrndup(const char *s, size_t n) { char *p = strndup(s, n); if (!p) { fprintf(stderr, "introspect: out of memory\n"); exit(1); } return p; }

static void copy_trunc(char *dst, size_t cap, const char *src) {
    if (!src) src = "";
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n); dst[n] = '\0';
}

/* Growable string buffer for reading whole files. */
typedef struct { char *buf; size_t len, cap; } SBuf;
static void sb_reserve(SBuf *b, size_t need) {
    if (b->len + need + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 4096;
        while (nc < b->len + need + 1) nc *= 2;
        b->buf = xrealloc(b->buf, nc); b->cap = nc;
    }
}
static void sb_addn(SBuf *b, const char *s, size_t n) { sb_reserve(b, n); memcpy(b->buf + b->len, s, n); b->len += n; b->buf[b->len] = '\0'; }
static void sb_adds(SBuf *b, const char *s) { sb_addn(b, s, strlen(s)); }
static void sb_addc(SBuf *b, char c) { sb_addn(b, &c, 1); }
static void sb_printf(SBuf *b, const char *fmt, ...) {
    char tmp[4096]; va_list ap; va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap); va_end(ap);
    sb_adds(b, tmp);
}
static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    SBuf b = {0};
    char chunk[8192]; size_t n;
    while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0) sb_addn(&b, chunk, n);
    fclose(f);
    if (!b.buf) { b.buf = xstrdup(""); }
    return b.buf;
}

/* Cached file contents so body_visitor doesn't re-read from disk per line. */
typedef struct { char *path; char *content; } FileCacheEntry;
static FileCacheEntry *g_file_cache = NULL;
static size_t g_file_cache_len = 0, g_file_cache_cap = 0;

static const char *read_file_cached(const char *path) {
    if (!path || !path[0]) return NULL;
    for (size_t i = 0; i < g_file_cache_len; i++) {
        if (!strcmp(g_file_cache[i].path, path)) return g_file_cache[i].content;
    }
    char *content = read_file(path);
    if (g_file_cache_len >= g_file_cache_cap) {
        g_file_cache_cap = g_file_cache_cap ? g_file_cache_cap * 2 : 32;
        g_file_cache = xrealloc(g_file_cache, g_file_cache_cap * sizeof(FileCacheEntry));
    }
    g_file_cache[g_file_cache_len].path = xstrdup(path);
    g_file_cache[g_file_cache_len].content = content;
    g_file_cache_len++;
    return content;
}

/* Canonical absolute path (realpath, falling back to cwd-join). */
static char *canon_path(const char *path, const char *base_dir) {
    char *rp = realpath(path, NULL);
    if (rp) return rp;
    char joined[PATH_MAX];
    if (path[0] == '/' || !base_dir || !base_dir[0])
        snprintf(joined, sizeof(joined), "%s", path);
    else
        snprintf(joined, sizeof(joined), "%s/%s", base_dir, path);
    /* Collapse ./ and ../ best-effort via realpath of parent. */
    char *copy = xstrdup(joined);
    char *slash = strrchr(copy, '/');
    const char *tail = slash ? slash + 1 : copy;
    char *taildup = xstrdup(tail);
    if (slash) *slash = '\0'; else copy[0] = '\0';
    char *rp2 = realpath(copy[0] ? copy : ".", NULL);
    free(copy);
    char *out;
    if (rp2) {
        out = xmalloc(strlen(rp2) + strlen(taildup) + 2);
        sprintf(out, "%s/%s", rp2, taildup);
        free(rp2);
    } else {
        out = xstrdup(joined);
    }
    free(taildup);
    return out;
}

static int has_suffix(const char *s, const char *suf) {
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && !strcmp(s + a - b, suf);
}
static int is_header_path(const char *p) {
    return has_suffix(p, ".h") || has_suffix(p, ".hh") || has_suffix(p, ".hpp") || has_suffix(p, ".hxx") || has_suffix(p, ".inl");
}

/* ------------------------------------------------------------------ */
/* Index builder (dynamic row arrays)                                  */
/* ------------------------------------------------------------------ */

typedef struct {
    char     **func_usr;   uint32_t func_usr_cap;   /* parallel to funcs: decl USR (owned) */
    FileRow   *files;      uint32_t nfiles,   cap_files;
    StructRow *structs;    uint32_t nstructs, cap_structs;
    FieldRow  *fields;     uint32_t nfields,  cap_fields;
    FuncRow   *funcs;      uint32_t nfuncs,   cap_funcs;
    EdgeRow   *edges;      uint32_t nedges,   cap_edges;
    SourceRow *sources;    uint32_t nsrcs,    cap_srcs;
    ClusterRow *clusters;  uint32_t nclusters;
} Builder;

#define GROW(arr, n, cap) do { \
    if ((n) >= (cap)) { (cap) = (cap) ? (cap) * 2 : 64; \
        (arr) = xrealloc((arr), (cap) * sizeof(*(arr))); } } while (0)

static uint32_t b_add_file(Builder *b, const char *sid, const char *path) {
    for (uint32_t i = 0; i < b->nfiles; i++)
        if (!strcmp(b->files[i].path, path)) { b->files[i].tu_count++; return i; }
    GROW(b->files, b->nfiles, b->cap_files);
    FileRow *r = &b->files[b->nfiles];
    memset(r, 0, sizeof(*r));
    copy_trunc(r->sid, sizeof(r->sid), sid);
    copy_trunc(r->path, sizeof(r->path), path);
    r->is_header = is_header_path(path) ? 1 : 0;
    r->tu_count = 1;
    return b->nfiles++;
}

static int32_t file_index_by_path(Builder *b, const char *path) {
    for (uint32_t i = 0; i < b->nfiles; i++)
        if (!strcmp(b->files[i].path, path)) return (int32_t)i;
    return -1;
}

static uint32_t b_add_struct(Builder *b) {
    GROW(b->structs, b->nstructs, b->cap_structs);
    uint32_t i = b->nstructs++;
    memset(&b->structs[i], 0, sizeof(StructRow));
    b->structs[i].file_idx = INDEX_INVALID_IDX;
    return i;
}
static uint32_t b_add_field(Builder *b) {
    GROW(b->fields, b->nfields, b->cap_fields);
    uint32_t i = b->nfields++;
    memset(&b->fields[i], 0, sizeof(FieldRow));
    return i;
}
static uint32_t b_add_func(Builder *b) {
    GROW(b->funcs, b->nfuncs, b->cap_funcs);
    uint32_t i = b->nfuncs++;
    memset(&b->funcs[i], 0, sizeof(FuncRow));
    b->funcs[i].file_idx = INDEX_INVALID_IDX;
    if (i >= b->func_usr_cap) {
        uint32_t old_cap = b->func_usr_cap;
        b->func_usr_cap = b->func_usr_cap ? b->func_usr_cap * 2 : 64;
        b->func_usr = xrealloc(b->func_usr, b->func_usr_cap * sizeof(char *));
        for (uint32_t k = old_cap; k < b->func_usr_cap; k++)
            b->func_usr[k] = NULL;
    }
    return i;
}
static void b_add_edge_row(Builder *b, EdgeRow *e) {
    GROW(b->edges, b->nedges, b->cap_edges);
    b->edges[b->nedges++] = *e;
}
static void b_add_source_row(Builder *b, SourceRow *s) {
    GROW(b->sources, b->nsrcs, b->cap_srcs);
    b->sources[b->nsrcs++] = *s;
}

/* Find a struct row by (name,file_idx); INDEX_INVALID_IDX if absent. */
static uint32_t find_struct(Builder *b, const char *name, uint32_t file_idx) {
    for (uint32_t i = 0; i < b->nstructs; i++)
        if (b->structs[i].file_idx == file_idx && !strcmp(b->structs[i].name, name))
            return i;
    return INDEX_INVALID_IDX;
}
static int cursor_is_static(CXCursor cur) {
    enum CXLinkageKind lk = clang_getCursorLinkage(cur);
    return lk == CXLinkage_Internal;
}

/* Canonical-cursor equality via USR name (libclang 14 cursor identity
   is unreliable across instances; USR survives). */
static int cursors_same_entity(CXCursor a, CXCursor b) {
    if (clang_equalCursors(a, b)) return 1;
    CXString ua = clang_getCursorUSR(a);
    CXString ub = clang_getCursorUSR(b);
    const char *uas = clang_getCString(ua), *ubs = clang_getCString(ub);
    int eq = uas && ubs && !strcmp(uas, ubs);
    clang_disposeString(ua); clang_disposeString(ub);
    return eq;
}
static CXCursor canon_of(CXCursor c) { return clang_getCanonicalCursor(c); }

/* Find a function row by (name,file_idx,line); prefer definitions. */
static uint32_t find_func_at2(Builder *b, const char *name, uint32_t file_idx, uint32_t line, CXCursor cur) {
    /* Same-entity pass: header decl <-> .c definition (non-static),
       matched by USR string (cursors dangle after TU disposal; USRs
       are stable owned copies). Never merge distinct `main()` entry points
       across different translation units. */
    if (!cursor_is_static(cur) && strcmp(name, "main") != 0) {
        CXString us = clang_getCursorUSR(clang_getCanonicalCursor(cur));
        const char *uss = clang_getCString(us);
        char usbuf[1024];
        copy_trunc(usbuf, sizeof(usbuf), uss ? uss : "");
        clang_disposeString(us);
        if (usbuf[0]) {
            for (uint32_t i = 0; i < b->nfuncs; i++) {
                if (b->funcs[i].is_static) continue;
                if (strcmp(b->funcs[i].name, name)) continue;
                if (b->func_usr && i < b->func_usr_cap && b->func_usr[i] &&
                    !strcmp(b->func_usr[i], usbuf))
                    return i;
            }
        }
    }
    for (uint32_t i = 0; i < b->nfuncs; i++) {
        FuncRow *f = &b->funcs[i];
        if (f->file_idx == file_idx && f->line == line && !strcmp(f->name, name))
            return i;
    }
    /* Fall back to any row with this name in this file. */
    for (uint32_t i = 0; i < b->nfuncs; i++) {
        FuncRow *f = &b->funcs[i];
        if (f->file_idx == file_idx && !strcmp(f->name, name)) return i;
    }
    /* Cross-file merge by canonical cursor: a header declaration and
       its .c definition are the same entity. Builder rows don't store
       cursors, so match by name + same-entity check is done in
       register_function via the decl's USR table (see func_usr table).
       Here: name match with a non-definition row (header first, .c
       definition enriches it). Static functions are file-local: only
       merge when the existing row is in the same file (handled above)
       — a different TU's static with the same name must not merge. */
    for (uint32_t i = 0; i < b->nfuncs; i++) {
        FuncRow *f = &b->funcs[i];
        if (!strcmp(f->name, name) && !f->is_definition && !f->is_static) return i;
    }
    (void)cur;
    return INDEX_INVALID_IDX;
}
static uint32_t find_func_by_name(Builder *b, const char *name) {
    /* Prefer a definition. */
    for (uint32_t i = 0; i < b->nfuncs; i++)
        if (!strcmp(b->funcs[i].name, name) && b->funcs[i].is_definition) return i;
    for (uint32_t i = 0; i < b->nfuncs; i++)
        if (!strcmp(b->funcs[i].name, name)) return i;
    return INDEX_INVALID_IDX;
}

/* ------------------------------------------------------------------ */
/* clang helpers                                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    char *file;      /* spelling path from location */
    unsigned line, col;
} LocInfo;

static void loc_of(CXCursor cur, LocInfo *li) {
    CXSourceLocation loc = clang_getCursorLocation(cur);
    CXFile f; unsigned line, col;
    clang_getSpellingLocation(loc, &f, &line, &col, NULL);
    if (f) {
        CXString fs = clang_getFileName(f);
        li->file = xstrdup(clang_getCString(fs));
        clang_disposeString(fs);
    } else {
        li->file = xstrdup("");
    }
    li->line = line; li->col = col;
}
static void loc_of_loc(CXSourceLocation loc, LocInfo *li) {
    CXFile f; unsigned line, col;
    clang_getSpellingLocation(loc, &f, &line, &col, NULL);
    if (f) {
        CXString fn = clang_getFileName(f);
        li->file = xstrdup(clang_getCString(fn) ? clang_getCString(fn) : "");
        clang_disposeString(fn);
    } else {
        li->file = xstrdup("");
    }
    li->line = line; li->col = col;
}

static int is_system_path(const char *path);
static int is_vendored_path(const char *path);

/* File-table index for a spelling path (creates the row if absent).
   System/vendored files never get rows (they would leak into wells). */
static uint32_t file_idx_for(Builder *b, const char *path) {
    if (!path || !path[0]) return INDEX_INVALID_IDX;
    if (is_system_path(path) || is_vendored_path(path)) return INDEX_INVALID_IDX;
    char *canon = canon_path(path, NULL);
    int32_t idx = file_index_by_path(b, canon);
    if (idx >= 0) { free(canon); return (uint32_t)idx; }
    char sid[600];
    snprintf(sid, sizeof(sid), "file:%s", canon);
    uint32_t r = b_add_file(b, sid, canon);
    free(canon);
    return r;
}

/* Read source text for a cursor's extent (for port rows / signatures). */
static char *cursor_text(CXCursor cur) {
    CXSourceRange r = clang_getCursorExtent(cur);
    CXToken *toks = NULL; unsigned n = 0;
    clang_tokenize(clang_Cursor_getTranslationUnit(cur), r, &toks, &n);
    CXSourceLocation start = clang_getRangeStart(r);
    CXSourceLocation end = clang_getRangeEnd(r);
    CXFile sf; unsigned sl, scol, el, ecol;
    clang_getSpellingLocation(start, &sf, &sl, &scol, NULL);
    clang_getSpellingLocation(end, &sf, &el, &ecol, NULL);
    (void)toks; (void)n;
    if (toks) clang_disposeTokens(clang_Cursor_getTranslationUnit(cur), toks, n);
    /* Single-line extent: slice the file. */
    if (!sf || sl != el) return xstrdup("");
    CXString fname = clang_getFileName(sf);
    const char *fpath = clang_getCString(fname);
    char *content = read_file(fpath);
    if (!content) { clang_disposeString(fname); return xstrdup(""); }
    /* Find line sl. */
    const char *p = content;
    for (unsigned L = 1; L < sl; L++) { p = strchr(p, '\n'); if (!p) { free(content); clang_disposeString(fname); return xstrdup(""); } p++; }
    const char *ls = p;
    if (scol > 0 && scol - 1 < strlen(ls)) ls += scol - 1;
    const char *le = ls;
    if (ecol > 0 && ecol - 1 <= strlen(ls)) le = ls + (ecol - 1);
    else { le = strchr(ls, '\n'); if (!le) le = ls + strlen(ls); }
    char *out = xstrndup(ls, (size_t)(le - ls));
    /* Trim trailing whitespace. */
    size_t L2 = strlen(out);
    while (L2 > 0 && (out[L2-1] == ' ' || out[L2-1] == '\t' || out[L2-1] == '\r')) out[--L2] = '\0';
    free(content);
    clang_disposeString(fname);
    return out;
}

/* ------------------------------------------------------------------ */
/* Per-function body walk                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    Builder *b;
    uint32_t fn_idx;
    int loop_depth;
    int branch_depth;
    /* Pending source rows for this function before grouping. */
    SourceRow *pend; uint32_t npend, cappend;
    /* Text of the current statement (for evidence) — last fetched line. */
    char cur_line_text[1200];
    uint32_t cur_line_no;
} FnCtx;

static void pend_add(FnCtx *ctx, uint32_t kind, uint32_t line, uint32_t col, const char *text) {
    if (ctx->npend >= ctx->cappend) {
        ctx->cappend = ctx->cappend ? ctx->cappend * 2 : 32;
        ctx->pend = xrealloc(ctx->pend, ctx->cappend * sizeof(SourceRow));
    }
    SourceRow *r = &ctx->pend[ctx->npend++];
    memset(r, 0, sizeof(*r));
    r->fn_idx = ctx->fn_idx;
    r->kind = kind; r->line = line; r->col = col;
    r->in_loop = ctx->loop_depth > 0;
    r->in_branch = ctx->branch_depth > 0;
    r->grouped_count = 1;
    copy_trunc(r->text, sizeof(r->text), text && text[0] ? text : "(stmt)");
    snprintf(r->sid, sizeof(r->sid), "src:fn:%u:%u:%u", ctx->fn_idx, line, kind);
}

static void edge_add(FnCtx *ctx, uint32_t kind, uint32_t to_fn, uint32_t struct_idx,
                     uint32_t field_idx, uint32_t line, uint32_t col, const char *target_name) {
    Builder *b = ctx->b;
    /* Dedupe: identical edges (same kind/from/to/struct/field/line) are
       emitted once. The walk revisits shared subexpressions (e.g. the
       callee DeclRefExpr nested inside CallExpr); CALL/INDIRECT pairs
       and repeated reads collapse here. */
    if (kind == EDGE_READ && field_idx != INDEX_INVALID_IDX) {
        for (uint32_t ei = 0; ei < b->nedges; ei++) {
            EdgeRow *e0 = &b->edges[ei];
            if (e0->from_fn == ctx->fn_idx && e0->kind == EDGE_MUTATE &&
                e0->field_idx == field_idx && e0->line == line)
                return; /* compound-assign: MUTATE already recorded */
        }
    }
    for (uint32_t ei = 0; ei < b->nedges; ei++) {
        EdgeRow *e0 = &b->edges[ei];
        if (e0->from_fn == ctx->fn_idx && e0->kind == kind &&
            e0->to_fn == to_fn && e0->struct_idx == struct_idx &&
            e0->field_idx == field_idx && e0->line == line &&
            !strcmp(e0->target_name, target_name ? target_name : ""))
            return;
    }
    EdgeRow e; memset(&e, 0, sizeof(e));
    e.kind = kind; e.from_fn = ctx->fn_idx; e.to_fn = to_fn;
    e.struct_idx = struct_idx; e.field_idx = field_idx;
    e.line = line; e.col = col;
    copy_trunc(e.target_name, sizeof(e.target_name), target_name ? target_name : "");
    const char *from_name = (ctx->fn_idx < b->nfuncs) ? b->funcs[ctx->fn_idx].name : "?";
    const char *to_name = "";
    char to_buf[256] = "";
    if (to_fn != INDEX_INVALID_IDX && to_fn < b->nfuncs) to_name = b->funcs[to_fn].name;
    else if (field_idx != INDEX_INVALID_IDX && field_idx < b->nfields) {
        /* field sid already encodes Struct.field */
        copy_trunc(to_buf, sizeof(to_buf), b->fields[field_idx].sid);
        to_name = to_buf;
    } else if (target_name) to_name = target_name;
    snprintf(e.sid, sizeof(e.sid), "edge:fn:%s->%s:%s:%u",
             from_name, to_name, edge_kind_name(kind), line);
    b_add_edge_row(b, &e);
}

/* Resolve a member-expr cursor to (struct_idx, field_idx). The struct is
   the pointee/declaring type of the member's base expression when it is a
   struct/union; otherwise we search globally by field name. */
static void resolve_member(Builder *b, CXCursor member, uint32_t *struct_idx, uint32_t *field_idx) {
    *struct_idx = INDEX_INVALID_IDX; *field_idx = INDEX_INVALID_IDX;
    CXString mname = clang_getCursorSpelling(member);
    const char *mname_s = clang_getCString(mname);
    if (!mname_s || !mname_s[0]) { clang_disposeString(mname); return; }

    /* Declaring type of the member. */
    CXType mtype = clang_getCursorType(member);
    CXCursor parent = clang_getCursorSemanticParent(member);
    (void)mtype;
    /* Semantic parent of a FieldDecl is the record decl. */
    if (clang_getCursorKind(parent) == CXCursor_StructDecl ||
        clang_getCursorKind(parent) == CXCursor_UnionDecl) {
        uint32_t si = INDEX_INVALID_IDX;
        CXString pname = clang_getCursorSpelling(parent);
        const char *pname_s = clang_getCString(pname);
        CXString tname = {0};
        if (!pname_s || !pname_s[0]) {
            /* Anonymous `typedef struct { ... } Name;` — use type spelling! */
            tname = clang_getTypeSpelling(clang_getCursorType(parent));
            pname_s = clang_getCString(tname);
            if (pname_s) {
                if (strncmp(pname_s, "struct ", 7) == 0) pname_s += 7;
                else if (strncmp(pname_s, "union ", 6) == 0) pname_s += 6;
            }
        }
        /* Find struct row with this name (prefer same file). */
        LocInfo pli; loc_of(parent, &pli);
        uint32_t pfile = file_idx_for(b, pli.file);
        if (pname_s && pname_s[0]) {
            si = find_struct(b, pname_s, pfile);
            if (si == INDEX_INVALID_IDX) {
                for (uint32_t i = 0; i < b->nstructs; i++)
                    if (!strcmp(b->structs[i].name, pname_s)) { si = i; break; }
            }
        }
        free(pli.file);
        if (tname.data) clang_disposeString(tname);
        clang_disposeString(pname);
        if (si != INDEX_INVALID_IDX) {
            *struct_idx = si;
            const StructRow *sr = &b->structs[si];
            for (uint32_t k = 0; k < sr->field_count; k++) {
                uint32_t fi = sr->field_start + k;
                if (fi < b->nfields && !strcmp(b->fields[fi].name, mname_s)) { *field_idx = fi; break; }
            }
        }
    }
    if (*field_idx == INDEX_INVALID_IDX) {
        /* Global search by field name. */
        for (uint32_t i = 0; i < b->nfields; i++)
            if (!strcmp(b->fields[i].name, mname_s)) { *field_idx = i; break; }
    }
    if (*field_idx != INDEX_INVALID_IDX && *struct_idx == INDEX_INVALID_IDX) {
        /* Back-fill struct from whichever struct owns this field. */
        for (uint32_t i = 0; i < b->nstructs; i++) {
            const StructRow *sr = &b->structs[i];
            if (*field_idx >= sr->field_start && *field_idx < sr->field_start + sr->field_count) {
                *struct_idx = i; break;
            }
        }
    }
    clang_disposeString(mname);
}

static int cmp_source_line(const void *a, const void *b) {
    const SourceRow *x = a, *y = b;
    if (x->line != y->line) return x->line < y->line ? -1 : 1;
    if (x->col != y->col) return x->col < y->col ? -1 : 1;
    return (int)x->kind - (int)y->kind;
}

/* Two-pass body walk: first collect write-marked member cursors, then
   emit edges/source rows. Simpler: single recursive walk carrying
   "in_write_lhs" and "stmt_text" context. We implement the walk as a
   libclang visitor with a stack in FnCtx (extended fields below). */

typedef struct {
    FnCtx *ctx;
    int in_write_lhs;
    int loop_depth;
    int branch_depth;
    CXCursor stmt_root;      /* innermost statement ancestor (for text) */
} WalkState;

typedef struct { CXCursor *out; unsigned *n; unsigned cap; } CollectCtx;
static enum CXChildVisitResult collect_cb(CXCursor cur, CXCursor parent, void *data) {
    (void)parent;
    CollectCtx *cc = (CollectCtx *)data;
    if (*cc->n < cc->cap) cc->out[(*cc->n)++] = cur;
    return CXChildVisit_Continue;
}
void mc_collect_children(CXCursor c, CXCursor *out, unsigned *n, unsigned cap) {
    CollectCtx cc = { out, n, cap };
    clang_visitChildren(c, collect_cb, &cc);
}

static enum CXChildVisitResult body_visitor(CXCursor cur, CXCursor parent, void *client_data);

static void emit_member_edge(WalkState *ws, CXCursor member, int is_write, int is_fieldwrite, LocInfo *li) {
    FnCtx *ctx = ws->ctx;
    (void)is_fieldwrite;
    uint32_t sidx, fidx;
    resolve_member(ctx->b, member, &sidx, &fidx);
    CXString mname = clang_getCursorSpelling(member);
    const char *mname_s = clang_getCString(mname);
    uint32_t kind = is_write ? (is_fieldwrite ? EDGE_MUTATE : EDGE_MUTATE) : EDGE_READ;
    edge_add(ctx, kind, INDEX_INVALID_IDX, sidx, fidx, li->line, li->col, mname_s);
    pend_add(ctx, is_write ? (is_fieldwrite ? SRC_FIELDWRITE : SRC_WRITE) : SRC_READ,
             li->line, li->col, ctx->cur_line_text);
    clang_disposeString(mname);
}

static void register_local_struct(Builder *b, CXCursor cur);

static enum CXChildVisitResult body_visitor(CXCursor cur, CXCursor parent, void *client_data) {
    WalkState *ws = (WalkState *)client_data;
    FnCtx *ctx = ws->ctx;
    Builder *b = ctx->b;
    enum CXCursorKind k = clang_getCursorKind(cur);

    /* Register function-local structs/unions BEFORE later statements in the
       same function access their fields (fixes false-unused on local C++ structs
       like Rule, Hunk, FEdgeAcc). */
    if (k == CXCursor_StructDecl || k == CXCursor_UnionDecl) {
        register_local_struct(b, cur);
        return CXChildVisit_Continue;
    }

    /* Loop/branch context from THIS node's kind (not the parent's):
       entering a loop/branch node increments, leaving decrements —
       saved/restored around the child descent at the bottom. */
    int saved_loop = ws->loop_depth, saved_branch = ws->branch_depth, saved_write = ws->in_write_lhs;
    if (k == CXCursor_ForStmt || k == CXCursor_WhileStmt || k == CXCursor_DoStmt ||
        k == CXCursor_CXXForRangeStmt)
        ws->loop_depth++;
    if (k == CXCursor_IfStmt || k == CXCursor_SwitchStmt)
        ws->branch_depth++;
    ctx->loop_depth = ws->loop_depth; ctx->branch_depth = ws->branch_depth;
    LocInfo li; loc_of(cur, &li);
    /* Fetch line text lazily when the line changes (cached per file path). */
    if (li.line && li.line != ctx->cur_line_no) {
        /* Find the spelling file for this line. */
        CXSourceLocation loc = clang_getCursorLocation(cur);
        CXFile f; unsigned ln, cl;
        clang_getSpellingLocation(loc, &f, &ln, &cl, NULL);
        const char *path = "";
        CXString fs;
        if (f) { fs = clang_getFileName(f); path = clang_getCString(fs); }
        const char *content = f ? read_file_cached(path) : NULL;
        ctx->cur_line_text[0] = '\0';
        if (content) {
            const char *p = content;
            for (unsigned L = 1; L < ln && p; L++) { p = strchr(p, '\n'); if (p) p++; }
            if (p) {
                const char *e = strchr(p, '\n');
                size_t len = e ? (size_t)(e - p) : strlen(p);
                if (len >= sizeof(ctx->cur_line_text)) len = sizeof(ctx->cur_line_text) - 1;
                memcpy(ctx->cur_line_text, p, len); ctx->cur_line_text[len] = '\0';
                /* Trim trailing ws + leading ws. */
                size_t t = strlen(ctx->cur_line_text);
                while (t > 0 && (ctx->cur_line_text[t-1] == ' ' || ctx->cur_line_text[t-1] == '\t' || ctx->cur_line_text[t-1] == '\r'))
                    ctx->cur_line_text[--t] = '\0';
                char *s = ctx->cur_line_text;
                while (*s == ' ' || *s == '\t') s++;
                if (s != ctx->cur_line_text) memmove(ctx->cur_line_text, s, strlen(s) + 1);
            }
        }
        if (f) clang_disposeString(fs);
        ctx->cur_line_no = li.line;
    }

    switch (k) {
    case CXCursor_CallExpr: {
        /* clang_getCursorReferenced(CallExpr) is unreliable in libclang 14
           (often InvalidFile). The callee is child 0 (DeclRefExpr /
           MemberRefExpr / ParenExpr). Resolve through it. */
        CXCursor kids[8]; unsigned nk = 0;
        mc_collect_children(cur, kids, &nk, 8);
        const char *cname_s = NULL;
        char cname_buf[256] = "";
        uint32_t to_fn = INDEX_INVALID_IDX;
        if (nk > 0) {
            CXCursor callee = kids[0];
            /* Unwrap ParenExpr/UnexposedExpr layers. */
            for (int uw = 0; uw < 4; uw++) {
                enum CXCursorKind ck = clang_getCursorKind(callee);
                if (ck != CXCursor_ParenExpr && ck != CXCursor_UnexposedExpr) break;
                CXCursor inner[4]; unsigned nin = 0;
                mc_collect_children(callee, inner, &nin, 4);
                if (nin == 0) break;
                callee = inner[0];
            }
            CXCursor ref = clang_getCursorReferenced(callee);
            if (clang_getCursorKind(ref) == CXCursor_InvalidFile)
                ref = callee;
            CXString cn = clang_getCursorSpelling(ref);
            const char *cns = clang_getCString(cn);
            if (cns && cns[0]) { copy_trunc(cname_buf, sizeof(cname_buf), cns); cname_s = cname_buf; }
            clang_disposeString(cn);
            if (!cname_s) {
                CXString cs = clang_getCursorSpelling(callee);
                const char *css = clang_getCString(cs);
                if (css && css[0]) { copy_trunc(cname_buf, sizeof(cname_buf), css); cname_s = cname_buf; }
                clang_disposeString(cs);
            }
        }
        if (cname_s && cname_s[0]) {
            if (!strcmp(cname_s, "__assert_fail")) cname_s = "assert";
            to_fn = find_func_by_name(b, cname_s);
            /* Member function-pointer call: `panel->draw(...)` resolves
               to the field, not a named fn — emit CALLBACK (kind 6) to
               the field so the viewer shows the dashed callback edge. */
            if (nk > 0 && clang_getCursorKind(kids[0]) == CXCursor_MemberRefExpr) {
                CXCursor mref = clang_getCursorReferenced(kids[0]);
                if (clang_getCursorKind(mref) == CXCursor_FieldDecl) {
                    uint32_t ms, mf;
                    resolve_member(b, mref, &ms, &mf);
                    edge_add(ctx, EDGE_CALLBACK, INDEX_INVALID_IDX, ms, mf,
                             li.line, li.col, cname_s);
                    pend_add(ctx, SRC_CALL, li.line, li.col, ctx->cur_line_text);
                    break;
                }
            }
            /* Indirect call through a function-pointer field/var: blank
               name with a member base → INDIRECT is handled by descent
               (the callee expr's DeclRef/MemberRef cases). Direct named
               calls are CALL. */
            edge_add(ctx, EDGE_CALL, to_fn, INDEX_INVALID_IDX, INDEX_INVALID_IDX,
                     li.line, li.col, cname_s);
            pend_add(ctx, !strcmp(cname_s, "assert") ? SRC_ASSERT : SRC_CALL,
                     li.line, li.col, ctx->cur_line_text);
        }
        break;
    }
    case CXCursor_MemberRefExpr: {
        CXCursor member = clang_getCursorReferenced(cur);
        if (clang_getCursorKind(member) == CXCursor_FieldDecl) {
            emit_member_edge(ws, member, ws->in_write_lhs, 0, &li);
        }
        break;
    }
    case CXCursor_BinaryOperator: {
        /* Assignment ops: =, +=, -=, *=, /=, %=, <<=, >>=, &=, |=, ^=.
           Collect children; child 0 is the LHS. Visit LHS with write
           mode, remaining children (RHS) in read mode. */
        int is_assign = 0;
        {
            CXSourceRange rng = clang_getCursorExtent(cur);
            CXToken *toks = NULL; unsigned nt = 0;
            clang_tokenize(clang_Cursor_getTranslationUnit(cur), rng, &toks, &nt);
            for (unsigned ti = 0; ti < nt; ti++) {
                CXString ts = clang_getTokenSpelling(clang_Cursor_getTranslationUnit(cur), toks[ti]);
                const char *tt = clang_getCString(ts);
                if (tt && (!strcmp(tt, "=") || !strcmp(tt, "+=") || !strcmp(tt, "-=") ||
                           !strcmp(tt, "*=") || !strcmp(tt, "/=") || !strcmp(tt, "%=") ||
                           !strcmp(tt, "<<=") || !strcmp(tt, ">>=") || !strcmp(tt, "&=") ||
                           !strcmp(tt, "|=") || !strcmp(tt, "^="))) is_assign = 1;
                clang_disposeString(ts);
                if (is_assign) break;
            }
            if (toks) clang_disposeTokens(clang_Cursor_getTranslationUnit(cur), toks, nt);
        }
        if (is_assign) {
            CXCursor kids[16]; unsigned nkids = 0;
            mc_collect_children(cur, kids, &nkids, 16);
            for (unsigned ci = 0; ci < nkids; ci++) {
                WalkState sub = *ws;
                sub.in_write_lhs = (ci == 0) ? 1 : 0;
                body_visitor(kids[ci], cur, &sub);
            }
            free(li.file);
            ws->loop_depth = saved_loop; ws->branch_depth = saved_branch; ws->in_write_lhs = saved_write;
            return CXChildVisit_Continue; /* children already walked */
        }
        break;
    }
    case CXCursor_UnaryOperator: {
        /* ++ / -- (pre/post): operand is written. Child 0 = operand. */
        CXSourceRange rng = clang_getCursorExtent(cur);
        CXToken *toks = NULL; unsigned nt = 0;
        clang_tokenize(clang_Cursor_getTranslationUnit(cur), rng, &toks, &nt);
        int is_incdec = 0;
        for (unsigned ti = 0; ti < nt; ti++) {
            CXString ts = clang_getTokenSpelling(clang_Cursor_getTranslationUnit(cur), toks[ti]);
            const char *tt = clang_getCString(ts);
            if (tt && (!strcmp(tt, "++") || !strcmp(tt, "--"))) is_incdec = 1;
            clang_disposeString(ts);
            if (is_incdec) break;
        }
        if (toks) clang_disposeTokens(clang_Cursor_getTranslationUnit(cur), toks, nt);
        if (is_incdec) {
            CXCursor kids[16]; unsigned nkids = 0;
            extern void mc_collect_children(CXCursor c, CXCursor *out, unsigned *n, unsigned cap);
            mc_collect_children(cur, kids, &nkids, 16);
            for (unsigned ci = 0; ci < nkids; ci++) {
                WalkState sub = *ws;
                sub.in_write_lhs = 1;
                body_visitor(kids[ci], cur, &sub);
            }
            free(li.file);
            ws->loop_depth = saved_loop; ws->branch_depth = saved_branch; ws->in_write_lhs = saved_write;
            return CXChildVisit_Continue; /* operand already walked */
        }
        break;
    }
    case CXCursor_ReturnStmt:
        pend_add(ctx, SRC_RETURN, li.line, li.col, ctx->cur_line_text);
        break;
    case CXCursor_IfStmt:
    case CXCursor_SwitchStmt:
    case CXCursor_ConditionalOperator:
        if (strncmp(ctx->cur_line_text, "assert(", 7) != 0)
            pend_add(ctx, SRC_BRANCH, li.line, li.col, ctx->cur_line_text);
        break;
    case CXCursor_ForStmt:
    case CXCursor_WhileStmt:
    case CXCursor_DoStmt:
        pend_add(ctx, SRC_LOOP, li.line, li.col, ctx->cur_line_text);
        break;
    case CXCursor_UnaryExpr: {
        /* &fn taken as value → indirect edge. clang's UnaryExpr covers
           unary ops incl. address-of; referenced decl is the operand's
           DeclRefExpr target. Also accept the operand child directly. */
        CXCursor ref = clang_getCursorReferenced(cur);
        if (clang_getCursorKind(ref) != CXCursor_FunctionDecl) {
            /* Fall back to first child (usually DeclRefExpr to the fn). */
            CXCursor child[64]; unsigned nch = 0;
            /* collect via visitor would need a helper; use extent text
               scan instead: if the line text contains '&' + callee name
               we still emit via the DeclRefExpr case below. */
            (void)child; (void)nch;
            break;
        }
        if (clang_getCursorKind(ref) == CXCursor_FunctionDecl) {
            CXString fn2 = clang_getCursorSpelling(ref);
            const char *fn2_s = clang_getCString(fn2);
            if (fn2_s && fn2_s[0]) {
                uint32_t to_fn = find_func_by_name(b, fn2_s);
                edge_add(ctx, EDGE_INDIRECT, to_fn, INDEX_INVALID_IDX, INDEX_INVALID_IDX,
                         li.line, li.col, fn2_s);
            }
            clang_disposeString(fn2);
        }
        break;
    }
    case CXCursor_DeclRefExpr: {
        /* Bare function name used as a value (not a call): the parent
           CallExpr case handles calls; here parent != CallExpr means
           the function pointer is being taken/stored/passed. But the
           callee DeclRefExpr's parent IS the CallExpr only at depth 1;
           ParenExpr/UnexposedExpr wrappers hide it. Suppress the
           indirect edge when the next source character after the name
           is '(' (i.e. it is being called). */
        CXCursor ref = clang_getCursorReferenced(cur);
        int looks_like_call = 0;
        {
            CXString rn0 = clang_getCursorSpelling(ref);
            const char *rns0 = clang_getCString(rn0);
            if (rns0 && rns0[0] && li.col > 0) {
                /* ctx->cur_line_text is the trimmed line; col is 1-based
                   in the original line. Approximate: search for the name
                   in the line text and inspect the following char. */
                const char *hit = strstr(ctx->cur_line_text, rns0);
                if (hit) {
                    const char *after = hit + strlen(rns0);
                    while (*after == ' ' || *after == '\t') after++;
                    if (*after == '(') looks_like_call = 1;
                }
            }
            clang_disposeString(rn0);
        }
        if (!looks_like_call &&
            clang_getCursorKind(ref) == CXCursor_FunctionDecl &&
            clang_getCursorKind(parent) != CXCursor_CallExpr) {
            CXString fn2 = clang_getCursorSpelling(ref);
            const char *fn2_s = clang_getCString(fn2);
            if (fn2_s && (!strcmp(fn2_s, "__assert_fail") || !strcmp(fn2_s, "assert"))) {
                clang_disposeString(fn2);
                break;
            }
            if (fn2_s && fn2_s[0]) {
                uint32_t to_fn = find_func_by_name(b, fn2_s);
                edge_add(ctx, EDGE_INDIRECT, to_fn, INDEX_INVALID_IDX, INDEX_INVALID_IDX,
                         li.line, li.col, fn2_s);
            }
            clang_disposeString(fn2);
        }
        break;
    }
    default:
        break;
    }

    /* Consume write mode after the first member under an assignment LHS
       path: if we just emitted a member edge in write mode, clear it so
       RHS siblings read normally. Implemented by checking after visit:
       when in_write_lhs and this node is a MemberRefExpr, reset. */
    int was_member_write = (k == CXCursor_MemberRefExpr && ws->in_write_lhs);

    /* We descended into children exactly once above; tell libclang not
       to descend again (Continue = next sibling, no child descent). */
    (void)clang_visitChildren(cur, body_visitor, ws);
    enum CXChildVisitResult r = CXChildVisit_Continue;

    if (was_member_write) ws->in_write_lhs = 0;
    /* Restore context counters changed by children entry adjustments. */
    ctx->loop_depth = saved_loop; ctx->branch_depth = saved_branch;
    ws->loop_depth = saved_loop; ws->branch_depth = saved_branch; ws->in_write_lhs = saved_write;
    free(li.file);
    return r;
}

/* ------------------------------------------------------------------ */
/* AST walk (declarations)                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    Builder *b;
    CXFile main_file;
    CXCursor tu_cursor;
    const char *src_root;      /* prefix stripped from paths (may be "") */
    int verbose;
} AstCtx;

/* Relative-or-absolute display path for a canonical file path. */
static void make_rel(const char *src_root, const char *canon, char *out, size_t cap) {
    if (src_root && src_root[0]) {
        size_t n = strlen(src_root);
        if (!strncmp(canon, src_root, n) && canon[n] == '/') {
            copy_trunc(out, cap, canon + n + 1);
            return;
        }
    }
    copy_trunc(out, cap, canon);
}

/* Is `path` a system/compiler header we should exclude from the index? */
static int is_system_path(const char *path) {
    if (!path || !path[0]) return 1;
    if (!strncmp(path, "/usr/include/", 13)) return 1;
    if (!strncmp(path, "/usr/lib/llvm", 13)) return 1;
    if (!strncmp(path, "/usr/lib/clang/", 15)) return 1;
    if (strstr(path, "/clang/14.") != NULL) return 1;
    if (strstr(path, "/11.4.0/include/") != NULL) return 1;
    /* Compiler-versioned glibc: /usr/lib/gcc/x86_64-linux-gnu/11/include/... */
    if (!strncmp(path, "/usr/lib/gcc/", 13)) return 1;
    if (strstr(path, "/x86_64-linux-gnu/bits/") != NULL) return 1;
    return 0;
}

/* Vendored third-party code is not the codebase being indexed — unless
   the user explicitly targeted a directory inside third_party/ as src_root. */
static char g_src_root[PATH_MAX] = {0};
static int is_vendored_path(const char *path) {
    if (!path || !path[0]) return 0;
    const char *check = path;
    if (g_src_root[0]) {
        size_t rl = strlen(g_src_root);
        if (!strncmp(path, g_src_root, rl) && (path[rl] == '/' || path[rl] == '\0')) {
            check = (path[rl] == '/') ? (path + rl + 1) : "";
        }
    }
    return strstr(check, "/third_party/") != NULL || strncmp(check, "third_party/", 12) == 0;
}

/* Find `typedef struct {...} Name` spelling for an anonymous record. */
typedef struct { CXCursor target; char name[128]; int found; } TypedefSearch;
static enum CXChildVisitResult typedef_search_cb(CXCursor cur, CXCursor parent, void *data) {
    (void)parent;
    TypedefSearch *ts = (TypedefSearch *)data;
    if (ts->found) return CXChildVisit_Break;
    if (clang_getCursorKind(cur) != CXCursor_TypedefDecl) return CXChildVisit_Recurse;
    CXType tt = clang_getCursorType(cur);
    /* Canonical declaration: typedef's underlying type declaration.
       Match by USR (clang_equalCursors is unreliable across distinct
       TU cursor instances in libclang 14); location fallback below. */
    CXCursor decl = clang_getTypeDeclaration(tt);
    CXCursor want = ts->target;
    int eq = 0;
    {
        /* USR for the record decl is c:@SA@Packet while the typedef's
           underlying-type declaration USR is c:@T@Packet — compare the
           trailing symbol names (Packet == Packet), not the prefix. */
        CXString ua = clang_getCursorUSR(decl);
        CXString ub = clang_getCursorUSR(want);
        const char *uas = clang_getCString(ua), *ubs = clang_getCString(ub);
        if (uas && ubs) {
            const char *na = strrchr(uas, '@'); na = na ? na + 1 : uas;
            const char *nb = strrchr(ubs, '@'); nb = nb ? nb + 1 : ubs;
            eq = !strcmp(na, nb);
        }
        clang_disposeString(ua); clang_disposeString(ub);
    }
    if (!eq)
        eq = clang_equalCursors(clang_getCanonicalCursor(decl),
                                clang_getCanonicalCursor(want));
    if (!eq) {
        CXSourceLocation a = clang_getCursorLocation(decl);
        CXSourceLocation b2 = clang_getCursorLocation(want);
        CXFile fa, fb2; unsigned la, ca, lb, cb2;
        clang_getSpellingLocation(a, &fa, &la, &ca, NULL);
        clang_getSpellingLocation(b2, &fb2, &lb, &cb2, NULL);
        if (la == lb && ca == cb2) {
            const char *pas = "", *pbs = "";
            CXString pa, pb;
            memset(&pa, 0, sizeof(pa)); memset(&pb, 0, sizeof(pb));
            if (fa) { pa = clang_getFileName(fa); pas = clang_getCString(pa); }
            if (fb2) { pb = clang_getFileName(fb2); pbs = clang_getCString(pb); }
            eq = !strcmp(pas ? pas : "", pbs ? pbs : "");
            if (fa) clang_disposeString(pa);
            if (fb2) clang_disposeString(pb);
        }
    }
    if (eq) {
        CXString tn = clang_getCursorSpelling(cur);
        const char *tns = clang_getCString(tn);
        if (tns && tns[0]) copy_trunc(ts->name, sizeof(ts->name), tns);
        clang_disposeString(tn);
        ts->found = 1;
        return CXChildVisit_Break;
    }
    return CXChildVisit_Recurse;
}
static void find_typedef_name_for_record(AstCtx *ac, CXCursor record, char *out, size_t cap) {
    out[0] = '\0';
    TypedefSearch ts; memset(&ts, 0, sizeof(ts));
    ts.target = record;
    if (clang_getCursorKind(ac->tu_cursor) == CXCursor_InvalidFile) return;
    clang_visitChildren(ac->tu_cursor, typedef_search_cb, &ts);
    if (ts.found) copy_trunc(out, cap, ts.name);
}

/* Register a struct decl (definition or forward decl) if new. Returns idx. */
static uint32_t register_struct(AstCtx *ac, CXCursor cur) {
    Builder *b = ac->b;
    CXString name_s = clang_getCursorSpelling(cur);
    const char *name = clang_getCString(name_s);
    char namebuf[128];
    copy_trunc(namebuf, sizeof(namebuf), name && name[0] ? name : "(anon)");
    clang_disposeString(name_s);
    if (!strcmp(namebuf, "(anon)")) {
        /* `typedef struct { ... } Foo;` — the record itself is anonymous;
           recover Foo by scanning the TU for a TypedefDecl whose
           underlying type's declaration is this record. */
        char found[128];
        find_typedef_name_for_record(ac, cur, found, sizeof(found));
        if (found[0]) copy_trunc(namebuf, sizeof(namebuf), found);
    }

    LocInfo li; loc_of(cur, &li);
    if (is_system_path(li.file) || is_vendored_path(li.file)) { free(li.file); return INDEX_INVALID_IDX; }
    uint32_t fidx = file_idx_for(b, li.file);

    /* Anonymous structs: still register with a synthetic name keyed by
       location so field ownership has somewhere to go. */
    char keyname[160];
    if (!strcmp(namebuf, "(anon)"))
        snprintf(keyname, sizeof(keyname), "anon_%s_%u_%u", li.file, li.line, li.col);
    else
        copy_trunc(keyname, sizeof(keyname), namebuf);

    uint32_t si = find_struct(b, keyname, fidx);
    if (si == INDEX_INVALID_IDX) {
        si = b_add_struct(b);
        StructRow *sr = &b->structs[si];
        copy_trunc(sr->name, sizeof(sr->name), strcmp(namebuf, "(anon)") ? namebuf : keyname);
        char rel[PATH_MAX];
        char *canon = canon_path(li.file, NULL);
        make_rel(ac->src_root, canon, rel, sizeof(rel));
        free(canon);
        snprintf(sr->sid, sizeof(sr->sid), "struct:%s", sr->name);
        snprintf(sr->file_sid, sizeof(sr->file_sid), "file:%s", rel);
        sr->file_idx = fidx;
        sr->line = li.line; sr->col = li.col;
        sr->is_public = is_header_path(li.file) ? 1 : 0;
        (void)0;
        /* Size/align from CXType (negative values are CXTypeLayoutError_* codes). */
        CXType t = clang_getCursorType(cur);
        long long sz_ll = clang_Type_getSizeOf(t);
        long long al_ll = clang_Type_getAlignOf(t);
        if (sz_ll < 0) { sr->size_bytes = 0; sr->is_opaque = 1; }
        else sr->size_bytes = (uint32_t)sz_ll;
        sr->align_bytes = (al_ll < 0) ? 0 : (uint32_t)al_ll;
        sr->field_start = b->nfields;
        sr->field_count = 0;
    }
    free(li.file);

    return si;
}

/* Field registration visitor data. */
typedef struct { AstCtx *ac; uint32_t struct_idx; CXType outer_type; } FieldCtx;
static enum CXChildVisitResult field_visitor(CXCursor cur, CXCursor parent, void *data) {
    (void)parent;
    FieldCtx *fc = (FieldCtx *)data;
    AstCtx *ac = fc->ac; Builder *b = ac->b;
    enum CXCursorKind ck = clang_getCursorKind(cur);
    if (ck == CXCursor_StructDecl || ck == CXCursor_UnionDecl) {
        /* Only flatten true anonymous struct/union members (C11/C++ anonymous records
           with no field name). Named nested type declarations (e.g. `struct Inner { ... };`)
           and unnamed records used as the type of a named field (e.g. `union { ... } u;`)
           must NOT be flattened into the outer struct's field list. */
        if (clang_Cursor_isAnonymousRecordDecl(cur)) {
            return CXChildVisit_Recurse;
        }
        return CXChildVisit_Continue;
    }
    if (ck != CXCursor_FieldDecl)
        return CXChildVisit_Continue;

    /* FieldDecl */
    {
        CXString fname = clang_getCursorSpelling(cur);
        const char *fname_s = clang_getCString(fname);
        char fb[128]; copy_trunc(fb, sizeof(fb), fname_s ? fname_s : "");
        clang_disposeString(fname);
        if (!fb[0]) return CXChildVisit_Continue;
        StructRow *sr = &b->structs[fc->struct_idx];
        /* Skip duplicates (same name already in this struct). */
        for (uint32_t k = 0; k < sr->field_count; k++) {
            uint32_t fi = sr->field_start + k;
            if (fi < b->nfields && !strcmp(b->fields[fi].name, fb))
                return CXChildVisit_Continue;
        }
        uint32_t fi = b_add_field(b);
        FieldRow *fr = &b->fields[fi];
        /* Re-fetch sr (arrays may have realloc'd). */
        sr = &b->structs[fc->struct_idx];
        copy_trunc(fr->name, sizeof(fr->name), fb);
        snprintf(fr->sid, sizeof(fr->sid), "field:%s.%s", sr->name, fb);
        CXType ft = clang_getCursorType(cur);
        CXString fts = clang_getTypeSpelling(ft);
        copy_trunc(fr->type_spelling, sizeof(fr->type_spelling), clang_getCString(fts));
        clang_disposeString(fts);
        long long fsize = clang_Type_getSizeOf(ft);
        fr->size_bytes = (fsize < 0) ? 0 : (uint32_t)fsize;
        /* Use outer_type offset first so fields flattened from anonymous structs/unions
           get their true offset relative to the outer struct (not 0). Guard negative
           CXTypeLayoutError_* codes so they never wrap to uint32_t (536870911). */
        long long bit_off = clang_Type_getOffsetOf(fc->outer_type, fb);
        if (bit_off < 0) bit_off = clang_Cursor_getOffsetOfField(cur);
        fr->offset = (bit_off < 0) ? INDEX_INVALID_IDX : (uint32_t)(bit_off / 8);
        if (clang_Cursor_isBitField(cur)) {
            int bw = clang_getFieldDeclBitWidth(cur);
            fr->is_bitfield = 1;
            fr->bitfield_width = (bw > 0) ? (uint32_t)bw : 0;
        } else {
            fr->is_bitfield = 0;
            fr->bitfield_width = 0;
        }
        sr->field_count++;
    }
    return CXChildVisit_Continue;
}

/* Declaration visitor: registers structs/functions, walks definitions. */
static enum CXChildVisitResult decl_visitor(CXCursor cur, CXCursor parent, void *data);


/* ParamDecl visitor: appends SRC_PARAM rows for function params. */
static enum CXChildVisitResult param_visitor(CXCursor cur, CXCursor parent, void *data) {
    (void)parent;
    if (clang_getCursorKind(cur) != CXCursor_ParmDecl) return CXChildVisit_Recurse;
    FnCtx *ctx = (FnCtx *)data;
    LocInfo li; loc_of(cur, &li);
    CXString nm = clang_getCursorSpelling(cur);
    const char *nms = clang_getCString(nm);
    char text[512];
    /* ctx->cur_line_text may be stale; use param name text. */
    snprintf(text, sizeof(text), "param %s", nms ? nms : "?");
    pend_add(ctx, SRC_PARAM, li.line, li.col, text);
    clang_disposeString(nm);
    free(li.file);
    return CXChildVisit_Recurse;
}

static void register_function(AstCtx *ac, CXCursor cur, int in_main_file) {
    Builder *b = ac->b;
    CXString name_s = clang_getCursorSpelling(cur);
    const char *name = clang_getCString(name_s);
    if (!name || !name[0]) { clang_disposeString(name_s); return; }
    char namebuf[256]; copy_trunc(namebuf, sizeof(namebuf), name);
    clang_disposeString(name_s);

    LocInfo li; loc_of(cur, &li);
    uint32_t fidx = file_idx_for(b, li.file);
    int is_def = clang_isCursorDefinition(cur) != 0;
    int is_static = cursor_is_static(cur);
    int is_public = 0;
    {
        int hdr = is_header_path(li.file);
        (void)hdr;
        /* Public = non-static function declared/defined in a header or
           extern (non-static) in a .c. Non-static counts as public API. */
        is_public = !is_static;
    }
    uint32_t existing = find_func_at2(b, namebuf, fidx, li.line, cur);

    if (existing == INDEX_INVALID_IDX) {
        uint32_t fi = b_add_func(b);
        if (b->func_usr && fi < b->func_usr_cap && !b->func_usr[fi]) {
            CXString us2 = clang_getCursorUSR(clang_getCanonicalCursor(cur));
            const char *uss2 = clang_getCString(us2);
            b->func_usr[fi] = xstrdup(uss2 ? uss2 : "");
            clang_disposeString(us2);
        }
        FuncRow *fr = &b->funcs[fi];
        copy_trunc(fr->name, sizeof(fr->name), namebuf);
        snprintf(fr->sid, sizeof(fr->sid), "fn:%s", namebuf);
        char rel[PATH_MAX];
        char *canon = canon_path(li.file, NULL);
        make_rel(ac->src_root, canon, rel, sizeof(rel));
        free(canon);
        snprintf(fr->file_sid, sizeof(fr->file_sid), "file:%s", rel);
        fr->file_idx = fidx;
        fr->line = li.line; fr->col = li.col;
        fr->is_public = is_public ? 1 : 0;
        fr->is_static = is_static ? 1 : 0;
        fr->is_definition = is_def ? 1 : 0;
        /* Signature text (single line slice, or type spelling fallback). */
        char *sig = cursor_text(cur);
        if (sig[0]) copy_trunc(fr->signature, sizeof(fr->signature), sig);
        else {
            CXType ft = clang_getCursorType(cur);
            CXString fts = clang_getTypeSpelling(ft);
            copy_trunc(fr->signature, sizeof(fr->signature), clang_getCString(fts));
            clang_disposeString(fts);
        }
        free(sig);
        CXType ft = clang_getCursorType(cur);
        CXType ret = clang_getResultType(ft);
        CXString rts = clang_getTypeSpelling(ret);
        copy_trunc(fr->return_spelling, sizeof(fr->return_spelling), clang_getCString(rts));
        clang_disposeString(rts);
        if (is_def) {
            CXSourceRange r = clang_getCursorExtent(cur);
            CXSourceLocation endloc = clang_getRangeEnd(r);
            LocInfo eli; loc_of_loc(endloc, &eli);
            fr->end_line = eli.line;
            free(eli.file);
        }
        existing = fi;
    } else {
        FuncRow *fr = &b->funcs[existing];
        if (b->func_usr && existing < b->func_usr_cap && !b->func_usr[existing]) {
            CXString us3 = clang_getCursorUSR(clang_getCanonicalCursor(cur));
            const char *uss3 = clang_getCString(us3);
            b->func_usr[existing] = xstrdup(uss3 ? uss3 : "");
            clang_disposeString(us3);
        }
        if (is_def) {
            fr->is_definition = 1;
            /* Point the row at the definition site (file/line move to .c;
               file_sid updated; header signature kept if present). */
            fr->file_idx = fidx;
            fr->line = li.line; fr->col = li.col;
            char rel[PATH_MAX];
            char *canon = canon_path(li.file, NULL);
            make_rel(ac->src_root, canon, rel, sizeof(rel));
            free(canon);
            snprintf(fr->file_sid, sizeof(fr->file_sid), "file:%s", rel);
            CXSourceRange r2 = clang_getCursorExtent(cur);
            CXSourceLocation endloc2 = clang_getRangeEnd(r2);
            LocInfo eli2; loc_of_loc(endloc2, &eli2);
            fr->end_line = eli2.line;
            free(eli2.file);
            /* Signature: keep the header spelling when it has param names;
               otherwise take the definition's. */
            if (!fr->signature[0] || strstr(fr->signature, "*") == NULL) {
                char *sig = cursor_text(cur);
                if (sig[0]) copy_trunc(fr->signature, sizeof(fr->signature), sig);
                free(sig);
            }
        }
        if (!fr->signature[0]) {
            char *sig = cursor_text(cur);
            if (sig[0]) copy_trunc(fr->signature, sizeof(fr->signature), sig);
            free(sig);
        }
    }

    if (is_def && in_main_file) {
        /* Body walk for edges + port rows. */
        FnCtx ctx; memset(&ctx, 0, sizeof(ctx));
        ctx.b = b; ctx.fn_idx = existing;
        /* Param port rows first (sorting by line later orders them). */
        clang_visitChildren(cur, param_visitor, &ctx);
        WalkState ws; memset(&ws, 0, sizeof(ws));
        ws.ctx = &ctx;
        clang_visitChildren(cur, body_visitor, &ws);

        /* Param port rows from ParmDecl children. */
        /* (ParmDecls are direct children; add them first logically —
           grouping sorts by line so order here doesn't matter.) */
        /* Sort pending by line, group consecutive same-target writes. */
        if (ctx.npend > 1)
            qsort(ctx.pend, ctx.npend, sizeof(SourceRow), cmp_source_line);
        /* Grouping: collapse consecutive rows with identical text+kind
           target by counting (only same line+kind+text). */
        uint32_t write_start = b->nfuncs ? existing : existing;
        (void)write_start;
        FuncRow *fr = &b->funcs[existing];
        fr->src_start = b->nsrcs;
        uint32_t out_count = 0;
        for (uint32_t i = 0; i < ctx.npend; i++) {
            SourceRow *r = &ctx.pend[i];
            if (i > 0) {
                SourceRow *prev = &ctx.pend[i-1];
                if (prev->kind == SRC_WRITE || prev->kind == SRC_FIELDWRITE) {
                    if (r->kind == prev->kind && !strcmp(r->text, prev->text)) {
                        /* Merge into the already-emitted row. */
                        b->sources[b->nsrcs - 1].grouped_count++;
                        continue;
                    }
                }
            }
            r->fn_idx = existing;
            b_add_source_row(b, r);
            out_count++;
        }
        fr = &b->funcs[existing];
        fr->src_count = out_count;
        free(ctx.pend);
    }
    free(li.file);
}

static void register_local_struct(Builder *b, CXCursor cur) {
    LocInfo sli; loc_of(cur, &sli);
    int sys = is_system_path(sli.file) || is_vendored_path(sli.file);
    free(sli.file);
    if (sys) return;
    AstCtx lac;
    memset(&lac, 0, sizeof(lac));
    lac.b = b;
    lac.src_root = g_src_root;
    uint32_t si = register_struct(&lac, cur);
    if (si != INDEX_INVALID_IDX && b->structs[si].field_count == 0) {
        b->structs[si].field_start = b->nfields;
        FieldCtx fc = { &lac, si, clang_getCursorType(cur) };
        clang_visitChildren(cur, field_visitor, &fc);
    }
}

static enum CXChildVisitResult decl_visitor(CXCursor cur, CXCursor parent, void *data) {
    (void)parent;
    AstCtx *ac = (AstCtx *)data;
    Builder *b = ac->b;
    enum CXCursorKind k = clang_getCursorKind(cur);

    /* Fast O(1) skip for system/vendored headers (prevents walking STL / ImGui / SDL ASTs!) */
    {
        LocInfo dli; loc_of(cur, &dli);
        int sys = is_system_path(dli.file) || is_vendored_path(dli.file);
        free(dli.file);
        if (sys) return CXChildVisit_Continue;
    }

    /* Only descend into the TU and namespace-ish containers; struct and
       function bodies are handled by dedicated passes. */
    switch (k) {
    case CXCursor_StructDecl:
    case CXCursor_UnionDecl: {
        uint32_t si = register_struct(ac, cur);
        if (si == INDEX_INVALID_IDX) return CXChildVisit_Continue;
        /* Register fields once (prevents exponential duplication across TUs). */
        if (b->structs[si].field_count == 0) {
            b->structs[si].field_start = b->nfields;
            FieldCtx fc = { ac, si, clang_getCursorType(cur) };
            clang_visitChildren(cur, field_visitor, &fc);
        }
        return CXChildVisit_Recurse;
    }
    case CXCursor_TypedefDecl: {
        /* `typedef struct {...} Foo` / `typedef struct Tag Foo`: ensure the
           underlying record is registered even when the TU visitor already
           saw the record (they share USR; register_struct dedupes). */
        CXType tt = clang_getCursorType(cur);
        CXCursor underlying = clang_getTypeDeclaration(tt);
        enum CXCursorKind uk = clang_getCursorKind(underlying);
        if (uk == CXCursor_StructDecl || uk == CXCursor_UnionDecl) {
            LocInfo tli; loc_of(underlying, &tli);
            int sys = is_system_path(tli.file) || is_vendored_path(tli.file);
            free(tli.file);
            if (!sys) {
                uint32_t si = register_struct(ac, underlying);
                if (si != INDEX_INVALID_IDX && b->structs[si].field_count == 0) {
                    b->structs[si].field_start = b->nfields;
                    FieldCtx fc = { ac, si, clang_getCursorType(underlying) };
                    clang_visitChildren(underlying, field_visitor, &fc);
                }
            }
        }
        return CXChildVisit_Continue;
    }
    case CXCursor_FunctionDecl: {
        int mainf = 0;
        {
            CXFile mf; unsigned l, c;
            clang_getSpellingLocation(clang_getCursorLocation(cur), &mf, &l, &c, NULL);
            mainf = (mf && mf == ac->main_file);
        }
        register_function(ac, cur, mainf);
        return CXChildVisit_Continue; /* body & local structs handled inside */
    }
    case CXCursor_CXXMethod:
    case CXCursor_Constructor:
    case CXCursor_Destructor:
    case CXCursor_FunctionTemplate:
        return CXChildVisit_Continue;
    default:
        return CXChildVisit_Recurse;
    }
}

/* ------------------------------------------------------------------ */
/* compile_commands.json parsing                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    char *directory;
    char *file;
    char **args; uint32_t nargs;   /* includes compiler name at [0] */
} TUEntry;

static void tu_free(TUEntry *e) {
    free(e->directory); free(e->file);
    for (uint32_t i = 0; i < e->nargs; i++) free(e->args[i]);
    free(e->args);
    memset(e, 0, sizeof(*e));
}

/* Minimal JSON string scanner for the compile_commands subset we need:
   entries are objects with "directory", "file", "command"|"arguments". */
static const char *json_skip_ws(const char *p) { while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++; return p; }

/* Parse a JSON string starting at *p=='"'. Advances *p past closing quote.
   Handles standard escapes. Returns malloc'd string. */
static char *json_parse_string(const char **pp) {
    const char *p = *pp;
    if (*p != '"') return NULL;
    p++;
    SBuf b = {0};
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
            case 'n': sb_addc(&b, '\n'); break;
            case 't': sb_addc(&b, '\t'); break;
            case 'r': sb_addc(&b, '\r'); break;
            case 'b': sb_addc(&b, '\b'); break;
            case 'f': sb_addc(&b, '\f'); break;
            case 'u': {
                /* \uXXXX: decode BMP to UTF-8 (approx; surrogate pairs skipped). */
                unsigned code = 0;
                for (int i = 1; i <= 4 && p[i]; i++) {
                    char c = p[i]; code <<= 4;
                    if (c >= '0' && c <= '9') code |= (unsigned)(c - '0');
                    else if (c >= 'a' && c <= 'f') code |= (unsigned)(c - 'a' + 10);
                    else if (c >= 'A' && c <= 'F') code |= (unsigned)(c - 'A' + 10);
                }
                p += 4;
                if (code < 0x80) sb_addc(&b, (char)code);
                else if (code < 0x800) { sb_addc(&b, (char)(0xC0 | (code >> 6))); sb_addc(&b, (char)(0x80 | (code & 0x3F))); }
                else { sb_addc(&b, (char)(0xE0 | (code >> 12))); sb_addc(&b, (char)(0x80 | ((code >> 6) & 0x3F))); sb_addc(&b, (char)(0x80 | (code & 0x3F))); }
                break;
            }
            default: sb_addc(&b, *p); break;
            }
            p++;
        } else {
            sb_addc(&b, *p);
            p++;
        }
    }
    if (*p == '"') p++;
    *pp = p;
    if (!b.buf) return xstrdup("");
    return b.buf;
}

/* Split a command string on whitespace respecting simple quoting. */
static char **split_command(const char *cmd, uint32_t *out_n) {
    uint32_t cap = 16, n = 0;
    char **args = xmalloc(cap * sizeof(char *));
    const char *p = cmd;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        SBuf tok = {0};
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            while (*p && *p != q) {
                if (q == '"' && *p == '\\' && p[1]) p++;
                sb_addc(&tok, *p++);
            }
            if (*p == q) p++;
        } else {
            while (*p && *p != ' ' && *p != '\t') {
                if (*p == '\\' && p[1]) p++;
                sb_addc(&tok, *p++);
            }
        }
        if (n >= cap) { cap *= 2; args = xrealloc(args, cap * sizeof(char *)); }
        args[n++] = tok.buf ? tok.buf : xstrdup("");
    }
    *out_n = n;
    return args;
}

static int parse_compile_commands(const char *path, TUEntry **out_entries, uint32_t *out_n) {
    char *text = read_file(path);
    if (!text) { fprintf(stderr, "introspect: cannot read %s\n", path); return 0; }
    uint32_t cap = 16, n = 0;
    TUEntry *entries = xmalloc(cap * sizeof(TUEntry));
    memset(entries, 0, cap * sizeof(TUEntry));
    const char *p = json_skip_ws(text);
    if (*p != '[') { fprintf(stderr, "introspect: %s is not a JSON array\n", path); free(text); free(entries); return 0; }
    p++;
    for (;;) {
        p = json_skip_ws(p);
        if (*p == ']') { p++; break; }
        if (*p != '{') { p++; continue; }
        TUEntry e; memset(&e, 0, sizeof(e));
        p++; /* consume { */
        int depth = 1;
        while (*p && depth > 0) {
            p = json_skip_ws(p);
            if (*p == '}') { p++; depth--; break; }
            if (*p == ',') { p++; continue; }
            if (*p == '"') {
                char *key = json_parse_string(&p);
                p = json_skip_ws(p);
                if (*p == ':') p++;
                p = json_skip_ws(p);
                if (!strcmp(key, "directory") && *p == '"') e.directory = json_parse_string(&p);
                else if (!strcmp(key, "file") && *p == '"') e.file = json_parse_string(&p);
                else if (!strcmp(key, "command") && *p == '"') {
                    char *cmd = json_parse_string(&p);
                    e.args = split_command(cmd, &e.nargs);
                    free(cmd);
                } else if (!strcmp(key, "arguments") && *p == '[') {
                    p++;
                    uint32_t acap = 16, an = 0;
                    char **args = xmalloc(acap * sizeof(char *));
                    for (;;) {
                        p = json_skip_ws(p);
                        if (*p == ']') { p++; break; }
                        if (*p == ',') { p++; continue; }
                        if (*p == '"') {
                            if (an >= acap) { acap *= 2; args = xrealloc(args, acap * sizeof(char *)); }
                            args[an++] = json_parse_string(&p);
                        } else p++;
                    }
                    e.args = args; e.nargs = an;
                } else {
                    /* Skip unknown value (string / number / bool / null / nested). */
                    if (*p == '"') { char *tmp = json_parse_string(&p); free(tmp); }
                    else if (*p == '{' || *p == '[') {
                        char open = *p, close = (open == '{') ? '}' : ']';
                        int d = 1; p++;
                        while (*p && d > 0) {
                            if (*p == '"') { char *tmp = json_parse_string(&p); free(tmp); continue; }
                            if (*p == open) d++;
                            else if (*p == close) d--;
                            p++;
                        }
                    } else {
                        while (*p && *p != ',' && *p != '}') p++;
                    }
                }
                free(key);
                continue;
            }
            p++;
        }
        if (e.file && e.args && e.nargs > 0) {
            if (n >= cap) { cap *= 2; entries = xrealloc(entries, cap * sizeof(TUEntry)); }
            entries[n++] = e;
        } else {
            tu_free(&e);
        }
    }
    free(text);
    *out_entries = entries; *out_n = n;
    return 1;
}

/* Filter compile args for libclang: drop compiler, -o*, -c, -MD/-MMD/-MF/-MT/-MQ
   and their operands, keep the rest (-I, -D, -std, -isystem, ...). */
static char **filter_args(char **args, uint32_t nargs, uint32_t *out_n) {
    uint32_t cap = nargs + 1, n = 0;
    char **out = xmalloc(cap * sizeof(char *));
    for (uint32_t i = 1; i < nargs; i++) { /* skip argv0 */
        const char *a = args[i];
        if (!strcmp(a, "-c")) continue;
        if (!strncmp(a, "-o", 2) && a[2]) continue;        /* -oFILE */
        if (!strcmp(a, "-o")) { i++; continue; }           /* -o FILE */
        if (!strcmp(a, "-MD") || !strcmp(a, "-MMD")) continue;
        if (!strcmp(a, "-MF") || !strcmp(a, "-MT") || !strcmp(a, "-MQ")) { i++; continue; }
        if (!strncmp(a, "-MF", 3) && a[3]) continue;
        if (!strncmp(a, "-MT", 3) && a[3]) continue;
        if (!strncmp(a, "-MQ", 3) && a[3]) continue;
        if (!strcmp(a, "-MP")) continue;
        /* Drop the source file itself (we pass it explicitly). */
        out[n++] = args[i];
    }
    *out_n = n;
    return out;
}

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

static void usage(const char *argv0) {
    fprintf(stderr,
        "Usage:\n"
        "  %s <compile_commands.json> <out.marshal> [--src-root DIR]\n"
        "  %s --files file.c [file.c...] --out out.marshal [--src-root DIR] [--cluster-resolution G] [--no-cluster]\n", argv0, argv0);
}


/* ------------------------------------------------------------------ */
/* Louvain community detection (design doc §3, Phase 2)                */
/*                                                                    */
/* Graph nodes = files. Edge weight between files A,B = weighted sum  */
/* of index edges crossing them: CALL=1, READ=1, MUTATE=3, INIT/      */
/* DESTROY=2, INDIRECT/CALLBACK=1 (ownership writes dominate).        */
/* Standard two-phase Louvain with modularity resolution gamma       */
/* (default 1.0; --cluster-resolution scales it). Aggregation         */
/* repeats until no move improves modularity or one community left.   */
/* Deterministic: nodes visited in index order; ties keep lowest id.  */
/* Results are written back as FileRow.cluster + ClusterRow table.    */
/* ------------------------------------------------------------------ */

typedef struct { uint32_t a, b; double w; } WEdge;

static uint32_t file_of_row_func(Builder *b, uint32_t fi) {
    if (fi >= b->nfuncs) return INDEX_INVALID_IDX;
    return b->funcs[fi].file_idx;
}

static double edge_weight_kind(uint32_t kind) {
    switch (kind) {
    case EDGE_MUTATE: return 3.0;
    case EDGE_INIT: case EDGE_DESTROY: return 2.0;
    default: return 1.0; /* CALL READ OUT CALLBACK INDIRECT */
    }
}

/* Build the aggregated weighted file graph from Builder edges. */
static WEdge *build_file_graph(Builder *b, uint32_t *out_nedges, double **out_deg, double *out_m2) {
    uint32_t nf = b->nfiles;
    /* dense accumulator (nfiles is small: hundreds at most) */
    double *mat = xmalloc(sizeof(double) * (size_t)nf * nf);
    memset(mat, 0, sizeof(double) * (size_t)nf * nf);
    for (uint32_t e = 0; e < b->nedges; e++) {
        EdgeRow *ed = &b->edges[e];
        uint32_t fa = file_of_row_func(b, ed->from_fn);
        uint32_t fb = INDEX_INVALID_IDX;
        if (ed->to_fn < b->nfuncs) fb = file_of_row_func(b, ed->to_fn);
        if (fb == INDEX_INVALID_IDX && ed->struct_idx < b->nstructs)
            fb = b->structs[ed->struct_idx].file_idx;
        if (fa >= nf || fb >= nf || fa == fb) continue;
        double w = edge_weight_kind(ed->kind);
        mat[(size_t)fa * nf + fb] += w;
        mat[(size_t)fb * nf + fa] += w;
    }
    double *deg = xmalloc(sizeof(double) * nf);
    double m2 = 0;
    for (uint32_t i = 0; i < nf; i++) {
        double d = 0;
        for (uint32_t j = 0; j < nf; j++) d += mat[(size_t)i * nf + j];
        deg[i] = d; m2 += d;
    }
    uint32_t cap = 64, n = 0;
    WEdge *edges = xmalloc(sizeof(WEdge) * cap);
    for (uint32_t i = 0; i < nf; i++)
        for (uint32_t j = i + 1; j < nf; j++) {
            double w = mat[(size_t)i * nf + j];
            if (w <= 0) continue;
            if (n >= cap) { cap *= 2; edges = xrealloc(edges, sizeof(WEdge) * cap); }
            edges[n].a = i; edges[n].b = j; edges[n].w = w; n++;
        }
    free(mat);
    *out_nedges = n; *out_deg = deg; *out_m2 = m2;
    return edges;
}

/* One Louvain local-moving pass over `nn` nodes with weighted edges.
   comm[] in/out, com_deg[] = total weighted degree per community.
   Returns number of moves made. */
static int louvain_pass(int nn, WEdge *edges, uint32_t ne,
                        double *deg, double m2, double gamma,
                        int *comm, double *com_deg) {
    if (m2 <= 0 || nn <= 0) return 0;
    /* adjacency scratch: per-node neighbor weights recomputed by scan
       (graphs here are small; clarity over speed). */
    int moves = 0;
    for (int iter = 0; iter < 100; iter++) {
        int moved_this_iter = 0;
        for (int u = 0; u < nn; u++) {
            int cu = comm[u];
            /* weight from u to each community */
            /* collect candidate communities of neighbors */
            int best_c = cu; double best_gain = 0.0;
            /* remove u first (gain measured against com without u) */
            /* k_u,in(C) for each C; iterate unique neighbor comms */
            int seen[1024]; int nseen = 0;
            for (uint32_t e = 0; e < ne; e++) {
                int v = -1;
                if ((int)edges[e].a == u) v = (int)edges[e].b;
                else if ((int)edges[e].b == u) v = (int)edges[e].a;
                if (v < 0) continue;
                int c = comm[v];
                int dup = 0;
                for (int k = 0; k < nseen; k++) if (seen[k] == c) { dup = 1; break; }
                if (!dup && nseen < 1024) seen[nseen++] = c;
            }
            for (int si = 0; si < nseen; si++) {
                int C = seen[si];
                if (C == cu) continue;
                double kin = 0;
                for (uint32_t e = 0; e < ne; e++) {
                    int v = -1;
                    if ((int)edges[e].a == u) v = (int)edges[e].b;
                    else if ((int)edges[e].b == u) v = (int)edges[e].a;
                    if (v >= 0 && comm[v] == C) kin += edges[e].w;
                }
                double degC_without = com_deg[C] - (0);
                /* deltaQ removing u from cu and inserting into C:
                   gain = kin - gamma*deg(u)*deg(C)/m2
                          - (kin_cu - gamma*deg(u)*deg(cu\ u)/m2 ...)
                   Standard form: evaluate both placements exactly by
                   temporarily recomputing. Simplified well-known form:
                   gain = kin(C) - kin(cu) - gamma*deg(u)*(deg(C)-deg(cu)+deg(u))/m2 */
                double kin_cu = 0;
                for (uint32_t e = 0; e < ne; e++) {
                    int v = -1;
                    if ((int)edges[e].a == u) v = (int)edges[e].b;
                    else if ((int)edges[e].b == u) v = (int)edges[e].a;
                    if (v >= 0 && comm[v] == cu && v != u) kin_cu += edges[e].w;
                }
                double gain = (kin - kin_cu)
                    - gamma * deg[u] * (degC_without - (com_deg[cu] - deg[u])) / m2;
                if (gain > best_gain + 1e-12) { best_gain = gain; best_c = C; }
            }
            if (best_c != cu && best_gain > 0) {
                com_deg[cu] -= deg[u];
                com_deg[best_c] += deg[u];
                comm[u] = best_c;
                moved_this_iter++; moves++;
            }
        }
        if (!moved_this_iter) break;
    }
    return moves;
}

static void run_louvain(Builder *b, double gamma) {
    uint32_t nf = b->nfiles;
    for (uint32_t i = 0; i < nf; i++) b->files[i].cluster = INDEX_INVALID_IDX;
    if (nf == 0) return;
    uint32_t ne = 0; double *deg = NULL, m2 = 0;
    WEdge *orig_edges = build_file_graph(b, &ne, &deg, &m2);
    if (nf == 1 || ne == 0 || m2 <= 0) { free(orig_edges); free(deg); return; }

    /* membership[file] = current supernode index, refined level by level.
       cur graph owns its arrays; orig_edges/deg stay valid throughout. */
    int *member = xmalloc(sizeof(int) * nf);
    for (uint32_t i = 0; i < nf; i++) member[i] = (int)i;

    WEdge *cur_edges = orig_edges; uint32_t cur_ne = ne;
    double *cur_deg = deg; double cur_m2 = m2; int nn = (int)nf;
    int own_cur = 0; /* cur_edges/cur_deg owned by loop after level 1 */

    for (int level = 0; level < 20; level++) {
        int *comm = xmalloc(sizeof(int) * nn);
        for (int i = 0; i < nn; i++) comm[i] = i;
        double *com_deg = xmalloc(sizeof(double) * nn);
        for (int i = 0; i < nn; i++) com_deg[i] = cur_deg[i];
        louvain_pass(nn, cur_edges, cur_ne, cur_deg, cur_m2, gamma, comm, com_deg);

        /* normalize community ids 0..ncom-1 */
        int *remap = xmalloc(sizeof(int) * nn);
        for (int i = 0; i < nn; i++) remap[i] = -1;
        int ncom = 0;
        int *norm = xmalloc(sizeof(int) * nn);
        for (int i = 0; i < nn; i++) {
            int c = comm[i];
            if (c < 0 || c >= nn) { norm[i] = i; continue; }
            if (remap[c] < 0) remap[c] = ncom++;
            norm[i] = remap[c];
        }
        free(remap);
        /* compose: member[file] = norm[member[file]] */
        for (uint32_t i = 0; i < nf; i++) member[i] = norm[member[i]];
        free(comm); free(com_deg);

        if (ncom <= 1 || ncom == nn) { free(norm); break; }

        /* aggregate graph over ncom supernodes */
        double *mat = xmalloc(sizeof(double) * (size_t)ncom * ncom);
        memset(mat, 0, sizeof(double) * (size_t)ncom * ncom);
        for (uint32_t e = 0; e < cur_ne; e++) {
            int ca = norm[cur_edges[e].a], cb = norm[cur_edges[e].b];
            if (ca == cb) continue;
            mat[(size_t)ca * ncom + cb] += cur_edges[e].w;
            mat[(size_t)cb * ncom + ca] += cur_edges[e].w;
        }
        double *ndeg = xmalloc(sizeof(double) * ncom);
        double nm2 = 0;
        for (int i = 0; i < ncom; i++) {
            double d = 0;
            for (int j = 0; j < ncom; j++) d += mat[(size_t)i * ncom + j];
            ndeg[i] = d; nm2 += d;
        }
        uint32_t ncap = 64, nne = 0;
        WEdge *nedges = xmalloc(sizeof(WEdge) * ncap);
        for (int i = 0; i < ncom; i++)
            for (int j = i + 1; j < ncom; j++) {
                double w = mat[(size_t)i * ncom + j];
                if (w <= 0) continue;
                if (nne >= ncap) { ncap *= 2; nedges = xrealloc(nedges, sizeof(WEdge) * ncap); }
                nedges[nne].a = (uint32_t)i; nedges[nne].b = (uint32_t)j; nedges[nne].w = w; nne++;
            }
        free(mat); free(norm);
        if (own_cur) { free(cur_edges); free(cur_deg); }
        cur_edges = nedges; cur_ne = nne; cur_deg = ndeg; cur_m2 = nm2;
        nn = ncom; own_cur = 1;
        if (ncom <= 1) break;
    }
    if (own_cur) { free(cur_edges); free(cur_deg); }

    /* normalize final membership to 0..K-1 by first appearance */
    int maxid = -1;
    for (uint32_t i = 0; i < nf; i++) if (member[i] > maxid) maxid = member[i];
    int *remap2 = xmalloc(sizeof(int) * (maxid + 1 > 0 ? maxid + 1 : 1));
    for (int i = 0; i <= maxid; i++) remap2[i] = -1;
    int K = 0;
    uint32_t *finalc = xmalloc(sizeof(uint32_t) * nf);
    for (uint32_t i = 0; i < nf; i++) {
        int c = member[i];
        if (c < 0 || c > maxid) { finalc[i] = INDEX_INVALID_IDX; continue; }
        if (remap2[c] < 0) remap2[c] = K++;
        finalc[i] = (uint32_t)remap2[c];
    }
    free(remap2); free(member);

    /* modularity on the ORIGINAL graph */
    double Q = 0;
    if (m2 > 0 && K > 0) {
        double *cdeg = xmalloc(sizeof(double) * K);
        memset(cdeg, 0, sizeof(double) * K);
        for (uint32_t i = 0; i < nf; i++)
            if (finalc[i] != INDEX_INVALID_IDX) cdeg[finalc[i]] += deg[i];
        for (uint32_t e = 0; e < ne; e++)
            if (orig_edges[e].a < nf && orig_edges[e].b < nf &&
                finalc[orig_edges[e].a] == finalc[orig_edges[e].b] &&
                finalc[orig_edges[e].a] != INDEX_INVALID_IDX)
                Q += 2.0 * orig_edges[e].w / m2;
        for (int c = 0; c < K; c++) Q -= gamma * (cdeg[c] / m2) * (cdeg[c] / m2);
        free(cdeg);
    }

    for (uint32_t i = 0; i < nf; i++) b->files[i].cluster = finalc[i];
    b->nclusters = (uint32_t)K;
    b->clusters = xmalloc(sizeof(ClusterRow) * (K ? K : 1));
    memset(b->clusters, 0, sizeof(ClusterRow) * (K ? K : 1));
    for (int c = 0; c < K; c++) {
        ClusterRow *r = &b->clusters[c];
        snprintf(r->sid, sizeof(r->sid), "cluster:%d", c);
        r->modularity_x1000 = Q < 0 ? 0u : (uint32_t)(Q * 1000.0); /* clamp: storage is unsigned */
        uint32_t bestf = INDEX_INVALID_IDX;
        for (uint32_t i = 0; i < nf; i++)
            if (finalc[i] == (uint32_t)c) { r->file_count++; if (bestf == INDEX_INVALID_IDX) bestf = i; }
        if (bestf != INDEX_INVALID_IDX) {
            const char *p = b->files[bestf].path;
            const char *slash = strrchr(p, '/');
            const char *nm = slash ? slash + 1 : p;
            char tmp[256]; snprintf(tmp, sizeof(tmp), "%s", nm);
            char *dot = strrchr(tmp, '.');
            if (dot && dot != tmp) *dot = '\0';
            snprintf(r->name, sizeof(r->name), "%s", tmp);
        } else snprintf(r->name, sizeof(r->name), "cluster_%d", c);
    }
    for (uint32_t e = 0; e < ne; e++) {
        uint32_t a = orig_edges[e].a, bb = orig_edges[e].b;
        if (a >= nf || bb >= nf) continue;
        uint32_t ca = finalc[a], cb = finalc[bb];
        if (ca == cb && ca != INDEX_INVALID_IDX && ca < (uint32_t)K)
            b->clusters[ca].internal_weight = (uint32_t)(b->clusters[ca].internal_weight + orig_edges[e].w);
        else {
            if (ca != INDEX_INVALID_IDX && ca < (uint32_t)K)
                b->clusters[ca].external_weight = (uint32_t)(b->clusters[ca].external_weight + orig_edges[e].w);
            if (cb != INDEX_INVALID_IDX && cb < (uint32_t)K)
                b->clusters[cb].external_weight = (uint32_t)(b->clusters[cb].external_weight + orig_edges[e].w);
        }
    }
    free(finalc);
    free(orig_edges); free(deg);
}

typedef struct {
    char *canon;
    char **fargs;
    const char **clang_argv;
    uint32_t nf_args;
    CXIndex cx_index;
    CXTranslationUnit tu;
} ParseJob;

typedef struct {
    ParseJob *jobs;
    uint32_t njobs;
    uint32_t next_job;
    uint32_t done_jobs;
    pthread_mutex_t mu;
} ParsePool;

static void *parse_worker(void *arg) {
    ParsePool *pool = (ParsePool *)arg;
    for (;;) {
        pthread_mutex_lock(&pool->mu);
        uint32_t ji = pool->next_job;
        if (ji >= pool->njobs) {
            pthread_mutex_unlock(&pool->mu);
            break;
        }
        pool->next_job++;
        pthread_mutex_unlock(&pool->mu);

        ParseJob *job = &pool->jobs[ji];
        job->cx_index = clang_createIndex(0, 0);
        enum CXErrorCode pec = clang_parseTranslationUnit2(
            job->cx_index, job->canon, job->clang_argv, (int)job->nf_args, NULL, 0,
            CXTranslationUnit_None, &job->tu);
        (void)pec;

        pthread_mutex_lock(&pool->mu);
        pool->done_jobs++;
        printf("introspect: progress %u/%u\n", pool->done_jobs, pool->njobs);
        fflush(stdout);
        pthread_mutex_unlock(&pool->mu);
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Pluggable multi-language IRBuilder adapter                          */
/* ------------------------------------------------------------------ */

static uint32_t ir_add_file_cb(void *ctx, const char *abs_path, const char *rel_sid, int is_header) {
    Builder *b = (Builder *)ctx;
    uint32_t fi = b_add_file(b, rel_sid, abs_path);
    if (is_header) b->files[fi].is_header = 1;
    return fi;
}

static uint32_t ir_add_struct_cb(void *ctx, const char *name, uint32_t file_idx,
                                 const char *file_sid, uint32_t line,
                                 uint32_t size_bytes, uint32_t align_bytes, int is_public) {
    Builder *b = (Builder *)ctx;
    uint32_t existing = find_struct(b, name, file_idx);
    if (existing != INDEX_INVALID_IDX) return existing;
    uint32_t si = b_add_struct(b);
    StructRow *sr = &b->structs[si];
    snprintf(sr->sid, sizeof(sr->sid), "struct:%s", name);
    copy_trunc(sr->name, sizeof(sr->name), name);
    copy_trunc(sr->file_sid, sizeof(sr->file_sid), file_sid ? file_sid : "");
    sr->file_idx = file_idx;
    sr->line = line;
    sr->is_public = is_public ? 1u : 0u;
    sr->size_bytes = size_bytes;
    sr->align_bytes = align_bytes ? align_bytes : 8u;
    return si;
}

static uint32_t ir_add_field_cb(void *ctx, uint32_t struct_idx, const char *name,
                                const char *type_spelling, uint32_t offset, uint32_t size_bytes) {
    Builder *b = (Builder *)ctx;
    if (struct_idx >= b->nstructs) return INDEX_INVALID_IDX;
    StructRow *sr = &b->structs[struct_idx];
    for (uint32_t k = 0; k < sr->field_count; k++) {
        uint32_t fi = sr->field_start + k;
        if (fi < b->nfields && !strcmp(b->fields[fi].name, name)) return fi;
    }
    if (sr->field_count == 0) sr->field_start = b->nfields;
    if (sr->field_start + sr->field_count != b->nfields) return INDEX_INVALID_IDX;
    uint32_t fi = b_add_field(b);
    sr = &b->structs[struct_idx];
    FieldRow *fr = &b->fields[fi];
    snprintf(fr->sid, sizeof(fr->sid), "field:%s.%s", sr->name, name);
    copy_trunc(fr->name, sizeof(fr->name), name);
    copy_trunc(fr->type_spelling, sizeof(fr->type_spelling), type_spelling ? type_spelling : "");
    fr->offset = offset;
    fr->size_bytes = size_bytes;
    sr->field_count++;
    if (offset + size_bytes > sr->size_bytes) sr->size_bytes = offset + size_bytes;
    return fi;
}

static uint32_t ir_add_func_cb(void *ctx, const char *name, uint32_t file_idx,
                               const char *file_sid, uint32_t line, uint32_t end_line,
                               const char *signature, int is_public, int is_static) {
    Builder *b = (Builder *)ctx;
    for (uint32_t i = 0; i < b->nfuncs; i++) {
        if (b->funcs[i].file_idx == file_idx && b->funcs[i].line == line && !strcmp(b->funcs[i].name, name)) {
            if (end_line >= b->funcs[i].line) b->funcs[i].end_line = end_line;
            if (signature && signature[0]) copy_trunc(b->funcs[i].signature, sizeof(b->funcs[i].signature), signature);
            return i;
        }
    }
    uint32_t fi = b_add_func(b);
    FuncRow *fr = &b->funcs[fi];
    snprintf(fr->sid, sizeof(fr->sid), "fn:%s", name);
    copy_trunc(fr->name, sizeof(fr->name), name);
    copy_trunc(fr->file_sid, sizeof(fr->file_sid), file_sid ? file_sid : "");
    fr->file_idx = file_idx;
    fr->line = line;
    fr->end_line = (end_line >= line) ? end_line : line;
    fr->is_public = is_public ? 1u : 0u;
    fr->is_static = is_static ? 1u : 0u;
    fr->is_definition = 1u;
    if (signature && signature[0]) copy_trunc(fr->signature, sizeof(fr->signature), signature);
    return fi;
}

static void ir_add_edge_cb(void *ctx, uint32_t kind, uint32_t from_fn, uint32_t to_fn,
                           uint32_t struct_idx, uint32_t field_idx,
                           uint32_t line, const char *target_name) {
    Builder *b = (Builder *)ctx;
    if (from_fn >= b->nfuncs) return;
    EdgeRow e;
    memset(&e, 0, sizeof(e));
    snprintf(e.sid, sizeof(e.sid), "edge:%u:%u:%u:%s", from_fn, kind, line, target_name ? target_name : "");
    e.kind = kind;
    e.from_fn = from_fn;
    e.to_fn = to_fn;
    e.struct_idx = struct_idx;
    e.field_idx = field_idx;
    e.line = line;
    if (target_name) copy_trunc(e.target_name, sizeof(e.target_name), target_name);
    b_add_edge_row(b, &e);
}

static uint32_t ir_find_func_cb(void *ctx, const char *name) {
    return find_func_by_name((Builder *)ctx, name);
}

static int ir_find_field_cb(void *ctx, const char *field_name, uint32_t *out_struct_idx, uint32_t *out_field_idx) {
    Builder *b = (Builder *)ctx;
    for (uint32_t s = 0; s < b->nstructs; s++) {
        const StructRow *sr = &b->structs[s];
        for (uint32_t k = 0; k < sr->field_count; k++) {
            uint32_t fi = sr->field_start + k;
            if (fi < b->nfields && !strcmp(b->fields[fi].name, field_name)) {
                *out_struct_idx = s;
                *out_field_idx = fi;
                return 1;
            }
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *cc_path = NULL;
    const char *out_path = NULL;
    const char *src_root = NULL;
    double cluster_gamma = 0; /* 0 = auto (sweep below) */
    int do_cluster = 1;
    char **file_list = NULL; uint32_t nfiles_list = 0;
    const char *extra_inc[64]; uint32_t nextra_inc = 0;

    const char *pos[16]; int npos = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--files")) {
            file_list = argv + i + 1;
            /* Consume until --out or --src-root. */
            int j = i + 1;
            while (j < argc && strncmp(argv[j], "--", 2) != 0) j++;
            nfiles_list = (uint32_t)(j - (i + 1));
            i = j - 1;
        } else if (!strcmp(argv[i], "--out")) {
            if (i + 1 >= argc) { usage(argv[0]); return 2; }
            out_path = argv[++i];
        } else if (!strcmp(argv[i], "--src-root")) {
            if (i + 1 >= argc) { usage(argv[0]); return 2; }
            src_root = argv[++i];
        } else if (!strcmp(argv[i], "--cluster-resolution")) {
            if (i + 1 >= argc) { usage(argv[0]); return 2; }
            cluster_gamma = atof(argv[++i]);
        } else if (!strcmp(argv[i], "--no-cluster")) {
            do_cluster = 0;
        } else if (argv[i][0] == '-' && argv[i][1] == 'I') {
            if (nextra_inc < 64) extra_inc[nextra_inc++] = argv[i];
        } else if (argv[i][0] == '-' && argv[i][1]) {
            fprintf(stderr, "introspect: unknown option %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        } else {
            if (npos < 16) pos[npos++] = argv[i];
        }
    }
    if (!out_path && npos >= 2) out_path = pos[1];
    if (!cc_path && npos >= 1 && !file_list) cc_path = pos[0];
    if (!out_path || (!cc_path && !file_list)) {
        usage(argv[0]);
        return 2;
    }

    if (src_root && src_root[0]) {
        char *cr = canon_path(src_root, NULL);
        copy_trunc(g_src_root, sizeof(g_src_root), cr);
        free(cr);
        size_t rl = strlen(g_src_root);
        while (rl > 1 && g_src_root[rl - 1] == '/') g_src_root[--rl] = '\0';
    }

    TUEntry *entries = NULL; uint32_t nentries = 0;
    TUEntry *list_entries = NULL;
    if (file_list) {
        /* Discover system C++ stdlib include dirs once for .cpp/.cc files */
        char cpp_inc1[256] = {0}, cpp_inc2[256] = {0};
        for (int ver = 15; ver >= 8; ver--) {
            char cand1[256], cand2[256];
            snprintf(cand1, sizeof(cand1), "/usr/include/c++/%d", ver);
            struct stat st1;
            if (stat(cand1, &st1) == 0 && S_ISDIR(st1.st_mode)) {
                copy_trunc(cpp_inc1, sizeof(cpp_inc1), cand1);
                snprintf(cand2, sizeof(cand2), "/usr/include/x86_64-linux-gnu/c++/%d", ver);
                if (stat(cand2, &st1) == 0 && S_ISDIR(st1.st_mode))
                    copy_trunc(cpp_inc2, sizeof(cpp_inc2), cand2);
                else {
                    snprintf(cand2, sizeof(cand2), "/usr/include/aarch64-linux-gnu/c++/%d", ver);
                    if (stat(cand2, &st1) == 0 && S_ISDIR(st1.st_mode))
                        copy_trunc(cpp_inc2, sizeof(cpp_inc2), cand2);
                }
                break;
            }
        }
        list_entries = xmalloc(nfiles_list * sizeof(TUEntry));
        memset(list_entries, 0, nfiles_list * sizeof(TUEntry));
        for (uint32_t i = 0; i < nfiles_list; i++) {
            int is_cpp = has_suffix(file_list[i], ".cpp") || has_suffix(file_list[i], ".cc") ||
                         has_suffix(file_list[i], ".cxx") || has_suffix(file_list[i], ".hpp");
            int is_hdr = has_suffix(file_list[i], ".h") || has_suffix(file_list[i], ".hpp");
            /* For header-only libraries (e.g. stb), detect #ifdef *_IMPLEMENTATION macro */
            char impl_def[128] = {0};
            if (is_hdr) {
                FILE *hf = fopen(file_list[i], "r");
                if (hf) {
                    char lbuf[512];
                    int lines_read = 0;
                    while (fgets(lbuf, sizeof(lbuf), hf) && lines_read++ < 4000) {
                        char *p = strstr(lbuf, "_IMPLEMENTATION");
                        if (!p) continue;
                        if (!strstr(lbuf, "#ifdef") && !strstr(lbuf, "defined(")) continue;
                        char *s = p;
                        while (s > lbuf && (isalnum((unsigned char)s[-1]) || s[-1] == '_')) s--;
                        size_t mlen = (size_t)((p + 15) - s);
                        if (mlen > 15 && mlen + 3 < sizeof(impl_def)) {
                            snprintf(impl_def, sizeof(impl_def), "-D%.*s", (int)mlen, s);
                            break;
                        }
                    }
                    fclose(hf);
                }
            }
            uint32_t extra_hdr = (is_hdr ? 2u : 0u) + (impl_def[0] ? 1u : 0u);
            uint32_t extra_cpp = is_cpp ? (1u + (cpp_inc1[0] ? 2u : 0u) + (cpp_inc2[0] ? 2u : 0u)) : 0u;
            list_entries[i].file = xstrdup(file_list[i]);
            list_entries[i].directory = xstrdup(".");
            list_entries[i].args = xmalloc((2 + nextra_inc + extra_cpp + extra_hdr) * sizeof(char *));
            uint32_t a = 0;
            list_entries[i].args[a++] = xstrdup(is_cpp ? "c++" : "cc");
            if (is_hdr) {
                list_entries[i].args[a++] = xstrdup("-x");
                list_entries[i].args[a++] = xstrdup(is_cpp ? "c++" : "c");
            }
            if (impl_def[0]) list_entries[i].args[a++] = xstrdup(impl_def);
            if (is_cpp) {
                list_entries[i].args[a++] = xstrdup("-std=c++17");
                if (cpp_inc1[0]) {
                    list_entries[i].args[a++] = xstrdup("-isystem");
                    list_entries[i].args[a++] = xstrdup(cpp_inc1);
                }
                if (cpp_inc2[0]) {
                    list_entries[i].args[a++] = xstrdup("-isystem");
                    list_entries[i].args[a++] = xstrdup(cpp_inc2);
                }
            }
            for (uint32_t k = 0; k < nextra_inc; k++)
                list_entries[i].args[a++] = xstrdup(extra_inc[k]);
            list_entries[i].args[a++] = xstrdup(file_list[i]);
            list_entries[i].nargs = a;
        }
        entries = list_entries; nentries = nfiles_list;
    } else {
        if (!parse_compile_commands(cc_path, &entries, &nentries)) return 1;
    }
    if (nentries == 0) {
        fprintf(stderr, "introspect: no usable entries (cc=%s files=%u)\n",
                cc_path ? cc_path : "(files mode)", nfiles_list);
        return 1;
    }

    Builder b; memset(&b, 0, sizeof(b));

    /* Partition files across pluggable language frontends (ASM, Python, ...) vs libclang C/C++. */
    static const LangFrontend *const k_frontends[] = { &g_fe_asm, &g_fe_python };
    const size_t k_nfrontends = sizeof(k_frontends) / sizeof(k_frontends[0]);
    const char **fe_files[2] = { NULL, NULL };
    uint32_t fe_counts[2] = { 0, 0 };
    for (size_t fi = 0; fi < k_nfrontends; fi++)
        fe_files[fi] = xmalloc((nentries + 1) * sizeof(char *));

    /* Deduplicate TUs by canonical file path and build C/C++ parse jobs up front. */
    ParseJob *jobs = xmalloc(nentries * sizeof(ParseJob));
    memset(jobs, 0, nentries * sizeof(ParseJob));
    uint32_t njobs = 0;
    for (uint32_t ei = 0; ei < nentries; ei++) {
        TUEntry *e = &entries[ei];
        const char *dir = e->directory && e->directory[0] ? e->directory : ".";
        char *canon = canon_path(e->file, dir);

        /* Route non-C/C++ files to their registered language frontend */
        int handled_by_fe = 0;
        for (size_t fi = 0; fi < k_nfrontends; fi++) {
            if (k_frontends[fi]->matches_path(canon)) {
                int fdup = 0;
                for (uint32_t k = 0; k < fe_counts[fi]; k++)
                    if (!strcmp(fe_files[fi][k], canon)) { fdup = 1; break; }
                if (!fdup) fe_files[fi][fe_counts[fi]++] = canon;
                else free(canon);
                handled_by_fe = 1;
                break;
            }
        }
        if (handled_by_fe) continue;
        int dup = 0;
        for (uint32_t s = 0; s < njobs; s++)
            if (!strcmp(jobs[s].canon, canon)) { dup = 1; break; }
        if (dup) {
            free(canon);
            continue;
        }

        uint32_t nf_args = 0;
        char **fargs = filter_args(e->args, e->nargs, &nf_args);
        {
            uint32_t w = 0;
            for (uint32_t r = 0; r < nf_args; r++) {
                const char *a = fargs[r];
                if (!strcmp(a, e->file) || !strcmp(a, canon)) continue;
                char *ac = canon_path(a, dir);
                int same = !strcmp(ac, canon);
                free(ac);
                if (same) continue;
                fargs[w++] = fargs[r];
            }
            nf_args = w;
        }
        const char **clang_argv = xmalloc((nf_args + 1) * sizeof(char *));
        for (uint32_t r = 0; r < nf_args; r++) clang_argv[r] = fargs[r];
        clang_argv[nf_args] = NULL;

        jobs[njobs].canon = canon;
        jobs[njobs].fargs = fargs;
        jobs[njobs].clang_argv = clang_argv;
        jobs[njobs].nf_args = nf_args;
        njobs++;
    }

    /* Parse all TUs in parallel across worker threads (one CXIndex per job). */
    long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
    uint32_t nworkers = (ncpu > 1) ? (uint32_t)ncpu : 1u;
    if (nworkers > 8u) nworkers = 8u;
    if (nworkers > njobs) nworkers = njobs;

    ParsePool pool;
    memset(&pool, 0, sizeof(pool));
    pool.jobs = jobs;
    pool.njobs = njobs;
    pthread_mutex_init(&pool.mu, NULL);

    if (njobs > 0) {
        if (nworkers <= 1u) {
            parse_worker(&pool);
        } else {
            pthread_t threads[8];
            for (uint32_t t = 0; t < nworkers; t++)
                pthread_create(&threads[t], NULL, parse_worker, &pool);
            for (uint32_t t = 0; t < nworkers; t++)
                pthread_join(threads[t], NULL);
        }
    }
    pthread_mutex_destroy(&pool.mu);

    /* Walk C/C++ ASTs serially in deterministic job order into Builder b. */
    int parsed = 0;
    for (uint32_t ji = 0; ji < njobs; ji++) {
        ParseJob *job = &jobs[ji];
        free(job->fargs);
        free(job->clang_argv);
        if (!job->tu) {
            fprintf(stderr, "introspect: warning: failed to parse %s\n", job->canon);
            if (job->cx_index) clang_disposeIndex(job->cx_index);
            free(job->canon);
            continue;
        }
        AstCtx ac; memset(&ac, 0, sizeof(ac));
        ac.b = &b;
        ac.src_root = src_root ? src_root : "";
        ac.main_file = clang_getFile(job->tu, job->canon);
        ac.tu_cursor = clang_getTranslationUnitCursor(job->tu);
        clang_visitChildren(ac.tu_cursor, decl_visitor, &ac);
        clang_disposeTranslationUnit(job->tu);
        clang_disposeIndex(job->cx_index);
        parsed++;
        if (getenv("MC_DEBUG"))
            fprintf(stderr, "[tu %u %s] files=%u structs=%u fields=%u funcs=%u edges=%u srcs=%u\n",
                    ji, job->canon, b.nfiles, b.nstructs, b.nfields, b.nfuncs, b.nedges, b.nsrcs);
        free(job->canon);
    }
    free(jobs);

    /* Run pluggable non-C language frontends (ASM, Python, ...) into the same Builder b */
    IRBuilder ir = {
        &b,
        ir_add_file_cb,
        ir_add_struct_cb,
        ir_add_field_cb,
        ir_add_func_cb,
        ir_add_edge_cb,
        ir_find_func_cb,
        ir_find_field_cb
    };
    for (size_t fi = 0; fi < k_nfrontends; fi++) {
        if (fe_counts[fi] > 0) {
            parsed += k_frontends[fi]->index_files(&ir, fe_files[fi], fe_counts[fi], g_src_root);
            for (uint32_t k = 0; k < fe_counts[fi]; k++) free((void *)fe_files[fi][k]);
        }
        free(fe_files[fi]);
    }

    /* Cross-frontend call target resolution (e.g., C <-> ASM or cross-file calls) */
    for (uint32_t e = 0; e < b.nedges; e++) {
        if (b.edges[e].kind == EDGE_CALL && b.edges[e].to_fn == INDEX_INVALID_IDX && b.edges[e].target_name[0]) {
            b.edges[e].to_fn = find_func_by_name(&b, b.edges[e].target_name);
        }
    }

    for (uint32_t i = 0; i < nentries; i++) tu_free(&entries[i]);
    free(entries);

    if (parsed == 0) {
        fprintf(stderr, "introspect: no translation units parsed\n");
        return 1;
    }

    if (do_cluster) {
        if (cluster_gamma > 0) {
            run_louvain(&b, cluster_gamma);
        } else {
            /* Auto-resolution: smallest gamma in [1,1.5,2,2.5,3] whose
               partition has 2..min(8,files) communities; else gamma=2. */
            static const double gammas[] = {1.0, 1.5, 2.0, 2.5, 3.0};
            uint32_t want_max = b.nfiles < 8 ? b.nfiles : 8;
            if (want_max < 2) want_max = 2;
            int picked = 0;
            for (int gi = 0; gi < 5 && !picked; gi++) {
                /* snapshot file clusters, try, keep if in range */
                uint32_t *save = xmalloc(sizeof(uint32_t) * (b.nfiles ? b.nfiles : 1));
                ClusterRow *savec = NULL;
                if (b.nclusters) { savec = xmalloc(sizeof(ClusterRow) * b.nclusters); memcpy(savec, b.clusters, sizeof(ClusterRow) * b.nclusters); }
                uint32_t saven = b.nclusters;
                for (uint32_t fi = 0; fi < b.nfiles; fi++) save[fi] = b.files[fi].cluster;
                run_louvain(&b, gammas[gi]);
                if (b.nclusters >= 2 && b.nclusters <= want_max) {
                    picked = 1;
                    fprintf(stderr, "introspect: louvain gamma=%.2f -> %u clusters\n", gammas[gi], b.nclusters);
                } else {
                    /* restore for next try / final fallback handling */
                    for (uint32_t fi = 0; fi < b.nfiles; fi++) b.files[fi].cluster = save[fi];
                    free(b.clusters); b.clusters = savec; b.nclusters = saven;
                    if (gi == 4) {
                        /* none fit: use gamma=2 result */
                        run_louvain(&b, 2.0);
                        fprintf(stderr, "introspect: louvain gamma=2.00 (fallback) -> %u clusters\n", b.nclusters);
                    }
                }
                free(save);
                if (!picked && savec && gi == 4) { /* savec already adopted or freed by run */ }
            }
        }
    }

    CodebaseIndex idx;
    memset(&idx, 0, sizeof(idx));
    idx.files = b.files; idx.file_count = b.nfiles;
    idx.structs = b.structs; idx.struct_count = b.nstructs;
    idx.fields = b.fields; idx.field_count = b.nfields;
    idx.funcs = b.funcs; idx.function_count = b.nfuncs;
    idx.edges = b.edges; idx.edge_count = b.nedges;
    idx.sources = b.sources; idx.source_count = b.nsrcs;
    idx.clusters = b.clusters; idx.cluster_count = b.nclusters;
    idx.generated_at = (uint32_t)time(NULL);

    char err[256]; err[0] = '\0';
    if (!core_write_index(out_path, &idx, err, sizeof(err))) {
        fprintf(stderr, "introspect: write failed: %s\n", err[0] ? err : "unknown error");
        return 1;
    }
    printf("introspect: %s: %u files, %u structs (%u fields), %u functions, %u edges, %u source rows, %u clusters (%d TUs)\n",
           out_path, idx.file_count, idx.struct_count, idx.field_count,
           idx.function_count, idx.edge_count, idx.source_count, idx.cluster_count, parsed);
    return 0;
}
