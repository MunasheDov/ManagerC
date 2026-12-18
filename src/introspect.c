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
#ifdef MC_COZ
#include <coz.h>
#endif
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <time.h>
#include <pthread.h>
#include <limits.h>
#include <sys/stat.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <direct.h>
#include <io.h>
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif
#else
#include <unistd.h>
#include <libgen.h>
#include <dirent.h>
#include <dlfcn.h>
#endif
#include <clang-c/Index.h>
#include "core.h"
#include "frontend.h"
#include "mc_diag.h"
#include "mc_cli.h"

/* ------------------------------------------------------------------ */
/* Dynamic libclang loader (loaded lazily only when C/C++ TUs exist)   */
/* ------------------------------------------------------------------ */

#define MC_CLANG_FUNCS(X) \
    X(clang_createIndex) \
    X(clang_Cursor_getOffsetOfField) \
    X(clang_Cursor_getTranslationUnit) \
    X(clang_Cursor_isAnonymousRecordDecl) \
    X(clang_Cursor_isBitField) \
    X(clang_disposeIndex) \
    X(clang_disposeString) \
    X(clang_disposeTokens) \
    X(clang_disposeTranslationUnit) \
    X(clang_equalCursors) \
    X(clang_getCanonicalCursor) \
    X(clang_getCString) \
    X(clang_getCursorExtent) \
    X(clang_getCursorKind) \
    X(clang_getCursorLinkage) \
    X(clang_getCursorLocation) \
    X(clang_getCursorReferenced) \
    X(clang_getCursorSemanticParent) \
    X(clang_getCursorSpelling) \
    X(clang_getCursorType) \
    X(clang_getCursorUSR) \
    X(clang_getFieldDeclBitWidth) \
    X(clang_getFile) \
    X(clang_getFileName) \
    X(clang_getInclusions) \
    X(clang_getRangeEnd) \
    X(clang_getRangeStart) \
    X(clang_getResultType) \
    X(clang_getSpellingLocation) \
    X(clang_getTokenSpelling) \
    X(clang_getTranslationUnitCursor) \
    X(clang_getTypeDeclaration) \
    X(clang_getTypeSpelling) \
    X(clang_isCursorDefinition) \
    X(clang_Location_isInSystemHeader) \
    X(clang_parseTranslationUnit2) \
    X(clang_tokenize) \
    X(clang_Type_getAlignOf) \
    X(clang_Type_getOffsetOf) \
    X(clang_Type_getSizeOf) \
    X(clang_visitChildren)

typedef struct {
    int loaded;
#define MC_CL_FIELD(fn) __typeof__(fn) *p_##fn;
    MC_CLANG_FUNCS(MC_CL_FIELD)
#undef MC_CL_FIELD
} McClangApi;

static McClangApi g_cl;

static int load_libclang(void) {
    if (g_cl.loaded) return 1;
#ifdef _WIN32
    HMODULE lib = NULL;
    char exe_p[PATH_MAX];
    if (GetModuleFileNameA(NULL, exe_p, sizeof(exe_p)) > 0) {
        char *sl = strrchr(exe_p, '\\');
        char *sl2 = strrchr(exe_p, '/');
        if (sl2 && (!sl || sl2 > sl)) sl = sl2;
        if (sl) {
            *sl = '\0';
            char cand[PATH_MAX];
            snprintf(cand, sizeof(cand), "%s\\libclang.dll", exe_p);
            lib = LoadLibraryA(cand);
        }
    }
    if (!lib) {
        const char *env = getenv("LIBCLANG_PATH");
        if (env && env[0]) {
            lib = LoadLibraryA(env);
            if (!lib) {
                char cand[PATH_MAX];
                snprintf(cand, sizeof(cand), "%s\\libclang.dll", env);
                lib = LoadLibraryA(cand);
            }
        }
    }
    if (!lib) lib = LoadLibraryA("libclang.dll");
    if (!lib) {
        fprintf(stderr, "introspect: failed to load libclang.dll (place libclang.dll next to ManagerC.exe or install LLVM)\n");
        return 0;
    }
#define MC_CL_LOAD(fn) do { \
    g_cl.p_##fn = (__typeof__(fn) *)(void *)GetProcAddress(lib, #fn); \
    if (!g_cl.p_##fn) { fprintf(stderr, "introspect: libclang.dll missing symbol %s\n", #fn); return 0; } \
} while (0);
    MC_CLANG_FUNCS(MC_CL_LOAD)
#undef MC_CL_LOAD
#else
    void *lib = NULL;
    const char *env = getenv("LIBCLANG_PATH");
    if (env && env[0]) {
        lib = dlopen(env, RTLD_LAZY);
        if (!lib) {
            char cand[PATH_MAX];
            snprintf(cand, sizeof(cand), "%s/libclang.so.1", env);
            lib = dlopen(cand, RTLD_LAZY);
            if (!lib) {
                snprintf(cand, sizeof(cand), "%s/libclang.so", env);
                lib = dlopen(cand, RTLD_LAZY);
            }
        }
    }
    static const char *const k_cands[] = {
        "libclang.so.1",
        "/usr/lib/llvm-14/lib/libclang.so.1",
        "/usr/lib/llvm-18/lib/libclang.so.1",
        "/usr/lib/llvm-17/lib/libclang.so.1",
        "/usr/lib/llvm-16/lib/libclang.so.1",
        "/usr/lib/llvm-15/lib/libclang.so.1",
        "/usr/lib/llvm-19/lib/libclang.so.1",
        "/usr/lib/x86_64-linux-gnu/libclang-14.so.1",
        "/usr/lib64/libclang.so.1",
        "libclang.so",
        NULL
    };
    for (int i = 0; !lib && k_cands[i]; i++) lib = dlopen(k_cands[i], RTLD_LAZY);
    if (!lib) {
        fprintf(stderr, "introspect: failed to load libclang (%s). Install libclang1-14 or set LIBCLANG_PATH.\n",
                dlerror() ? dlerror() : "not found");
        return 0;
    }
#define MC_CL_LOAD(fn) do { \
    *(void **)(&g_cl.p_##fn) = dlsym(lib, #fn); \
    if (!g_cl.p_##fn) { fprintf(stderr, "introspect: libclang missing symbol %s\n", #fn); return 0; } \
} while (0);
    MC_CLANG_FUNCS(MC_CL_LOAD)
#undef MC_CL_LOAD
#endif
    g_cl.loaded = 1;
    return 1;
}

#define clang_createIndex                    (g_cl.p_clang_createIndex)
#define clang_Cursor_getOffsetOfField        (g_cl.p_clang_Cursor_getOffsetOfField)
#define clang_Cursor_getTranslationUnit      (g_cl.p_clang_Cursor_getTranslationUnit)
#define clang_Cursor_isAnonymousRecordDecl   (g_cl.p_clang_Cursor_isAnonymousRecordDecl)
#define clang_Cursor_isBitField              (g_cl.p_clang_Cursor_isBitField)
#define clang_disposeIndex                   (g_cl.p_clang_disposeIndex)
#define clang_disposeString                  (g_cl.p_clang_disposeString)
#define clang_disposeTokens                  (g_cl.p_clang_disposeTokens)
#define clang_disposeTranslationUnit         (g_cl.p_clang_disposeTranslationUnit)
#define clang_equalCursors                   (g_cl.p_clang_equalCursors)
#define clang_getCanonicalCursor             (g_cl.p_clang_getCanonicalCursor)
#define clang_getCString                     (g_cl.p_clang_getCString)
#define clang_getCursorExtent                (g_cl.p_clang_getCursorExtent)
#define clang_getCursorKind                  (g_cl.p_clang_getCursorKind)
#define clang_getCursorLinkage               (g_cl.p_clang_getCursorLinkage)
#define clang_getCursorLocation              (g_cl.p_clang_getCursorLocation)
#define clang_getCursorReferenced            (g_cl.p_clang_getCursorReferenced)
#define clang_getCursorSemanticParent        (g_cl.p_clang_getCursorSemanticParent)
#define clang_getCursorSpelling              (g_cl.p_clang_getCursorSpelling)
#define clang_getCursorType                  (g_cl.p_clang_getCursorType)
#define clang_getCursorUSR                   (g_cl.p_clang_getCursorUSR)
#define clang_getFieldDeclBitWidth           (g_cl.p_clang_getFieldDeclBitWidth)
#define clang_getFile                        (g_cl.p_clang_getFile)
#define clang_getFileName                    (g_cl.p_clang_getFileName)
#define clang_getInclusions                  (g_cl.p_clang_getInclusions)
#define clang_getRangeEnd                    (g_cl.p_clang_getRangeEnd)
#define clang_getRangeStart                  (g_cl.p_clang_getRangeStart)
#define clang_getResultType                  (g_cl.p_clang_getResultType)
#define clang_getSpellingLocation            (g_cl.p_clang_getSpellingLocation)
#define clang_getTokenSpelling               (g_cl.p_clang_getTokenSpelling)
#define clang_getTranslationUnitCursor       (g_cl.p_clang_getTranslationUnitCursor)
#define clang_getTypeDeclaration             (g_cl.p_clang_getTypeDeclaration)
#define clang_getTypeSpelling                (g_cl.p_clang_getTypeSpelling)
#define clang_isCursorDefinition             (g_cl.p_clang_isCursorDefinition)
#define clang_Location_isInSystemHeader      (g_cl.p_clang_Location_isInSystemHeader)
#define clang_parseTranslationUnit2          (g_cl.p_clang_parseTranslationUnit2)
#define clang_tokenize                       (g_cl.p_clang_tokenize)
#define clang_Type_getAlignOf                (g_cl.p_clang_Type_getAlignOf)
#define clang_Type_getOffsetOf               (g_cl.p_clang_Type_getOffsetOf)
#define clang_Type_getSizeOf                 (g_cl.p_clang_Type_getSizeOf)
#define clang_visitChildren                  (g_cl.p_clang_visitChildren)

/* ------------------------------------------------------------------ */
/* Small utilities                                                     */
/* ------------------------------------------------------------------ */

static void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) { fprintf(stderr, "introspect: out of memory\n"); exit(1); } return p; }
static void *xrealloc(void *p, size_t n) { void *q = realloc(p, n ? n : 1); if (!q) { fprintf(stderr, "introspect: out of memory\n"); exit(1); } return q; }
static char *xstrdup(const char *s) { char *p = strdup(s ? s : ""); if (!p) { fprintf(stderr, "introspect: out of memory\n"); exit(1); } return p; }
static char *xstrndup(const char *s, size_t n) {
    if (!s) s = "";
    size_t len = 0;
    while (len < n && s[len]) len++;
    char *p = (char *)malloc(len + 1);
    if (!p) { fprintf(stderr, "introspect: out of memory\n"); exit(1); }
    if (len) memcpy(p, s, len);
    p[len] = '\0';
    return p;
}

static void stat_mtime_parts(const struct stat *st, int64_t *sec, int64_t *nsec) {
#ifdef _WIN32
    *sec = (int64_t)st->st_mtime;
    *nsec = 0;
#else
    *sec = (int64_t)st->st_mtim.tv_sec;
    *nsec = (int64_t)st->st_mtim.tv_nsec;
#endif
}

static void normalize_slashes(char *s) {
    if (!s) return;
    for (char *p = s; *p; p++) {
        if (*p == '\\') *p = '/';
    }
}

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
static __attribute__((unused)) void sb_printf(SBuf *b, const char *fmt, ...) {
    char tmp[4096]; va_list ap; va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap); va_end(ap);
    sb_adds(b, tmp);
}
static char *read_file(const char *path) {
    McMappedFile mf;
    if (!mc_mmap_open(path, &mf)) return NULL;
    char *out = xmalloc(mf.size + 1);
    if (mf.size > 0 && mf.data) memcpy(out, mf.data, mf.size);
    out[mf.size] = '\0';
    mc_mmap_close(&mf);
    return out;
}

/* Thread-safe cached mmap'd line slices so parallel workers don't re-read or O(N)-scan lines. */
typedef struct { char *path; McMappedLines ml; int ok; } FileCacheEntry;
static FileCacheEntry **g_file_cache = NULL;
static size_t g_file_cache_len = 0, g_file_cache_cap = 0;
static pthread_mutex_t g_file_cache_mu = PTHREAD_MUTEX_INITIALIZER;

static const McMappedLines *read_file_lines_cached(const char *path) {
    if (!path || !path[0]) return NULL;
    pthread_mutex_lock(&g_file_cache_mu);
    for (size_t i = 0; i < g_file_cache_len; i++) {
        if (!strcmp(g_file_cache[i]->path, path)) {
            const McMappedLines *res = g_file_cache[i]->ok ? &g_file_cache[i]->ml : NULL;
            pthread_mutex_unlock(&g_file_cache_mu);
            return res;
        }
    }
    FileCacheEntry *e = xmalloc(sizeof(FileCacheEntry));
    e->path = xstrdup(path);
    memset(&e->ml, 0, sizeof(e->ml));
    e->ok = mc_mmap_open_lines(path, &e->ml);
    if (g_file_cache_len >= g_file_cache_cap) {
        g_file_cache_cap = g_file_cache_cap ? g_file_cache_cap * 2 : 32;
        g_file_cache = xrealloc(g_file_cache, g_file_cache_cap * sizeof(FileCacheEntry *));
    }
    g_file_cache[g_file_cache_len++] = e;
    const McMappedLines *res = e->ok ? &e->ml : NULL;
    pthread_mutex_unlock(&g_file_cache_mu);
    return res;
}

/* Canonical absolute path (realpath/_fullpath, falling back to cwd-join). */
static char *canon_path(const char *path, const char *base_dir) {
#ifdef _WIN32
    char joined[PATH_MAX];
    int is_abs = (path[0] == '/' || path[0] == '\\' ||
                  (isalpha((unsigned char)path[0]) && path[1] == ':'));
    if (is_abs || !base_dir || !base_dir[0])
        snprintf(joined, sizeof(joined), "%s", path);
    else
        snprintf(joined, sizeof(joined), "%s/%s", base_dir, path);
    char full[PATH_MAX];
    char *out = _fullpath(full, joined, sizeof(full)) ? xstrdup(full) : xstrdup(joined);
    normalize_slashes(out);
    return out;
#else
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
#endif
}

static int has_suffix(const char *s, const char *suf) {
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && !strcmp(s + a - b, suf);
}
static int is_header_path(const char *p) {
    return has_suffix(p, ".h") || has_suffix(p, ".hh") || has_suffix(p, ".hpp") || has_suffix(p, ".hxx") || has_suffix(p, ".inl");
}

/* ------------------------------------------------------------------ */
/* Index builder (dynamic row arrays + O(1) chained hash indexes)      */
/* ------------------------------------------------------------------ */

typedef struct {
    uint32_t *head;    /* bucket heads (INDEX_INVALID_IDX = empty) */
    uint32_t  nbuckets;/* power of 2 */
    uint32_t *next;    /* per-row next link */
    uint32_t *hashes;  /* per-row cached hash */
    uint32_t  cap;     /* capacity of next/hashes */
    uint32_t  count;   /* inserted items */
} IdxHash;

static uint32_t str_hash32(const char *s) {
    uint32_t h = 2166136261u;
    if (s) for (; *s; s++) { h ^= (uint8_t)*s; h *= 16777619u; }
    return h;
}

static void idx_hash_free(IdxHash *ht) {
    free(ht->head);
    free(ht->next);
    free(ht->hashes);
    memset(ht, 0, sizeof(*ht));
}

static void idx_hash_rehash(IdxHash *ht, uint32_t new_nb) {
    uint32_t *nh = xmalloc(new_nb * sizeof(uint32_t));
    for (uint32_t i = 0; i < new_nb; i++) nh[i] = INDEX_INVALID_IDX;
    uint32_t mask = new_nb - 1;
    for (uint32_t b = 0; b < ht->nbuckets; b++) {
        uint32_t cur = ht->head[b];
        while (cur != INDEX_INVALID_IDX) {
            uint32_t nxt = ht->next[cur];
            uint32_t nb = ht->hashes[cur] & mask;
            ht->next[cur] = nh[nb];
            nh[nb] = cur;
            cur = nxt;
        }
    }
    free(ht->head);
    ht->head = nh;
    ht->nbuckets = new_nb;
}

static void idx_hash_insert(IdxHash *ht, uint32_t idx, const char *key) {
    if (idx >= ht->cap) {
        uint32_t ncap = ht->cap ? ht->cap * 2 : 64;
        while (ncap <= idx) ncap *= 2;
        ht->next   = xrealloc(ht->next,   ncap * sizeof(uint32_t));
        ht->hashes = xrealloc(ht->hashes, ncap * sizeof(uint32_t));
        for (uint32_t k = ht->cap; k < ncap; k++) {
            ht->next[k] = INDEX_INVALID_IDX;
            ht->hashes[k] = 0;
        }
        ht->cap = ncap;
    }
    if (ht->nbuckets == 0) {
        idx_hash_rehash(ht, 64);
    } else if (ht->count * 4 >= ht->nbuckets * 3) {
        idx_hash_rehash(ht, ht->nbuckets * 2);
    }
    uint32_t h = str_hash32(key);
    uint32_t b = h & (ht->nbuckets - 1);
    ht->hashes[idx] = h;
    ht->next[idx] = ht->head[b];
    ht->head[b] = idx;
    ht->count++;
}

static uint32_t idx_hash_head(const IdxHash *ht, const char *key) {
    if (!ht->nbuckets) return INDEX_INVALID_IDX;
    return ht->head[str_hash32(key) & (ht->nbuckets - 1)];
}

typedef struct {
    char     **func_usr;     uint32_t func_usr_cap;   /* parallel to funcs: decl USR (owned) */
    uint32_t  *field_struct; uint32_t field_struct_cap; /* parallel to fields: owning struct_idx */
    FileRow   *files;        uint32_t nfiles,   cap_files;
    StructRow *structs;      uint32_t nstructs, cap_structs;
    FieldRow  *fields;       uint32_t nfields,  cap_fields;
    FuncRow   *funcs;        uint32_t nfuncs,   cap_funcs;
    EdgeRow   *edges;        uint32_t nedges,   cap_edges;
    SourceRow *sources;      uint32_t nsrcs,    cap_srcs;
    ClusterRow *clusters;    uint32_t nclusters;
    IdxHash    file_ht;
    IdxHash    struct_ht;
    IdxHash    func_ht;
    IdxHash    field_ht;
} Builder;

#define GROW(arr, n, cap) do { \
    if ((n) >= (cap)) { (cap) = (cap) ? (cap) * 2 : 64; \
        (arr) = xrealloc((arr), (cap) * sizeof(*(arr))); } } while (0)

static int32_t file_index_by_path(Builder *b, const char *path) {
    uint32_t best = INDEX_INVALID_IDX;
    for (uint32_t i = idx_hash_head(&b->file_ht, path); i != INDEX_INVALID_IDX; i = b->file_ht.next[i]) {
        if (!strcmp(b->files[i].path, path) && i < best) best = i;
    }
    return best == INDEX_INVALID_IDX ? -1 : (int32_t)best;
}

static uint32_t b_add_file(Builder *b, const char *sid, const char *path) {
    int32_t ex = file_index_by_path(b, path);
    if (ex >= 0) { b->files[ex].tu_count++; return (uint32_t)ex; }
    GROW(b->files, b->nfiles, b->cap_files);
    uint32_t idx = b->nfiles++;
    FileRow *r = &b->files[idx];
    memset(r, 0, sizeof(*r));
    copy_trunc(r->sid, sizeof(r->sid), sid);
    copy_trunc(r->path, sizeof(r->path), path);
    r->is_header = is_header_path(path) ? 1 : 0;
    r->tu_count = 1;
    idx_hash_insert(&b->file_ht, idx, r->path);
    return idx;
}

static uint32_t b_add_struct(Builder *b) {
    GROW(b->structs, b->nstructs, b->cap_structs);
    uint32_t i = b->nstructs++;
    memset(&b->structs[i], 0, sizeof(StructRow));
    b->structs[i].file_idx = INDEX_INVALID_IDX;
    return i;
}
static void b_index_struct(Builder *b, uint32_t si) {
    idx_hash_insert(&b->struct_ht, si, b->structs[si].name);
}
static uint32_t b_add_field(Builder *b) {
    GROW(b->fields, b->nfields, b->cap_fields);
    uint32_t i = b->nfields++;
    memset(&b->fields[i], 0, sizeof(FieldRow));
    if (i >= b->field_struct_cap) {
        uint32_t old_cap = b->field_struct_cap;
        b->field_struct_cap = b->field_struct_cap ? b->field_struct_cap * 2 : 64;
        b->field_struct = xrealloc(b->field_struct, b->field_struct_cap * sizeof(uint32_t));
        for (uint32_t k = old_cap; k < b->field_struct_cap; k++)
            b->field_struct[k] = INDEX_INVALID_IDX;
    }
    return i;
}
static void b_index_field(Builder *b, uint32_t fi, uint32_t struct_idx) {
    b->field_struct[fi] = struct_idx;
    idx_hash_insert(&b->field_ht, fi, b->fields[fi].name);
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
static void b_index_func(Builder *b, uint32_t fi) {
    idx_hash_insert(&b->func_ht, fi, b->funcs[fi].name);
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
    uint32_t best = INDEX_INVALID_IDX;
    for (uint32_t i = idx_hash_head(&b->struct_ht, name); i != INDEX_INVALID_IDX; i = b->struct_ht.next[i]) {
        if (b->structs[i].file_idx == file_idx && !strcmp(b->structs[i].name, name) && i < best)
            best = i;
    }
    return best;
}
static int cursor_is_static(CXCursor cur) {
    enum CXLinkageKind lk = clang_getCursorLinkage(cur);
    return lk == CXLinkage_Internal;
}

/* Find a function row by (name,file_idx,line); prefer definitions. */
static uint32_t find_func_at2(Builder *b, const char *name, uint32_t file_idx, uint32_t line, CXCursor cur) {
    uint32_t head = idx_hash_head(&b->func_ht, name);
    if (head == INDEX_INVALID_IDX) return INDEX_INVALID_IDX;

    if (!cursor_is_static(cur) && strcmp(name, "main") != 0) {
        CXString us = clang_getCursorUSR(clang_getCanonicalCursor(cur));
        const char *uss = clang_getCString(us);
        char usbuf[1024];
        copy_trunc(usbuf, sizeof(usbuf), uss ? uss : "");
        clang_disposeString(us);
        if (usbuf[0]) {
            uint32_t best = INDEX_INVALID_IDX;
            for (uint32_t i = head; i != INDEX_INVALID_IDX; i = b->func_ht.next[i]) {
                if (b->funcs[i].is_static) continue;
                if (strcmp(b->funcs[i].name, name)) continue;
                if (b->func_usr && i < b->func_usr_cap && b->func_usr[i] &&
                    !strcmp(b->func_usr[i], usbuf) && i < best)
                    best = i;
            }
            if (best != INDEX_INVALID_IDX) return best;
        }
    }
    uint32_t exact = INDEX_INVALID_IDX, same_file = INDEX_INVALID_IDX, ext_decl = INDEX_INVALID_IDX;
    for (uint32_t i = head; i != INDEX_INVALID_IDX; i = b->func_ht.next[i]) {
        FuncRow *f = &b->funcs[i];
        if (strcmp(f->name, name)) continue;
        if (f->file_idx == file_idx && f->line == line && i < exact) exact = i;
        if (f->file_idx == file_idx && i < same_file) same_file = i;
        if (!f->is_definition && !f->is_static && i < ext_decl) ext_decl = i;
    }
    if (exact != INDEX_INVALID_IDX) return exact;
    if (same_file != INDEX_INVALID_IDX) return same_file;
    return ext_decl;
}
static uint32_t find_func_by_name(Builder *b, const char *name) {
    uint32_t best_def = INDEX_INVALID_IDX, best_any = INDEX_INVALID_IDX;
    for (uint32_t i = idx_hash_head(&b->func_ht, name); i != INDEX_INVALID_IDX; i = b->func_ht.next[i]) {
        if (strcmp(b->funcs[i].name, name)) continue;
        if (b->funcs[i].is_definition && i < best_def) best_def = i;
        if (i < best_any) best_any = i;
    }
    return best_def != INDEX_INVALID_IDX ? best_def : best_any;
}

static void builder_free(Builder *b) {
    if (!b) return;
    if (b->func_usr) {
        for (uint32_t i = 0; i < b->func_usr_cap; i++) free(b->func_usr[i]);
        free(b->func_usr);
    }
    free(b->field_struct);
    idx_hash_free(&b->file_ht);
    idx_hash_free(&b->struct_ht);
    idx_hash_free(&b->func_ht);
    idx_hash_free(&b->field_ht);
    free(b->files);
    free(b->structs);
    free(b->fields);
    free(b->funcs);
    free(b->edges);
    free(b->sources);
    free(b->clusters);
    memset(b, 0, sizeof(*b));
}

/* Deterministically merge a single-TU Builder `src` into `dst`, remapping all indices. */
static void builder_merge(Builder *dst, const Builder *src) {
    if (!src || (src->nfiles == 0 && src->nstructs == 0 && src->nfuncs == 0 && src->nedges == 0))
        return;

    uint32_t *file_map   = src->nfiles   ? xmalloc(src->nfiles   * sizeof(uint32_t)) : NULL;
    uint32_t *struct_map = src->nstructs ? xmalloc(src->nstructs * sizeof(uint32_t)) : NULL;
    uint32_t *field_map  = src->nfields  ? xmalloc(src->nfields  * sizeof(uint32_t)) : NULL;
    uint32_t *func_map   = src->nfuncs   ? xmalloc(src->nfuncs   * sizeof(uint32_t)) : NULL;
    for (uint32_t i = 0; i < src->nfields; i++) field_map[i] = INDEX_INVALID_IDX;

    /* 1. Files */
    for (uint32_t i = 0; i < src->nfiles; i++) {
        uint32_t df = b_add_file(dst, src->files[i].sid, src->files[i].path);
        if (src->files[i].is_header) dst->files[df].is_header = 1;
        file_map[i] = df;
    }

    /* 2. Structs & Fields */
    for (uint32_t s = 0; s < src->nstructs; s++) {
        const StructRow *sr = &src->structs[s];
        uint32_t df = (sr->file_idx < src->nfiles) ? file_map[sr->file_idx] : INDEX_INVALID_IDX;
        uint32_t ds = find_struct(dst, sr->name, df);
        if (ds == INDEX_INVALID_IDX) {
            ds = b_add_struct(dst);
            dst->structs[ds] = *sr;
            dst->structs[ds].file_idx = df;
            b_index_struct(dst, ds);
            dst->structs[ds].field_start = dst->nfields;
            dst->structs[ds].field_count = 0;
            for (uint32_t k = 0; k < sr->field_count; k++) {
                uint32_t old_fi = sr->field_start + k;
                if (old_fi >= src->nfields) break;
                uint32_t new_fi = b_add_field(dst);
                dst->fields[new_fi] = src->fields[old_fi];
                b_index_field(dst, new_fi, ds);
                field_map[old_fi] = new_fi;
                dst->structs[ds].field_count++;
            }
        } else {
            if (dst->structs[ds].field_count == 0 && sr->field_count > 0) {
                dst->structs[ds].size_bytes  = sr->size_bytes;
                dst->structs[ds].align_bytes = sr->align_bytes;
                dst->structs[ds].line        = sr->line;
                dst->structs[ds].col         = sr->col;
                dst->structs[ds].is_public   = sr->is_public;
                copy_trunc(dst->structs[ds].file_sid, sizeof(dst->structs[ds].file_sid), sr->file_sid);
                dst->structs[ds].field_start = dst->nfields;
                dst->structs[ds].field_count = 0;
                for (uint32_t k = 0; k < sr->field_count; k++) {
                    uint32_t old_fi = sr->field_start + k;
                    if (old_fi >= src->nfields) break;
                    uint32_t new_fi = b_add_field(dst);
                    dst->fields[new_fi] = src->fields[old_fi];
                    b_index_field(dst, new_fi, ds);
                    field_map[old_fi] = new_fi;
                    dst->structs[ds].field_count++;
                }
            } else {
                uint32_t dstart = dst->structs[ds].field_start;
                uint32_t dcnt   = dst->structs[ds].field_count;
                for (uint32_t k = 0; k < sr->field_count; k++) {
                    uint32_t old_fi = sr->field_start + k;
                    if (old_fi >= src->nfields) break;
                    const char *fnm = src->fields[old_fi].name;
                    for (uint32_t j = 0; j < dcnt; j++) {
                        if (!strcmp(dst->fields[dstart + j].name, fnm)) {
                            field_map[old_fi] = dstart + j;
                            break;
                        }
                    }
                }
            }
        }
        struct_map[s] = ds;
    }

    /* 3. Functions & USRs (O(1) bucket scan matching find_func_at2 semantics) */
    for (uint32_t f = 0; f < src->nfuncs; f++) {
        const FuncRow *sf = &src->funcs[f];
        const char *susr = (src->func_usr && f < src->func_usr_cap && src->func_usr[f]) ? src->func_usr[f] : "";
        uint32_t df = (sf->file_idx < src->nfiles) ? file_map[sf->file_idx] : INDEX_INVALID_IDX;
        uint32_t best_usr = INDEX_INVALID_IDX, best_exact = INDEX_INVALID_IDX;
        uint32_t best_file = INDEX_INVALID_IDX, best_ext = INDEX_INVALID_IDX;
        int can_merge_ext = (!sf->is_static && strcmp(sf->name, "main") != 0);

        for (uint32_t i = idx_hash_head(&dst->func_ht, sf->name); i != INDEX_INVALID_IDX; i = dst->func_ht.next[i]) {
            const FuncRow *df_cand = &dst->funcs[i];
            if (strcmp(df_cand->name, sf->name)) continue;
            if (can_merge_ext && susr[0] && !df_cand->is_static &&
                dst->func_usr && i < dst->func_usr_cap && dst->func_usr[i] &&
                !strcmp(dst->func_usr[i], susr) && i < best_usr)
                best_usr = i;
            if (df_cand->file_idx == df && df_cand->line == sf->line && i < best_exact)
                best_exact = i;
            if (df_cand->file_idx == df && i < best_file)
                best_file = i;
            if (can_merge_ext && !df_cand->is_static &&
                (!df_cand->is_definition || !sf->is_definition) && i < best_ext)
                best_ext = i;
        }
        uint32_t existing = (best_usr   != INDEX_INVALID_IDX) ? best_usr
                          : (best_exact != INDEX_INVALID_IDX) ? best_exact
                          : (best_file  != INDEX_INVALID_IDX) ? best_file
                          : best_ext;

        if (existing == INDEX_INVALID_IDX) {
            uint32_t nf = b_add_func(dst);
            dst->funcs[nf] = *sf;
            dst->funcs[nf].file_idx = df;
            dst->funcs[nf].src_start = 0;
            dst->funcs[nf].src_count = 0;
            if (susr[0]) dst->func_usr[nf] = xstrdup(susr);
            b_index_func(dst, nf);
            existing = nf;
        } else {
            FuncRow *df_row = &dst->funcs[existing];
            if (susr[0] && (!dst->func_usr[existing] || !dst->func_usr[existing][0])) {
                free(dst->func_usr[existing]);
                dst->func_usr[existing] = xstrdup(susr);
            }
            if (sf->is_definition && !df_row->is_definition) {
                df_row->is_definition = 1;
                df_row->file_idx = df;
                df_row->line = sf->line;
                df_row->col  = sf->col;
                df_row->end_line = sf->end_line;
                copy_trunc(df_row->file_sid, sizeof(df_row->file_sid), sf->file_sid);
                if (!df_row->signature[0] || strstr(df_row->signature, "*") == NULL) {
                    if (sf->signature[0])
                        copy_trunc(df_row->signature, sizeof(df_row->signature), sf->signature);
                }
            } else if (!df_row->signature[0] && sf->signature[0]) {
                copy_trunc(df_row->signature, sizeof(df_row->signature), sf->signature);
            }
        }
        func_map[f] = existing;
    }

    /* 4. Edges */
    for (uint32_t e = 0; e < src->nedges; e++) {
        EdgeRow er = src->edges[e];
        er.from_fn    = (er.from_fn    < src->nfuncs)   ? func_map[er.from_fn]     : INDEX_INVALID_IDX;
        er.to_fn      = (er.to_fn      < src->nfuncs)   ? func_map[er.to_fn]       : INDEX_INVALID_IDX;
        er.struct_idx = (er.struct_idx < src->nstructs) ? struct_map[er.struct_idx]: INDEX_INVALID_IDX;
        er.field_idx  = (er.field_idx  < src->nfields)  ? field_map[er.field_idx]  : INDEX_INVALID_IDX;
        b_add_edge_row(dst, &er);
    }

    /* 5. Source rows (per function, avoiding duplicates) */
    for (uint32_t f = 0; f < src->nfuncs; f++) {
        const FuncRow *sf = &src->funcs[f];
        if (sf->src_count == 0) continue;
        uint32_t df_idx = func_map[f];
        if (dst->funcs[df_idx].src_count > 0) continue;
        dst->funcs[df_idx].src_start = dst->nsrcs;
        uint32_t copied = 0;
        for (uint32_t k = 0; k < sf->src_count; k++) {
            uint32_t si = sf->src_start + k;
            if (si >= src->nsrcs) break;
            SourceRow sr = src->sources[si];
            sr.fn_idx = df_idx;
            b_add_source_row(dst, &sr);
            copied++;
        }
        dst->funcs[df_idx].src_count = copied;
    }

    free(file_map);
    free(struct_map);
    free(field_map);
    free(func_map);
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
        normalize_slashes(li->file);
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
        normalize_slashes(li->file);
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
    const McMappedLines *ml = read_file_lines_cached(fpath);
    if (!ml || sl == 0 || sl > ml->nlines) { clang_disposeString(fname); return xstrdup(""); }
    McLineView lv = ml->lines[sl - 1];
    size_t s_off = (scol > 0 && (size_t)(scol - 1) < lv.len) ? (size_t)(scol - 1) : 0;
    size_t e_off = (ecol > 0 && (size_t)(ecol - 1) <= lv.len && (size_t)(ecol - 1) >= s_off)
                   ? (size_t)(ecol - 1) : (size_t)lv.len;
    char *out = xstrndup(lv.ptr + s_off, e_off - s_off);
    /* Trim trailing whitespace. */
    size_t L2 = strlen(out);
    while (L2 > 0 && (out[L2-1] == ' ' || out[L2-1] == '\t' || out[L2-1] == '\r')) out[--L2] = '\0';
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
    snprintf(e.sid, sizeof(e.sid), "edge:fn:%.96s->%.96s:%.24s:%u",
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
        const McMappedLines *ml = f ? read_file_lines_cached(path) : NULL;
        ctx->cur_line_text[0] = '\0';
        if (ml && ln > 0 && ln <= ml->nlines) {
            McLineView lv = ml->lines[ln - 1];
            const char *p = lv.ptr;
            size_t len = lv.len;
            while (len > 0 && (*p == ' ' || *p == '\t')) { p++; len--; }
            while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t' || p[len - 1] == '\r')) len--;
            if (len >= sizeof(ctx->cur_line_text)) len = sizeof(ctx->cur_line_text) - 1;
            if (len > 0) memcpy(ctx->cur_line_text, p, len);
            ctx->cur_line_text[len] = '\0';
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
    CXFile last_skip_file;
    int    last_skip_val;
} AstCtx;

static int path_has_prefix(const char *path, const char *prefix, size_t n) {
#ifdef _WIN32
    if (_strnicmp(path, prefix, n) != 0) return 0;
#else
    if (strncmp(path, prefix, n) != 0) return 0;
#endif
    return path[n] == '/' || path[n] == '\0';
}

/* Relative-or-absolute display path for a canonical file path. */
static void make_rel(const char *src_root, const char *canon, char *out, size_t cap) {
    if (src_root && src_root[0]) {
        size_t n = strlen(src_root);
        if (path_has_prefix(canon, src_root, n) && canon[n] == '/') {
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
    if (strstr(path, "/lib/clang/") != NULL) return 1;
    if (strstr(path, "/clang/14.") != NULL) return 1;
    if (strstr(path, "/11.4.0/include/") != NULL) return 1;
    /* Compiler-versioned glibc: /usr/lib/gcc/x86_64-linux-gnu/11/include/... */
    if (!strncmp(path, "/usr/lib/gcc/", 13)) return 1;
    if (strstr(path, "/x86_64-linux-gnu/bits/") != NULL) return 1;
#ifdef _WIN32
    if (strstr(path, "/Windows Kits/") != NULL) return 1;
    if (strstr(path, "/Microsoft Visual Studio/") != NULL) return 1;
    if (strstr(path, "/mingw64/include/") != NULL || strstr(path, "/ucrt64/include/") != NULL) return 1;
#endif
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
        if (path_has_prefix(path, g_src_root, rl)) {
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
    if (clang_Location_isInSystemHeader(clang_getCursorLocation(cur))) return CXChildVisit_Continue;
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
        snprintf(sr->file_sid, sizeof(sr->file_sid), "file:%.*s", (int)sizeof(sr->file_sid) - 6, rel);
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
        b_index_struct(b, si);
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
        b_index_field(b, fi, fc->struct_idx);
        snprintf(fr->sid, sizeof(fr->sid), "field:%s.%.*s", sr->name,
                 (int)sizeof(fr->sid) - 8 - (int)strlen(sr->name), fb);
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

    if (clang_getCursorKind(cur) == CXCursor_CXXMethod) {
        if (strncmp(namebuf, "operator", 8) == 0) return;
        CXCursor sem_p = clang_getCursorSemanticParent(cur);
        CXString pns = clang_getCursorSpelling(sem_p);
        const char *pn = clang_getCString(pns);
        if (pn && pn[0]) {
            char qual[520];
            snprintf(qual, sizeof(qual), "%.200s::%s", pn, namebuf);
            copy_trunc(namebuf, sizeof(namebuf), qual);
        }
        clang_disposeString(pns);
    }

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
        b_index_func(b, fi);
        snprintf(fr->sid, sizeof(fr->sid), "fn:%.252s", namebuf);
        char rel[PATH_MAX];
        char *canon = canon_path(li.file, NULL);
        make_rel(ac->src_root, canon, rel, sizeof(rel));
        free(canon);
        snprintf(fr->file_sid, sizeof(fr->file_sid), "file:%.*s", (int)sizeof(fr->file_sid) - 6, rel);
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
            snprintf(fr->file_sid, sizeof(fr->file_sid), "file:%.*s", (int)sizeof(fr->file_sid) - 6, rel);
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

    /* Zero-alloc O(1) skip for system/vendored headers (STL / ImGui / SDL ASTs). */
    {
        CXSourceLocation loc = clang_getCursorLocation(cur);
        if (clang_Location_isInSystemHeader(loc)) return CXChildVisit_Continue;
        CXFile cf = NULL;
        clang_getSpellingLocation(loc, &cf, NULL, NULL, NULL);
        if (cf) {
            if (cf == ac->last_skip_file) {
                if (ac->last_skip_val) return CXChildVisit_Continue;
            } else {
                CXString fs = clang_getFileName(cf);
                const char *fp = clang_getCString(fs);
                int skip = (!fp || !fp[0] || is_system_path(fp) || is_vendored_path(fp));
                clang_disposeString(fs);
                ac->last_skip_file = cf;
                ac->last_skip_val = skip;
                if (skip) return CXChildVisit_Continue;
            }
        }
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
    case CXCursor_FunctionDecl:
    case CXCursor_CXXMethod: {
        int mainf = 0;
        {
            CXFile mf; unsigned l, c;
            clang_getSpellingLocation(clang_getCursorLocation(cur), &mf, &l, &c, NULL);
            mainf = (mf && mf == ac->main_file);
        }
        register_function(ac, cur, mainf);
        return CXChildVisit_Continue; /* body & local structs handled inside */
    }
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
        "  %s --dir <repo> --out <out.mcidx> [--cluster-resolution G] [--no-cluster]\n"
        "  %s <compile_commands.json> <out.mcidx> [--src-root DIR]\n"
        "  %s --files file.c [file.c...] --out <out.mcidx> [--src-root DIR] [--cluster-resolution G] [--no-cluster]\n",
        argv0, argv0, argv0);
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

static int cmp_wedge(const void *pa, const void *pb) {
    const WEdge *x = (const WEdge *)pa;
    const WEdge *y = (const WEdge *)pb;
    if (x->a != y->a) return (x->a < y->a) ? -1 : 1;
    if (x->b != y->b) return (x->b < y->b) ? -1 : 1;
    return 0;
}

/* Sort, deduplicate, and sum parallel undirected edges (a < b) in O(E log E) time and O(E) memory. */
static WEdge *coalesce_wedges(WEdge *raw, uint32_t nraw, uint32_t nn,
                              uint32_t *out_ne, double **out_deg, double *out_m2) {
    double *deg = (double *)calloc(nn ? nn : 1, sizeof(double));
    if (!deg) { fprintf(stderr, "introspect: out of memory\n"); exit(1); }
    double m2 = 0.0;
    uint32_t out = 0;
    if (nraw > 0) {
        qsort(raw, nraw, sizeof(WEdge), cmp_wedge);
        for (uint32_t i = 0; i < nraw; i++) {
            if (raw[i].w <= 0.0) continue;
            if (out > 0 && raw[out - 1].a == raw[i].a && raw[out - 1].b == raw[i].b) {
                raw[out - 1].w += raw[i].w;
            } else {
                raw[out++] = raw[i];
            }
        }
        for (uint32_t i = 0; i < out; i++) {
            deg[raw[i].a] += raw[i].w;
            deg[raw[i].b] += raw[i].w;
            m2 += 2.0 * raw[i].w;
        }
    }
    *out_ne = out;
    *out_deg = deg;
    *out_m2 = m2;
    return raw;
}

/* Build the aggregated weighted file graph from Builder edges (sparse O(E log E)). */
static WEdge *build_file_graph(Builder *b, uint32_t *out_nedges, double **out_deg, double *out_m2) {
    uint32_t nf = b->nfiles;
    uint32_t cap = b->nedges > 64 ? b->nedges : 64;
    uint32_t n = 0;
    WEdge *raw = xmalloc(sizeof(WEdge) * cap);
    for (uint32_t e = 0; e < b->nedges; e++) {
        EdgeRow *ed = &b->edges[e];
        uint32_t fa = file_of_row_func(b, ed->from_fn);
        uint32_t fb = INDEX_INVALID_IDX;
        if (ed->to_fn < b->nfuncs) fb = file_of_row_func(b, ed->to_fn);
        if (fb == INDEX_INVALID_IDX && ed->struct_idx < b->nstructs)
            fb = b->structs[ed->struct_idx].file_idx;
        if (fa >= nf || fb >= nf || fa == fb) continue;
        double w = edge_weight_kind(ed->kind);
        if (n >= cap) { cap *= 2; raw = xrealloc(raw, sizeof(WEdge) * cap); }
        raw[n].a = (fa < fb) ? fa : fb;
        raw[n].b = (fa < fb) ? fb : fa;
        raw[n].w = w;
        n++;
    }
    return coalesce_wedges(raw, n, nf, out_nedges, out_deg, out_m2);
}

/* One Louvain local-moving pass over `nn` nodes with weighted edges.
   comm[] in/out, com_deg[] = total weighted degree per community.
   Returns number of moves made. */
static int louvain_pass(int nn, WEdge *edges, uint32_t ne,
                        double *deg, double m2, double gamma,
                        int *comm, double *com_deg) {
    if (m2 <= 0 || nn <= 0 || ne == 0) return 0;

    /* Build O(ne) CSR adjacency list so each iteration is O(ne) instead of O(nn * deg * ne) */
    uint32_t *off = (uint32_t *)calloc((size_t)nn + 1, sizeof(uint32_t));
    for (uint32_t e = 0; e < ne; e++) {
        if ((int)edges[e].a < nn && (int)edges[e].b < nn && edges[e].a != edges[e].b) {
            off[edges[e].a + 1]++;
            off[edges[e].b + 1]++;
        }
    }
    for (int i = 0; i < nn; i++) off[i + 1] += off[i];
    uint32_t total_adj = off[nn];
    int *adj_to = (int *)xmalloc(sizeof(int) * (total_adj ? total_adj : 1));
    double *adj_w = (double *)xmalloc(sizeof(double) * (total_adj ? total_adj : 1));
    uint32_t *cur = (uint32_t *)xmalloc(sizeof(uint32_t) * nn);
    memcpy(cur, off, sizeof(uint32_t) * nn);
    for (uint32_t e = 0; e < ne; e++) {
        int a = (int)edges[e].a, b = (int)edges[e].b;
        if (a < nn && b < nn && a != b) {
            uint32_t pa = cur[a]++, pb = cur[b]++;
            adj_to[pa] = b; adj_w[pa] = edges[e].w;
            adj_to[pb] = a; adj_w[pb] = edges[e].w;
        }
    }
    free(cur);

    double *cw = (double *)calloc((size_t)nn, sizeof(double));
    int *touched = (int *)xmalloc(sizeof(int) * nn);

    int moves = 0;
    for (int iter = 0; iter < 60; iter++) {
        int moved_this_iter = 0;
        for (int u = 0; u < nn; u++) {
            uint32_t s0 = off[u], s1 = off[u + 1];
            if (s0 == s1) continue;
            int cu = comm[u];
            int nt = 0;
            for (uint32_t j = s0; j < s1; j++) {
                int c = comm[adj_to[j]];
                if (cw[c] == 0.0) touched[nt++] = c;
                cw[c] += adj_w[j];
            }
            double kin_cu = cw[cu];
            int best_c = cu;
            double best_gain = 0.0;
            for (int ti = 0; ti < nt; ti++) {
                int C = touched[ti];
                if (C != cu) {
                    double gain = (cw[C] - kin_cu)
                        - gamma * deg[u] * (com_deg[C] - (com_deg[cu] - deg[u])) / m2;
                    if (gain > best_gain + 1e-12) { best_gain = gain; best_c = C; }
                }
                cw[C] = 0.0;
            }
            if (best_c != cu && best_gain > 0) {
                com_deg[cu] -= deg[u];
                com_deg[best_c] += deg[u];
                comm[u] = best_c;
                moved_this_iter++;
                moves++;
            }
        }
        if (!moved_this_iter) break;
    }

    free(touched);
    free(cw);
    free(adj_w);
    free(adj_to);
    free(off);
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

        /* aggregate graph over ncom supernodes (sparse O(E log E)) */
        uint32_t ncap = cur_ne > 64 ? cur_ne : 64;
        uint32_t nraw = 0;
        WEdge *raw_n = xmalloc(sizeof(WEdge) * ncap);
        for (uint32_t e = 0; e < cur_ne; e++) {
            int ca = norm[cur_edges[e].a], cb = norm[cur_edges[e].b];
            if (ca == cb) continue;
            if (nraw >= ncap) { ncap *= 2; raw_n = xrealloc(raw_n, sizeof(WEdge) * ncap); }
            raw_n[nraw].a = (uint32_t)(ca < cb ? ca : cb);
            raw_n[nraw].b = (uint32_t)(ca < cb ? cb : ca);
            raw_n[nraw].w = cur_edges[e].w;
            nraw++;
        }
        uint32_t nne = 0;
        double *ndeg = NULL, nm2 = 0.0;
        WEdge *nedges = coalesce_wedges(raw_n, nraw, (uint32_t)ncom, &nne, &ndeg, &nm2);
        free(norm);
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
            char tmp[256]; snprintf(tmp, sizeof(tmp), "%.*s", (int)sizeof(tmp) - 1, nm);
            char *dot = strrchr(tmp, '.');
            if (dot && dot != tmp) *dot = '\0';
            snprintf(r->name, sizeof(r->name), "%.*s", (int)sizeof(r->name) - 1, tmp);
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

/* ------------------------------------------------------------------ */
/* Incremental per-TU binary cache (.managerc_tucache/<hash>.tucache)  */
/* ------------------------------------------------------------------ */

#define TUCACHE_MAGIC 0x4D435455u /* "MCTU" */
#define TUCACHE_VER   1u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t ndeps;
    uint32_t nfiles;
    uint32_t nstructs;
    uint32_t nfields;
    uint32_t nfuncs;
    uint32_t nedges;
    uint32_t nsrcs;
    uint32_t usr_blob_bytes;
} TuCacheHeader;

typedef struct {
    int64_t  mtime_sec;
    int64_t  mtime_nsec;
    int64_t  size;
    uint32_t path_len;
} TuCacheDepRec;

typedef struct {
    char **paths;
    uint32_t n, cap;
} DepList;

static void dep_list_add(DepList *dl, const char *path) {
    if (!path || !path[0]) return;
    for (uint32_t i = 0; i < dl->n; i++) {
        if (!strcmp(dl->paths[i], path)) return;
    }
    if (dl->n >= dl->cap) {
        dl->cap = dl->cap ? dl->cap * 2 : 64;
        dl->paths = xrealloc(dl->paths, dl->cap * sizeof(char *));
    }
    dl->paths[dl->n++] = xstrdup(path);
}

static void dep_list_free(DepList *dl) {
    for (uint32_t i = 0; i < dl->n; i++) free(dl->paths[i]);
    free(dl->paths);
    dl->paths = NULL; dl->n = dl->cap = 0;
}

static void collect_inclusion_cb(CXFile included_file, CXSourceLocation *inc_stack,
                                 unsigned include_len, CXClientData client_data) {
    (void)inc_stack; (void)include_len;
    if (!included_file) return;
    DepList *dl = (DepList *)client_data;
    CXString fn = clang_getFileName(included_file);
    const char *s = clang_getCString(fn);
    if (s && s[0]) dep_list_add(dl, s);
    clang_disposeString(fn);
}

static uint64_t fnv1a64_bytes(uint64_t h, const void *data, size_t len) {
    const unsigned char *p = (const unsigned char *)data;
    for (size_t i = 0; i < len; i++) { h ^= p[i]; h *= 1099511628211ULL; }
    return h;
}
static uint64_t fnv1a64_str(uint64_t h, const char *s) {
    if (!s) s = "";
    h = fnv1a64_bytes(h, s, strlen(s) + 1);
    return h;
}

static void tucache_path_for(const char *cache_dir, const char *src_root,
                             const char *canon, const char *const *argv, uint32_t nargs,
                             char *out, size_t cap) {
    uint64_t h = 14695981039346656037ULL;
    uint32_t ver = TUCACHE_VER;
    h = fnv1a64_bytes(h, &ver, sizeof(ver));
    h = fnv1a64_str(h, src_root ? src_root : "");
    h = fnv1a64_str(h, canon ? canon : "");
    for (uint32_t i = 0; i < nargs; i++) h = fnv1a64_str(h, argv[i]);
    snprintf(out, cap, "%s/%016llx.tucache", cache_dir, (unsigned long long)h);
}

static int tucache_load(const char *cache_path, Builder *out_b) {
    McMappedFile mf;
    if (!mc_mmap_open(cache_path, &mf)) return 0;
    if (mf.size < sizeof(TuCacheHeader)) { mc_mmap_close(&mf); return 0; }

    const char *p = mf.data;
    const char *end = mf.data + mf.size;
    TuCacheHeader hdr;
    memcpy(&hdr, p, sizeof(hdr));
    p += sizeof(hdr);
    if (hdr.magic != TUCACHE_MAGIC || hdr.version != TUCACHE_VER) {
        mc_mmap_close(&mf);
        return 0;
    }

    /* Validate main file + all included header dependencies */
    for (uint32_t i = 0; i < hdr.ndeps; i++) {
        if ((size_t)(end - p) < sizeof(TuCacheDepRec)) { mc_mmap_close(&mf); return 0; }
        TuCacheDepRec rec;
        memcpy(&rec, p, sizeof(rec));
        p += sizeof(rec);
        if (rec.path_len == 0 || rec.path_len >= PATH_MAX || (size_t)(end - p) < rec.path_len) {
            mc_mmap_close(&mf);
            return 0;
        }
        char dpath[PATH_MAX];
        memcpy(dpath, p, rec.path_len);
        dpath[rec.path_len] = '\0';
        p += rec.path_len;

        struct stat st;
        int64_t m_sec = 0, m_nsec = 0;
        if (stat(dpath, &st) != 0) {
            mc_mmap_close(&mf);
            return 0;
        }
        stat_mtime_parts(&st, &m_sec, &m_nsec);
        if ((int64_t)st.st_size != rec.size ||
            m_sec != rec.mtime_sec ||
            m_nsec != rec.mtime_nsec) {
            mc_mmap_close(&mf);
            return 0;
        }
    }

    size_t sz_files   = (size_t)hdr.nfiles   * sizeof(FileRow);
    size_t sz_structs = (size_t)hdr.nstructs * sizeof(StructRow);
    size_t sz_fields  = (size_t)hdr.nfields  * sizeof(FieldRow);
    size_t sz_funcs   = (size_t)hdr.nfuncs   * sizeof(FuncRow);
    size_t sz_edges   = (size_t)hdr.nedges   * sizeof(EdgeRow);
    size_t sz_srcs    = (size_t)hdr.nsrcs    * sizeof(SourceRow);
    size_t need = sz_files + sz_structs + sz_fields + sz_funcs + sz_edges + sz_srcs + hdr.usr_blob_bytes;
    if ((size_t)(end - p) != need) { mc_mmap_close(&mf); return 0; }

    memset(out_b, 0, sizeof(*out_b));
    if (hdr.nfiles)   { out_b->files   = xmalloc(sz_files);   memcpy(out_b->files,   p, sz_files);   out_b->nfiles   = out_b->cap_files   = hdr.nfiles;   p += sz_files; }
    if (hdr.nstructs) { out_b->structs = xmalloc(sz_structs); memcpy(out_b->structs, p, sz_structs); out_b->nstructs = out_b->cap_structs = hdr.nstructs; p += sz_structs; }
    if (hdr.nfields)  { out_b->fields  = xmalloc(sz_fields);  memcpy(out_b->fields,  p, sz_fields);  out_b->nfields  = out_b->cap_fields  = hdr.nfields;  p += sz_fields; }
    if (hdr.nfuncs)   { out_b->funcs   = xmalloc(sz_funcs);   memcpy(out_b->funcs,   p, sz_funcs);   out_b->nfuncs   = out_b->cap_funcs   = hdr.nfuncs;   p += sz_funcs; }
    if (hdr.nedges)   { out_b->edges   = xmalloc(sz_edges);   memcpy(out_b->edges,   p, sz_edges);   out_b->nedges   = out_b->cap_edges   = hdr.nedges;   p += sz_edges; }
    if (hdr.nsrcs)    { out_b->sources = xmalloc(sz_srcs);    memcpy(out_b->sources, p, sz_srcs);    out_b->nsrcs    = out_b->cap_srcs    = hdr.nsrcs;    p += sz_srcs; }

    if (hdr.nfuncs) {
        out_b->func_usr = xmalloc(hdr.nfuncs * sizeof(char *));
        out_b->func_usr_cap = hdr.nfuncs;
        const char *up = p;
        const char *uend = p + hdr.usr_blob_bytes;
        for (uint32_t i = 0; i < hdr.nfuncs; i++) {
            if (up >= uend) { out_b->func_usr[i] = NULL; continue; }
            const char *nul = (const char *)memchr(up, '\0', (size_t)(uend - up));
            size_t ulen = nul ? (size_t)(nul - up) : (size_t)(uend - up);
            out_b->func_usr[i] = ulen ? xstrndup(up, ulen) : NULL;
            up = nul ? (nul + 1) : uend;
        }
    }

    mc_mmap_close(&mf);
    return 1;
}

static void tucache_save(const char *cache_path, uint32_t job_idx,
                         const DepList *deps, const Builder *b) {
    if (!cache_path || !cache_path[0]) return;
    char tmp_path[PATH_MAX + 48];
#ifdef _WIN32
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%lu.%u", cache_path, (unsigned long)GetCurrentProcessId(), job_idx);
#else
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%ld.%u", cache_path, (long)getpid(), job_idx);
#endif
    FILE *f = fopen(tmp_path, "wb");
    if (!f) return;

    uint32_t usr_bytes = 0;
    for (uint32_t i = 0; i < b->nfuncs; i++) {
        const char *u = (b->func_usr && i < b->func_usr_cap && b->func_usr[i]) ? b->func_usr[i] : "";
        usr_bytes += (uint32_t)strlen(u) + 1u;
    }

    /* Filter deps to those that stat() cleanly */
    TuCacheDepRec *recs = deps->n ? xmalloc(deps->n * sizeof(TuCacheDepRec)) : NULL;
    uint32_t *valid_idx = deps->n ? xmalloc(deps->n * sizeof(uint32_t)) : NULL;
    uint32_t nvalid = 0;
    for (uint32_t i = 0; i < deps->n; i++) {
        struct stat st;
        if (stat(deps->paths[i], &st) != 0) continue;
        stat_mtime_parts(&st, &recs[nvalid].mtime_sec, &recs[nvalid].mtime_nsec);
        recs[nvalid].size       = (int64_t)st.st_size;
        recs[nvalid].path_len   = (uint32_t)strlen(deps->paths[i]);
        valid_idx[nvalid] = i;
        nvalid++;
    }

    TuCacheHeader hdr;
    hdr.magic          = TUCACHE_MAGIC;
    hdr.version        = TUCACHE_VER;
    hdr.ndeps          = nvalid;
    hdr.nfiles         = b->nfiles;
    hdr.nstructs       = b->nstructs;
    hdr.nfields        = b->nfields;
    hdr.nfuncs         = b->nfuncs;
    hdr.nedges         = b->nedges;
    hdr.nsrcs          = b->nsrcs;
    hdr.usr_blob_bytes = usr_bytes;

    int ok = (fwrite(&hdr, sizeof(hdr), 1, f) == 1);
    for (uint32_t i = 0; ok && i < nvalid; i++) {
        ok = (fwrite(&recs[i], sizeof(TuCacheDepRec), 1, f) == 1) &&
             (fwrite(deps->paths[valid_idx[i]], 1, recs[i].path_len, f) == recs[i].path_len);
    }
    if (ok && b->nfiles)   ok = (fwrite(b->files,   sizeof(FileRow),   b->nfiles,   f) == b->nfiles);
    if (ok && b->nstructs) ok = (fwrite(b->structs, sizeof(StructRow), b->nstructs, f) == b->nstructs);
    if (ok && b->nfields)  ok = (fwrite(b->fields,  sizeof(FieldRow),  b->nfields,  f) == b->nfields);
    if (ok && b->nfuncs)   ok = (fwrite(b->funcs,   sizeof(FuncRow),   b->nfuncs,   f) == b->nfuncs);
    if (ok && b->nedges)   ok = (fwrite(b->edges,   sizeof(EdgeRow),   b->nedges,   f) == b->nedges);
    if (ok && b->nsrcs)    ok = (fwrite(b->sources, sizeof(SourceRow), b->nsrcs,    f) == b->nsrcs);
    for (uint32_t i = 0; ok && i < b->nfuncs; i++) {
        const char *u = (b->func_usr && i < b->func_usr_cap && b->func_usr[i]) ? b->func_usr[i] : "";
        size_t len = strlen(u) + 1;
        ok = (fwrite(u, 1, len, f) == len);
    }
    fclose(f);
    free(recs);
    free(valid_idx);
#ifdef _WIN32
    if (ok) {
        if (!MoveFileExA(tmp_path, cache_path, MOVEFILE_REPLACE_EXISTING)) DeleteFileA(tmp_path);
    } else {
        DeleteFileA(tmp_path);
    }
#else
    if (ok) rename(tmp_path, cache_path);
    else    unlink(tmp_path);
#endif
}

typedef struct {
    char *canon;
    char **fargs;
    const char **clang_argv;
    uint32_t nf_args;
    Builder local_b;
    int ok;
    int cache_hit;
    int parse_err;
} ParseJob;

typedef struct {
    ParseJob *jobs;
    uint32_t njobs;
    uint32_t next_job;
    uint32_t done_jobs;
    const char *src_root;
    const char *cache_dir;
    int use_cache;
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
        char cpath[PATH_MAX];
        cpath[0] = '\0';
        if (pool->use_cache && pool->cache_dir && pool->cache_dir[0]) {
            tucache_path_for(pool->cache_dir, pool->src_root, job->canon,
                             job->clang_argv, job->nf_args, cpath, sizeof(cpath));
            if (tucache_load(cpath, &job->local_b)) {
                job->ok = 1;
                job->cache_hit = 1;
            }
        }

        if (!job->cache_hit) {
            CXIndex cx_index = clang_createIndex(0, 0);
            CXTranslationUnit tu = NULL;
            enum CXErrorCode pec = clang_parseTranslationUnit2(
                cx_index, job->canon, job->clang_argv, (int)job->nf_args, NULL, 0,
                CXTranslationUnit_None, &tu);
            job->parse_err = (int)pec;

            if (tu) {
                AstCtx ac; memset(&ac, 0, sizeof(ac));
                ac.b = &job->local_b;
                ac.src_root = pool->src_root ? pool->src_root : "";
                ac.main_file = clang_getFile(tu, job->canon);
                ac.tu_cursor = clang_getTranslationUnitCursor(tu);
                clang_visitChildren(ac.tu_cursor, decl_visitor, &ac);
                job->ok = 1;

                if (cpath[0]) {
                    DepList deps = {0};
                    dep_list_add(&deps, job->canon);
                    clang_getInclusions(tu, collect_inclusion_cb, &deps);
                    tucache_save(cpath, ji, &deps, &job->local_b);
                    dep_list_free(&deps);
                }

                clang_disposeTranslationUnit(tu);
            }
            if (cx_index) clang_disposeIndex(cx_index);
        }

        pthread_mutex_lock(&pool->mu);
        pool->done_jobs++;
        printf("introspect: progress %u/%u\n", pool->done_jobs, pool->njobs);
        fflush(stdout);
        pthread_mutex_unlock(&pool->mu);
#ifdef MC_COZ
        COZ_PROGRESS_NAMED("tu");
#endif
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
    b_index_struct(b, si);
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
    b_index_field(b, fi, struct_idx);
    return fi;
}

static uint32_t ir_add_func_cb(void *ctx, const char *name, uint32_t file_idx,
                               const char *file_sid, uint32_t line, uint32_t end_line,
                               const char *signature, int is_public, int is_static) {
    Builder *b = (Builder *)ctx;
    for (uint32_t i = idx_hash_head(&b->func_ht, name); i != INDEX_INVALID_IDX; i = b->func_ht.next[i]) {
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
    b_index_func(b, fi);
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
    uint32_t best_fi = INDEX_INVALID_IDX;
    for (uint32_t fi = idx_hash_head(&b->field_ht, field_name); fi != INDEX_INVALID_IDX; fi = b->field_ht.next[fi]) {
        if (!strcmp(b->fields[fi].name, field_name) && fi < best_fi) best_fi = fi;
    }
    if (best_fi != INDEX_INVALID_IDX && b->field_struct && best_fi < b->field_struct_cap &&
        b->field_struct[best_fi] < b->nstructs) {
        *out_struct_idx = b->field_struct[best_fi];
        *out_field_idx = best_fi;
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Native recursive directory scanner for `--dir <repo>` mode          */
/* ------------------------------------------------------------------ */

typedef struct {
    char   **items;
    uint32_t count;
    uint32_t cap;
} StrVec;

static void sv_push(StrVec *v, char *owned_str) {
    if (v->count >= v->cap) {
        v->cap = v->cap ? v->cap * 2 : 64;
        v->items = xrealloc(v->items, v->cap * sizeof(char *));
    }
    v->items[v->count++] = owned_str;
}

static void sv_free(StrVec *v) {
    for (uint32_t i = 0; i < v->count; i++) free(v->items[i]);
    free(v->items);
    memset(v, 0, sizeof(*v));
}

static int path_is_dir(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int path_is_reg(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static void scan_dir_rec(const char *dir, int depth, int is_unity, int has_src,
                         StrVec *srcs, StrVec *hdrs, int *has_c_like) {
    if (depth > 48) return;
#ifdef _WIN32
    char pat[PATH_MAX];
    snprintf(pat, sizeof(pat), "%s/*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE fh = FindFirstFileA(pat, &fd);
    if (fh == INVALID_HANDLE_VALUE) return;
    do {
        const char *nm = fd.cFileName;
        if (nm[0] == '.' && (nm[1] == '\0' || (nm[1] == '.' && nm[2] == '\0'))) continue;
        char full[PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", dir, nm);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!mc_skip_scan_dir(nm, is_unity, has_src))
                scan_dir_rec(full, depth + 1, is_unity, has_src, srcs, hdrs, has_c_like);
        } else {
            int cls = mc_classify_src_ext(nm);
            if (cls == 1) { *has_c_like = 1; sv_push(srcs, xstrdup(full)); }
            else if (cls == 2) { sv_push(srcs, xstrdup(full)); }
            else if (cls == 3) { sv_push(hdrs, xstrdup(full)); }
        }
    } while (FindNextFileA(fh, &fd));
    FindClose(fh);
#else
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        const char *nm = ent->d_name;
        if (nm[0] == '.' && (nm[1] == '\0' || (nm[1] == '.' && nm[2] == '\0'))) continue;
        char full[PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", dir, nm);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!mc_skip_scan_dir(nm, is_unity, has_src))
                scan_dir_rec(full, depth + 1, is_unity, has_src, srcs, hdrs, has_c_like);
        } else if (S_ISREG(st.st_mode)) {
            int cls = mc_classify_src_ext(nm);
            if (cls == 1) { *has_c_like = 1; sv_push(srcs, xstrdup(full)); }
            else if (cls == 2) { sv_push(srcs, xstrdup(full)); }
            else if (cls == 3) { sv_push(hdrs, xstrdup(full)); }
        }
    }
    closedir(d);
#endif
}

static char *alloc_join2(const char *a, const char *b) {
    size_t na = strlen(a), nb = strlen(b);
    char *out = xmalloc(na + 1 + nb + 1);
    memcpy(out, a, na);
    out[na] = '/';
    memcpy(out + na + 1, b, nb + 1);
    return out;
}

static char *alloc_inc_flag(const char *p) {
    size_t n = strlen(p);
    char *out = xmalloc(2 + n + 1);
    out[0] = '-'; out[1] = 'I';
    memcpy(out + 2, p, n + 1);
    return out;
}

static void collect_c_include_dirs(const char *root, int is_unity, int has_src, StrVec *incs) {
    sv_push(incs, alloc_inc_flag(root));
#ifdef _WIN32
    char *pat = alloc_join2(root, "*");
    WIN32_FIND_DATAA fd;
    HANDLE fh = FindFirstFileA(pat, &fd);
    free(pat);
    if (fh != INVALID_HANDLE_VALUE) {
        do {
            if (incs->count >= 60) break;
            const char *nm = fd.cFileName;
            if (nm[0] == '.' && (nm[1] == '\0' || (nm[1] == '.' && nm[2] == '\0'))) continue;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (mc_skip_scan_dir(nm, is_unity, has_src)) continue;
            char *sub = alloc_join2(root, nm);
            sv_push(incs, alloc_inc_flag(sub));
            if (!strcmp(nm, "third_party") || !strcmp(nm, "src")) {
                char *spat = alloc_join2(sub, "*");
                WIN32_FIND_DATAA sfd;
                HANDLE sfh = FindFirstFileA(spat, &sfd);
                free(spat);
                if (sfh != INVALID_HANDLE_VALUE) {
                    do {
                        if (incs->count >= 60) break;
                        const char *snm = sfd.cFileName;
                        if (snm[0] == '.' && (snm[1] == '\0' || (snm[1] == '.' && snm[2] == '\0'))) continue;
                        if (!(sfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
                        char *ssub = alloc_join2(sub, snm);
                        sv_push(incs, alloc_inc_flag(ssub));
                        char *bkd = alloc_join2(ssub, "backends");
                        if (incs->count < 60 && path_is_dir(bkd))
                            sv_push(incs, alloc_inc_flag(bkd));
                        free(bkd);
                        free(ssub);
                    } while (FindNextFileA(sfh, &sfd));
                    FindClose(sfh);
                }
            }
            free(sub);
        } while (FindNextFileA(fh, &fd));
        FindClose(fh);
    }
#else
    DIR *d = opendir(root);
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL && incs->count < 60) {
            const char *nm = ent->d_name;
            if (nm[0] == '.' && (nm[1] == '\0' || (nm[1] == '.' && nm[2] == '\0'))) continue;
            char *sub = alloc_join2(root, nm);
            if (!path_is_dir(sub) || mc_skip_scan_dir(nm, is_unity, has_src)) { free(sub); continue; }
            sv_push(incs, alloc_inc_flag(sub));
            if (!strcmp(nm, "third_party") || !strcmp(nm, "src")) {
                DIR *sd = opendir(sub);
                if (sd) {
                    struct dirent *sent;
                    while ((sent = readdir(sd)) != NULL && incs->count < 60) {
                        const char *snm = sent->d_name;
                        if (snm[0] == '.' && (snm[1] == '\0' || (snm[1] == '.' && snm[2] == '\0'))) continue;
                        char *ssub = alloc_join2(sub, snm);
                        if (!path_is_dir(ssub)) { free(ssub); continue; }
                        sv_push(incs, alloc_inc_flag(ssub));
                        char *bkd = alloc_join2(ssub, "backends");
                        if (incs->count < 60 && path_is_dir(bkd))
                            sv_push(incs, alloc_inc_flag(bkd));
                        free(bkd);
                        free(ssub);
                    }
                    closedir(sd);
                }
            }
            free(sub);
        }
        closedir(d);
    }
    if (path_is_dir("/usr/include/SDL2")) sv_push(incs, xstrdup("-I/usr/include/SDL2"));
#endif
}

static int cmp_str_ptr(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* Simple string-set for O(1) path deduplication */
typedef struct {
    const char **slots;
    uint32_t     mask;
    uint32_t     count;
} StrSet;

static int strset_add(StrSet *ss, const char *s) {
    if (ss->mask == 0 || (ss->count + 1) * 10 >= (ss->mask + 1) * 7) {
        uint32_t ncap = ss->mask ? (ss->mask + 1) * 2 : 128;
        const char **ns = calloc(ncap, sizeof(const char *));
        if (!ns) return 0;
        uint32_t nmask = ncap - 1;
        if (ss->slots) {
            for (uint32_t i = 0; i <= ss->mask; i++) {
                if (!ss->slots[i]) continue;
                uint32_t p = str_hash32(ss->slots[i]) & nmask;
                while (ns[p]) p = (p + 1) & nmask;
                ns[p] = ss->slots[i];
            }
            free(ss->slots);
        }
        ss->slots = ns;
        ss->mask = nmask;
    }
    uint32_t p = str_hash32(s) & ss->mask;
    while (ss->slots[p]) {
        if (!strcmp(ss->slots[p], s)) return 0; /* already present */
        p = (p + 1) & ss->mask;
    }
    ss->slots[p] = s;
    ss->count++;
    return 1;
}

int mc_introspect_main(int argc, char **argv) {
    mc_diag_install("introspect");
    const char *cc_path = NULL;
    const char *out_path = NULL;
    const char *src_root = NULL;
    const char *files_from = NULL;
    const char *scan_dir = NULL;
    double cluster_gamma = 0; /* 0 = auto (sweep below) */
    int do_cluster = 1;
    char **file_list = NULL; uint32_t nfiles_list = 0;
    StrVec owned_files = {0};
    StrVec owned_incs  = {0};
    char *owned_scan_root = NULL;
    char cc_auto_buf[PATH_MAX] = {0};
    const char *extra_inc[64]; uint32_t nextra_inc = 0;

    const char *pos[16]; int npos = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--files")) {
            file_list = argv + i + 1;
            int j = i + 1;
            while (j < argc && strncmp(argv[j], "--", 2) != 0) j++;
            nfiles_list = (uint32_t)(j - (i + 1));
            i = j - 1;
        } else if (!strcmp(argv[i], "--files-from")) {
            if (i + 1 >= argc) { usage(argv[0]); return 2; }
            files_from = argv[++i];
        } else if (!strcmp(argv[i], "--dir")) {
            if (i + 1 >= argc) { usage(argv[0]); return 2; }
            scan_dir = argv[++i];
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

    if (scan_dir) {
        char *cdir = canon_path(scan_dir, NULL);
        size_t clen = strlen(cdir);
        while (clen > 1 && cdir[clen - 1] == '/') cdir[--clen] = '\0';
        if (!src_root || !src_root[0]) { owned_scan_root = cdir; src_root = cdir; }
        char cc1[PATH_MAX], cc2[PATH_MAX];
        snprintf(cc1, sizeof(cc1), "%s/compile_commands.json", cdir);
        snprintf(cc2, sizeof(cc2), "%s/build/compile_commands.json", cdir);
        if (path_is_reg(cc1)) {
            copy_trunc(cc_auto_buf, sizeof(cc_auto_buf), cc1);
            cc_path = cc_auto_buf;
        } else if (path_is_reg(cc2)) {
            copy_trunc(cc_auto_buf, sizeof(cc_auto_buf), cc2);
            cc_path = cc_auto_buf;
        } else {
            char probe_assets[PATH_MAX], probe_src[PATH_MAX];
            snprintf(probe_assets, sizeof(probe_assets), "%s/Assets", cdir);
            snprintf(probe_src,    sizeof(probe_src),    "%s/src",    cdir);
            int is_unity = path_is_dir(probe_assets);
            int has_src  = path_is_dir(probe_src);
            StrVec hdrs = {0};
            int has_c_like = 0;
            scan_dir_rec(cdir, 0, is_unity, has_src, &owned_files, &hdrs, &has_c_like);
            if (owned_files.count == 0 && hdrs.count > 0) {
                owned_files = hdrs;
                memset(&hdrs, 0, sizeof(hdrs));
                has_c_like = 1;
            }
            sv_free(&hdrs);
            if (owned_files.count == 0) {
                fprintf(stderr, "introspect: no supported source files found in '%s'\n", cdir);
                free(cdir);
                return 1;
            }
            qsort(owned_files.items, owned_files.count, sizeof(char *), cmp_str_ptr);
            file_list = owned_files.items;
            nfiles_list = owned_files.count;
            if (has_c_like) {
                collect_c_include_dirs(cdir, is_unity, has_src, &owned_incs);
                for (uint32_t k = 0; k < owned_incs.count && nextra_inc < 64; k++)
                    extra_inc[nextra_inc++] = owned_incs.items[k];
            }
        }
        if (owned_scan_root != cdir) free(cdir);
    }

    if (files_from && !file_list) {
        McMappedFile mf;
        if (!mc_mmap_open(files_from, &mf)) {
            fprintf(stderr, "introspect: failed to open --files-from %s\n", files_from);
            return 1;
        }
        const char *cur = mf.data, *end = mf.data + mf.size;
        const char *lp = NULL; uint32_t llen = 0;
        while (mc_next_line(&cur, end, &lp, &llen)) {
            while (llen > 0 && (lp[llen - 1] == '\r' || lp[llen - 1] == '\n' || lp[llen - 1] == ' ')) llen--;
            if (llen == 0) continue;
            char *s = xmalloc(llen + 1);
            memcpy(s, lp, llen);
            s[llen] = '\0';
            sv_push(&owned_files, s);
        }
        mc_mmap_close(&mf);
        file_list = owned_files.items;
        nfiles_list = owned_files.count;
    }
    if (!out_path && npos >= 2) out_path = pos[1];
    if (!cc_path && npos >= 1 && !file_list) cc_path = pos[0];
    if (!out_path || (!cc_path && !file_list)) {
        usage(argv[0]);
        sv_free(&owned_files);
        sv_free(&owned_incs);
        free(owned_scan_root);
        return 2;
    }

    if (src_root && src_root[0]) {
        char *cr = canon_path(src_root, NULL);
        copy_trunc(g_src_root, sizeof(g_src_root), cr);
        free(cr);
        size_t rl = strlen(g_src_root);
        while (rl > 1 && g_src_root[rl - 1] == '/') g_src_root[--rl] = '\0';
    }
    free(owned_scan_root);
    owned_scan_root = NULL;

    static const LangFrontend *const k_frontends[] = { &g_fe_asm, &g_fe_python, &g_fe_csharp, &g_fe_java };
    enum { K_NFRONTENDS = sizeof(k_frontends) / sizeof(k_frontends[0]) };
    const size_t k_nfrontends = K_NFRONTENDS;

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
        list_entries = xmalloc((nfiles_list ? nfiles_list : 1) * sizeof(TUEntry));
        memset(list_entries, 0, (nfiles_list ? nfiles_list : 1) * sizeof(TUEntry));
        for (uint32_t i = 0; i < nfiles_list; i++) {
            list_entries[i].file = xstrdup(file_list[i]);
            list_entries[i].directory = xstrdup(".");
            /* Skip allocating clang compiler args for non-C/C++ frontend files. */
            int is_fe = 0;
            for (size_t fi = 0; fi < k_nfrontends; fi++) {
                if (k_frontends[fi]->matches_path(file_list[i])) { is_fe = 1; break; }
            }
            if (is_fe) continue;

            int is_cpp = has_suffix(file_list[i], ".cpp") || has_suffix(file_list[i], ".cc") ||
                         has_suffix(file_list[i], ".cxx") || has_suffix(file_list[i], ".hpp");
            int is_hdr = has_suffix(file_list[i], ".h") || has_suffix(file_list[i], ".hpp");
            /* For header-only libraries (e.g. stb), detect #ifdef *_IMPLEMENTATION macro */
            char impl_def[128] = {0};
            if (is_hdr) {
                McMappedFile hf;
                if (mc_mmap_open(file_list[i], &hf)) {
                    const char *cur = hf.data;
                    const char *end = hf.data + hf.size;
                    const char *lp = NULL;
                    uint32_t llen = 0;
                    int lines_read = 0;
                    while (lines_read++ < 4000 && mc_next_line(&cur, end, &lp, &llen)) {
                        char lbuf[512];
                        McLineView lv = { lp, llen };
                        mc_line_copy(lv, lbuf, sizeof(lbuf));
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
                    mc_mmap_close(&hf);
                }
            }
            uint32_t extra_hdr = (is_hdr ? 2u : 0u) + (impl_def[0] ? 1u : 0u);
            uint32_t extra_cpp = is_cpp ? (1u + (cpp_inc1[0] ? 2u : 0u) + (cpp_inc2[0] ? 2u : 0u)) : 0u;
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
    sv_free(&owned_files);
    sv_free(&owned_incs);
    if (nentries == 0) {
        fprintf(stderr, "introspect: no usable entries (cc=%s files=%u)\n",
                cc_path ? cc_path : "(files mode)", nfiles_list);
        return 1;
    }

    Builder b; memset(&b, 0, sizeof(b));

    /* Partition files across pluggable language frontends (ASM, Python, C#, Java) vs libclang C/C++. */
    const char **fe_files[K_NFRONTENDS];
    uint32_t fe_counts[K_NFRONTENDS];
    StrSet fe_seen[K_NFRONTENDS];
    memset(fe_files, 0, sizeof(fe_files));
    memset(fe_counts, 0, sizeof(fe_counts));
    memset(fe_seen, 0, sizeof(fe_seen));
    for (size_t fi = 0; fi < k_nfrontends; fi++)
        fe_files[fi] = xmalloc((nentries + 1) * sizeof(char *));

    /* Deduplicate TUs by canonical file path in O(1) and build C/C++ parse jobs up front. */
    ParseJob *jobs = xmalloc(nentries * sizeof(ParseJob));
    memset(jobs, 0, nentries * sizeof(ParseJob));
    uint32_t njobs = 0;
    StrSet job_seen = {0};
    for (uint32_t ei = 0; ei < nentries; ei++) {
        TUEntry *e = &entries[ei];
        const char *dir = e->directory && e->directory[0] ? e->directory : ".";
        char *canon = canon_path(e->file, dir);

        /* Route non-C/C++ files to their registered language frontend */
        int handled_by_fe = 0;
        for (size_t fi = 0; fi < k_nfrontends; fi++) {
            if (k_frontends[fi]->matches_path(canon)) {
                if (strset_add(&fe_seen[fi], canon)) fe_files[fi][fe_counts[fi]++] = canon;
                else free(canon);
                handled_by_fe = 1;
                break;
            }
        }
        if (handled_by_fe) continue;
        if (!strset_add(&job_seen, canon)) {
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
        const char **clang_argv = xmalloc((nf_args + 5) * sizeof(char *));
        uint32_t ca = 0;
        int has_res_dir = 0;
        for (uint32_t r = 0; r < nf_args; r++) {
            clang_argv[ca++] = fargs[r];
            if (!strcmp(fargs[r], "-resource-dir")) has_res_dir = 1;
        }
#ifdef _WIN32
        static char s_res_dir[PATH_MAX] = {0};
        static char s_res_inc[PATH_MAX] = {0};
        static int s_res_checked = 0;
        if (!s_res_checked) {
            s_res_checked = 1;
            char exe_p[PATH_MAX];
            if (GetModuleFileNameA(NULL, exe_p, sizeof(exe_p)) > 0) {
                normalize_slashes(exe_p);
                char *sl = strrchr(exe_p, '/');
                if (sl) *sl = '\0';
                const char *bases[2] = { exe_p, NULL };
                char parent[PATH_MAX];
                snprintf(parent, sizeof(parent), "%s", exe_p);
                char *psl = strrchr(parent, '/');
                if (psl) { *psl = '\0'; bases[1] = parent; }
                for (int bi = 0; bi < 2 && !s_res_dir[0]; bi++) {
                    if (!bases[bi]) continue;
                    char glob[PATH_MAX];
                    snprintf(glob, sizeof(glob), "%s/lib/clang/*", bases[bi]);
                    WIN32_FIND_DATAA fd;
                    HANDLE fh = FindFirstFileA(glob, &fd);
                    if (fh != INVALID_HANDLE_VALUE) {
                        do {
                            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != '.') {
                                char probe[PATH_MAX];
                                snprintf(probe, sizeof(probe), "%s/lib/clang/%s/include/stdint.h", bases[bi], fd.cFileName);
                                struct stat stp;
                                if (stat(probe, &stp) == 0) {
                                    snprintf(s_res_dir, sizeof(s_res_dir), "%s/lib/clang/%s", bases[bi], fd.cFileName);
                                    snprintf(s_res_inc, sizeof(s_res_inc), "%s/lib/clang/%s/include", bases[bi], fd.cFileName);
                                    break;
                                }
                            }
                        } while (FindNextFileA(fh, &fd));
                        FindClose(fh);
                    }
                }
            }
        }
        if (!has_res_dir && s_res_dir[0]) {
            clang_argv[ca++] = "-resource-dir";
            clang_argv[ca++] = s_res_dir;
            clang_argv[ca++] = "-isystem";
            clang_argv[ca++] = s_res_inc;
        }
#else
        (void)has_res_dir;
#endif
        clang_argv[ca] = NULL;
        nf_args = ca;

        jobs[njobs].canon = canon;
        jobs[njobs].fargs = fargs;
        jobs[njobs].clang_argv = clang_argv;
        jobs[njobs].nf_args = nf_args;
        njobs++;
    }

    /* Stream parse -> walk -> dispose -> cache in parallel across worker threads. */
#ifdef _WIN32
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    long ncpu = (long)si.dwNumberOfProcessors;
#else
    long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
#endif
    uint32_t nworkers = (ncpu > 1) ? (uint32_t)ncpu : 1u;
    if (nworkers > 8u) nworkers = 8u;
    if (nworkers > njobs) nworkers = njobs;

    char cache_dir[PATH_MAX];
    cache_dir[0] = '\0';
    int use_cache = (getenv("MC_NO_CACHE") == NULL || getenv("MC_NO_CACHE")[0] == '\0' || getenv("MC_NO_CACHE")[0] == '0');
    if (use_cache && out_path && out_path[0]) {
        char *out_dup = xstrdup(out_path);
        normalize_slashes(out_dup);
        char *last_sep = strrchr(out_dup, '/');
        const char *odir = ".";
        if (last_sep) {
            if (last_sep == out_dup) out_dup[1] = '\0';
            else *last_sep = '\0';
            odir = out_dup;
        }
        snprintf(cache_dir, sizeof(cache_dir), "%s/.managerc_tucache", odir);
#ifdef _WIN32
        _mkdir(cache_dir);
#else
        mkdir(cache_dir, 0755);
#endif
        free(out_dup);
    }

    ParsePool pool;
    memset(&pool, 0, sizeof(pool));
    pool.jobs = jobs;
    pool.njobs = njobs;
    pool.src_root = g_src_root[0] ? g_src_root : (src_root ? src_root : "");
    pool.cache_dir = cache_dir;
    pool.use_cache = use_cache;
    pthread_mutex_init(&pool.mu, NULL);

    free(job_seen.slots);
    for (size_t fi = 0; fi < k_nfrontends; fi++) free(fe_seen[fi].slots);

    if (njobs > 0) {
        if (!load_libclang()) {
            for (uint32_t ji = 0; ji < njobs; ji++) {
                free(jobs[ji].fargs);
                free(jobs[ji].clang_argv);
                free(jobs[ji].canon);
            }
            free(jobs);
            for (size_t fi = 0; fi < k_nfrontends; fi++) {
                for (uint32_t k = 0; k < fe_counts[fi]; k++) free((void *)fe_files[fi][k]);
                free(fe_files[fi]);
            }
            for (uint32_t i = 0; i < nentries; i++) tu_free(&entries[i]);
            free(entries);
            return 1;
        }
        if (nworkers <= 1u) {
            parse_worker(&pool);
        } else {
            pthread_t threads[8];
            pthread_attr_t attr;
            pthread_attr_init(&attr);
            /* libclang's recursive parser can exceed Windows' 1-2 MiB default worker stack. */
            pthread_attr_setstacksize(&attr, 8u * 1024u * 1024u);
            for (uint32_t t = 0; t < nworkers; t++)
                pthread_create(&threads[t], &attr, parse_worker, &pool);
            pthread_attr_destroy(&attr);
            for (uint32_t t = 0; t < nworkers; t++)
                pthread_join(threads[t], NULL);
        }
    }
    pthread_mutex_destroy(&pool.mu);

    /* Deterministically merge per-TU Builders into Builder b in job order. */
    int parsed = 0;
    uint32_t cache_hits = 0;
    for (uint32_t ji = 0; ji < njobs; ji++) {
        ParseJob *job = &jobs[ji];
        free(job->fargs);
        free(job->clang_argv);
        if (!job->ok) {
            fprintf(stderr, "introspect: warning: failed to parse %s (CXError=%d)\n", job->canon, job->parse_err);
            builder_free(&job->local_b);
            free(job->canon);
            continue;
        }
        builder_merge(&b, &job->local_b);
        builder_free(&job->local_b);
        parsed++;
        if (job->cache_hit) cache_hits++;
        if (getenv("MC_DEBUG"))
            fprintf(stderr, "[tu %u %s%s] files=%u structs=%u fields=%u funcs=%u edges=%u srcs=%u\n",
                    ji, job->canon, job->cache_hit ? " CACHED" : "",
                    b.nfiles, b.nstructs, b.nfields, b.nfuncs, b.nedges, b.nsrcs);
        free(job->canon);
    }
    free(jobs);
    if (cache_hits > 0 && getenv("MC_DEBUG"))
        fprintf(stderr, "introspect: tucache %u/%u hits\n", cache_hits, njobs);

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
    int written = core_write_index(out_path, &idx, err, sizeof(err));
    builder_free(&b); /* idx borrows its tables; only the counts are needed below. */
    if (!written) {
        fprintf(stderr, "introspect: write failed: %s\n", err[0] ? err : "unknown error");
        return 1;
    }
    printf("introspect: %s: %u files, %u structs (%u fields), %u functions, %u edges, %u source rows, %u clusters (%d TUs)\n",
           out_path, idx.file_count, idx.struct_count, idx.field_count,
           idx.function_count, idx.edge_count, idx.source_count, idx.cluster_count, parsed);
    return 0;
}
