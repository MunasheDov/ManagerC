#ifndef MANAGERC_BASE_H
#define MANAGERC_BASE_H

/*
 * include/mc_base.h — Nullprogram + Prospero foundation layer for ManagerC.
 *
 * - Polyglot C11 / C++17 fixed-width types, countof(), alignment helpers.
 * - Region-backed Arena (mmap PROT_NONE reserve + on-demand mprotect commit +
 *   madvise(MADV_DONTNEED) reset) modeled on Prospero's base.cpp.
 * - Counted strings (Str) + FNV-1a hash64 (nullprogram 2025/01/19).
 * - In C++17: lifetime-correct mc_new<T>(Arena*, iz count) (nullprogram 2025/09/30)
 *   and LIFO McDtor chain for OS handles (nullprogram 2025/10/16).
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <sys/mman.h>
#include <unistd.h>
#endif

#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
#define MC_ASAN_POISON(p, n)   ASAN_POISON_MEMORY_REGION((p), (n))
#define MC_ASAN_UNPOISON(p, n) ASAN_UNPOISON_MEMORY_REGION((p), (n))
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#include <sanitizer/asan_interface.h>
#define MC_ASAN_POISON(p, n)   ASAN_POISON_MEMORY_REGION((p), (n))
#define MC_ASAN_UNPOISON(p, n) ASAN_UNPOISON_MEMORY_REGION((p), (n))
#else
#define MC_ASAN_POISON(p, n)   ((void)0)
#define MC_ASAN_UNPOISON(p, n) ((void)0)
#endif
#else
#define MC_ASAN_POISON(p, n)   ((void)0)
#define MC_ASAN_UNPOISON(p, n) ((void)0)
#endif

typedef uint8_t   u8;
typedef int32_t   i32;
typedef uint32_t  u32;
typedef int64_t   i64;
typedef uint64_t  u64;
typedef ptrdiff_t iz;
typedef size_t    uz;
typedef int32_t   b32;
typedef float     f32;
typedef double    f64;

#ifndef countof
#define countof(a) ((iz)(sizeof(a) / sizeof((a)[0])))
#endif

#define MC_ALIGN_UP(x, a) (((x) + ((a) - 1)) & ~((a) - 1))

/* ---------- Region-backed Arena (Prospero base.cpp style) ---------- */

typedef struct McDtor {
    struct McDtor *next;
    void (*fn)(void *ctx);
    void *ctx;
} McDtor;

typedef struct McArena {
    u8     *base;
    iz      used;
    iz      committed;
    iz      reserved;
    McDtor *dtors;
} McArena;

static inline iz mc_os_page_size(void) {
#ifdef _WIN32
    static iz cached = 0;
    if (!cached) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        cached = (si.dwPageSize > 0) ? (iz)si.dwPageSize : 4096;
    }
    return cached;
#elif defined(__linux__)
    static iz cached = 0;
    if (!cached) {
        long ps = sysconf(_SC_PAGESIZE);
        cached = (ps > 0) ? (iz)ps : 4096;
    }
    return cached;
#else
    return 4096;
#endif
}

static inline McArena mc_arena_init(iz reserve_bytes) {
    McArena a;
    memset(&a, 0, sizeof(a));
    if (reserve_bytes <= 0) reserve_bytes = 64 * 1024 * 1024;
    iz page = mc_os_page_size();
    reserve_bytes = (iz)MC_ALIGN_UP((uz)reserve_bytes, (uz)page);
#ifdef _WIN32
    void *p = VirtualAlloc(NULL, (SIZE_T)reserve_bytes, MEM_RESERVE, PAGE_NOACCESS);
    if (!p) {
        fprintf(stderr, "mc_arena_init: VirtualAlloc reserve %td bytes failed\n", reserve_bytes);
        abort();
    }
    a.base = (u8 *)p;
    a.reserved = reserve_bytes;
#elif defined(__linux__)
    void *p = mmap(NULL, (size_t)reserve_bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        fprintf(stderr, "mc_arena_init: mmap reserve %td bytes failed\n", reserve_bytes);
        abort();
    }
    a.base = (u8 *)p;
    a.reserved = reserve_bytes;
#else
    a.base = (u8 *)calloc(1, (size_t)reserve_bytes);
    if (!a.base) abort();
    a.reserved = reserve_bytes;
    a.committed = reserve_bytes;
#endif
    return a;
}

static inline void mc_arena_run_dtors(McArena *a) {
    while (a && a->dtors) {
        McDtor *d = a->dtors;
        a->dtors = d->next;
        if (d->fn) d->fn(d->ctx);
    }
}

static inline void mc_arena_reset(McArena *a) {
    if (!a || !a->base) return;
    mc_arena_run_dtors(a);
#ifdef _WIN32
    iz keep = 256 * 1024;
    if (a->committed > keep) {
        iz page = mc_os_page_size();
        iz keep_aligned = (iz)MC_ALIGN_UP((uz)keep, (uz)page);
        if (a->committed > keep_aligned) {
            VirtualFree(a->base + keep_aligned, (SIZE_T)(a->committed - keep_aligned), MEM_DECOMMIT);
            a->committed = keep_aligned;
        }
    }
#elif defined(__linux__)
    /* Release physical pages above a 256 KB warm floor so repeated resets stay fast & lean. */
    iz keep = 256 * 1024;
    if (a->committed > keep) {
        iz page = mc_os_page_size();
        iz keep_aligned = (iz)MC_ALIGN_UP((uz)keep, (uz)page);
        if (a->committed > keep_aligned) {
            madvise(a->base + keep_aligned, (size_t)(a->committed - keep_aligned), MADV_DONTNEED);
        }
    }
#endif
    a->used = 0;
    if (a->committed > 0) MC_ASAN_POISON(a->base, (size_t)a->committed);
}

static inline void mc_arena_free(McArena *a) {
    if (!a || !a->base) return;
    mc_arena_run_dtors(a);
#ifdef _WIN32
    VirtualFree(a->base, 0, MEM_RELEASE);
#elif defined(__linux__)
    munmap(a->base, (size_t)a->reserved);
#else
    free(a->base);
#endif
    memset(a, 0, sizeof(*a));
}

static inline void *mc_arena_alloc_aligned(McArena *a, iz size, iz align) {
    if (size <= 0) size = 1;
    if (align < 1) align = 1;
    iz off = (iz)MC_ALIGN_UP((uz)a->used, (uz)align);
    iz end = off + size;
    if (end > a->reserved) {
        fprintf(stderr, "mc_arena_alloc: out of reserved space (need %td, reserved %td)\n", end, a->reserved);
        abort();
    }
    if (end > a->committed) {
#ifdef _WIN32
        iz chunk = 64 * 1024;
        iz new_commit = (iz)MC_ALIGN_UP((uz)end, (uz)chunk);
        if (new_commit > a->reserved) new_commit = a->reserved;
        if (!VirtualAlloc(a->base + a->committed, (SIZE_T)(new_commit - a->committed), MEM_COMMIT, PAGE_READWRITE)) {
            fprintf(stderr, "mc_arena_alloc: VirtualAlloc commit failed\n");
            abort();
        }
        a->committed = new_commit;
#elif defined(__linux__)
        iz chunk = 64 * 1024;
        iz new_commit = (iz)MC_ALIGN_UP((uz)end, (uz)chunk);
        if (new_commit > a->reserved) new_commit = a->reserved;
        if (mprotect(a->base + a->committed, (size_t)(new_commit - a->committed), PROT_READ | PROT_WRITE) != 0) {
            fprintf(stderr, "mc_arena_alloc: mprotect commit failed\n");
            abort();
        }
        a->committed = new_commit;
#else
        a->committed = a->reserved;
#endif
        MC_ASAN_POISON(a->base + off, (size_t)(a->committed - off));
    }
    void *ptr = a->base + off;
    MC_ASAN_UNPOISON(ptr, (size_t)size);
    memset(ptr, 0, (size_t)size);
    a->used = end;
    return ptr;
}

static inline void *mc_arena_alloc(McArena *a, iz size) {
    return mc_arena_alloc_aligned(a, size, (iz)sizeof(void *));
}

static inline void mc_arena_defer(McArena *a, void (*fn)(void *), void *ctx) {
    McDtor *d = (McDtor *)mc_arena_alloc_aligned(a, (iz)sizeof(McDtor), (iz)sizeof(void *));
    d->fn = fn;
    d->ctx = ctx;
    d->next = a->dtors;
    a->dtors = d;
}

/* ---------- Counted Strings (nullprogram Str) ---------- */

typedef struct Str {
    u8 *data;
    iz  len;
} Str;

#ifdef __cplusplus
#define S(lit) Str{(u8 *)(lit), (iz)(sizeof(lit) - 1)}
#else
#define S(lit) ((Str){(u8 *)(lit), (iz)(sizeof(lit) - 1)})
#endif

static inline Str str_from_cstr(const char *cstr) {
    Str s;
    s.data = (u8 *)cstr;
    s.len  = cstr ? (iz)strlen(cstr) : 0;
    return s;
}

static inline b32 str_eq(Str a, Str b) {
    return a.len == b.len && (a.len == 0 || memcmp(a.data, b.data, (size_t)a.len) == 0);
}

static inline u64 str_hash64(Str s) {
    /* FNV-1a with nullprogram's 0x100 basis and 1111111111111111111 prime. */
    u64 h = 0x100;
    for (iz i = 0; i < s.len; i++) {
        h ^= s.data[i];
        h *= 1111111111111111111ULL;
    }
    return h;
}

static inline Str str_slice(Str s, iz start, iz end) {
    if (start < 0) start = 0;
    if (end > s.len) end = s.len;
    if (end < start) end = start;
    Str out;
    out.data = s.data + start;
    out.len  = end - start;
    return out;
}

static inline b32 str_startswith(Str s, Str prefix) {
    return s.len >= prefix.len && (prefix.len == 0 || memcmp(s.data, prefix.data, (size_t)prefix.len) == 0);
}

static inline b32 str_endswith(Str s, Str suffix) {
    return s.len >= suffix.len &&
           (suffix.len == 0 || memcmp(s.data + (s.len - suffix.len), suffix.data, (size_t)suffix.len) == 0);
}

static inline Str str_trim(Str s) {
    iz a = 0, b = s.len;
    while (a < b && (s.data[a] == ' ' || s.data[a] == '\t' || s.data[a] == '\r' || s.data[a] == '\n')) a++;
    while (b > a && (s.data[b - 1] == ' ' || s.data[b - 1] == '\t' || s.data[b - 1] == '\r' || s.data[b - 1] == '\n')) b--;
    return str_slice(s, a, b);
}

typedef struct StrCut {
    Str head;
    Str tail;
    b32 ok;
} StrCut;

static inline StrCut str_cut(Str s, u8 sep) {
    StrCut c;
    for (iz i = 0; i < s.len; i++) {
        if (s.data[i] == sep) {
            c.head = str_slice(s, 0, i);
            c.tail = str_slice(s, i + 1, s.len);
            c.ok   = 1;
            return c;
        }
    }
    c.head = s;
    c.tail = str_slice(s, s.len, s.len);
    c.ok   = 0;
    return c;
}

static inline Str str_dup(McArena *a, Str s) {
    u8 *buf = (u8 *)mc_arena_alloc_aligned(a, s.len + 1, 1);
    if (s.len > 0) memcpy(buf, s.data, (size_t)s.len);
    buf[s.len] = 0;
    Str out;
    out.data = buf;
    out.len  = s.len;
    return out;
}

static inline char *str_cstr(McArena *a, Str s) {
    return (char *)str_dup(a, s).data;
}

/* ---------- C++17 Helpers: placement-new & Slice<T> ---------- */

#ifdef __cplusplus
#include <new>

template <typename T>
static inline T *mc_new(McArena *a, iz count = 1) {
    void *r = mc_arena_alloc_aligned(a, (iz)sizeof(T) * count, (iz)alignof(T));
    return new (r) T[(size_t)count]{};
}

template <typename T>
struct Slice {
    T *data = nullptr;
    iz len  = 0;
    T &operator[](iz i) { return data[i]; }
    const T &operator[](iz i) const { return data[i]; }
    T *begin() { return data; }
    T *end()   { return data + len; }
    const T *begin() const { return data; }
    const T *end()   const { return data + len; }
};

template <typename T>
static inline Slice<T> mc_slice(McArena *a, iz count) {
    return Slice<T>{ mc_new<T>(a, count), count };
}

/* Arena-backed Mask-Step-Index (MSI) open-addressing hash map (nullprogram 2025/01/19). */
template <typename V>
struct StrMap {
    struct Entry {
        Str key;
        V   val;
        b32 occupied;
    };
    Entry *entries = nullptr;
    i32    exp     = 0;
    iz     count   = 0;

    void init(McArena *a, i32 exponent) {
        if (exponent < 4) exponent = 4;
        exp = exponent;
        iz cap = (iz)1 << exp;
        entries = mc_new<Entry>(a, cap);
        count = 0;
    }

    V *find(Str key) const {
        if (!entries) return nullptr;
        u64 h = str_hash64(key);
        u32 mask = ((u32)1 << exp) - 1;
        u32 step = (u32)(h >> (64 - exp)) | 1u;
        for (u32 i = (u32)h & mask;; i = (i + step) & mask) {
            if (!entries[i].occupied) return nullptr;
            if (str_eq(entries[i].key, key)) return &entries[i].val;
        }
    }

    V *upsert(Str key, b32 *inserted = nullptr) {
        u64 h = str_hash64(key);
        u32 mask = ((u32)1 << exp) - 1;
        u32 step = (u32)(h >> (64 - exp)) | 1u;
        for (u32 i = (u32)h & mask;; i = (i + step) & mask) {
            if (!entries[i].occupied) {
                entries[i].occupied = 1;
                entries[i].key = key;
                count++;
                if (inserted) *inserted = 1;
                return &entries[i].val;
            }
            if (str_eq(entries[i].key, key)) {
                if (inserted) *inserted = 0;
                return &entries[i].val;
            }
        }
    }
};
#endif /* __cplusplus */

#endif /* MANAGERC_BASE_H */
