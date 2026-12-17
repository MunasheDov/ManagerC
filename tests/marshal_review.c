#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "marshal.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "review:%d: %s\n", __LINE__, #x); exit(1); } } while (0)

typedef struct { size_t n; uint8 data[4096]; } Doc;
typedef struct { uint32 at, removed, added; uint8 bytes[8192]; } Edit;

static Doc snapshot(uint32 pin, char *note)
{
    MarshalHandleHeader *h = marshal_handle_create_root(4096, "Review", 0, NULL);
    CHECK(h);
    CHECK(marshal_uint32_root_set_create(h, "pin", pin) <= MARSHAL_ARC_SUCCESS_CREATED);
    CHECK(marshal_text_root_set_create(h, "note", note) <= MARSHAL_ARC_SUCCESS_CREATED);
    Doc d = {marshal_handle_write_buffer_size(h), {0}};
    CHECK(d.n && d.n <= sizeof d.data);
    marshal_handle_write_buffer(h, d.data);
    marshal_handle_free(h);
    h = marshal_handle_read_buffer(d.data, d.n, 0, MARSHAL_VL_VERIFY);
    CHECK(h && marshal_uint32_root_get(h, "pin", 0, NULL) == pin);
    char *text = marshal_text_root_get(h, "note", NULL, NULL);
    CHECK(text && !strcmp(text, note));
    marshal_handle_free(h);
    return d;
}

/* One reversible splice of serialized bytes. Count packed fields, not fixture capacity. */
static size_t diff(Edit *e, const Doc *a, const Doc *b)
{
    size_t p = 0, s = 0, n = a->n < b->n ? a->n : b->n;
    while (p < n && a->data[p] == b->data[p]) ++p;
    while (s < n-p && a->data[a->n-1-s] == b->data[b->n-1-s]) ++s;
    e->at = p;
    e->removed = a->n - p - s;
    e->added = b->n - p - s;
    memcpy(e->bytes, a->data+p, e->removed);
    memcpy(e->bytes+e->removed, b->data+p, e->added);
    return 3*sizeof(uint32) + e->removed + e->added;
}

static void apply(Doc *d, const Edit *e, int undo, const Doc *expected)
{
    size_t from = undo ? e->added : e->removed, to = undo ? e->removed : e->added;
    CHECK(e->at + from <= d->n && d->n - from + to <= sizeof d->data);
    uint8 *p = d->data + e->at;
    memmove(p+to, p+from, d->n - e->at - from);
    memcpy(p, e->bytes + (undo ? 0 : from), to);
    d->n = d->n - from + to;
    CHECK(d->n == expected->n && !memcmp(d->data, expected->data, d->n));
}

static void history(int variable)
{
    char *notes[] = {"check", "check this longer review note", "ok", "done"};
    enum { N = sizeof notes / sizeof *notes };
    Doc docs[N];
    Edit edits[N-1];
    size_t whole = 0, delta = 0;
    for (int i = 0; i < N; ++i) {
        docs[i] = snapshot(variable ? 42 : 42+i, notes[variable ? i : 0]);
        whole += docs[i].n;
        delta += i ? diff(&edits[i-1], &docs[i-1], &docs[i]) : docs[i].n;
    }
    if (variable) CHECK(docs[0].n < docs[1].n && docs[1].n > docs[2].n);
    Doc current = docs[0];
    for (int i = 0; i < N-1; ++i) apply(&current, &edits[i], 0, &docs[i+1]);
    for (int i = N-1; i > 0; --i) apply(&current, &edits[i-1], 1, &docs[i-1]);
    printf("review %s: snapshots=%zu base+edits=%zu bytes\n", variable ? "notes" : "pins", whole, delta);
}

/* Regression: marshal_handle_memory_allocate page-boundary overflow when
   min_size % 4096 falls in 4080..4095 (header size = 16). */
static void pool_page_boundary(void)
{
    for (size_t rem = 4064; rem < 4096; rem++) {
        MarshalHandleHeader *h = marshal_handle_create_root(4096, "PoolBoundary", 0, NULL);
        CHECK(h);
        MarshalStructMember m = {0};
        m.name = "b";
        m.type = MARSHAL_TYPE_UINT8;
        m.vector = 1;
        MarshalTypeID t = marshal_struct_allocate(h, "ByteRow", NULL, 0, 1, &m);
        CHECK(t);
        /* id0 fits in base_pointer, id1 overflows into section->inserts (like files + fields on large repos). */
        MarshalAllocationID id0 = MARSHAL_ALLOCATION_NULL;
        uint8 *p0 = marshal_allocation_allocate(h, 200, t, &id0, NULL, 0, TRUE);
        CHECK(p0 && id0);
        memset(p0, 0x3C, 200);
        size_t sz1 = 4096 + rem;
        MarshalAllocationID id1 = MARSHAL_ALLOCATION_NULL, id2 = MARSHAL_ALLOCATION_NULL;
        uint8 *p1 = marshal_allocation_allocate(h, sz1, t, &id1, NULL, 0, TRUE);
        CHECK(p1 && id1);
        memset(p1, 0xA5, sz1);
        /* A second allocation immediately exercises pool->allocated - pool->used. */
        uint8 *p2 = marshal_allocation_allocate(h, 4096, t, &id2, NULL, 0, TRUE);
        CHECK(p2 && id2);
        memset(p2, 0x5A, 4096);
        CHECK(marshal_pointer_root_set_create(h, "z", id0) <= MARSHAL_ARC_SUCCESS_CREATED);
        CHECK(marshal_pointer_root_set_create(h, "a", id1) <= MARSHAL_ARC_SUCCESS_CREATED);
        CHECK(marshal_pointer_root_set_create(h, "b", id2) <= MARSHAL_ARC_SUCCESS_CREATED);
        size_t total = marshal_handle_write_buffer_size(h);
        uint8 *buf = (uint8 *)malloc(total);
        CHECK(buf);
        marshal_handle_write_buffer(h, buf);
        marshal_handle_free(h);
        MarshalHandleHeader *r = marshal_handle_read_buffer(buf, total, 0, MARSHAL_VL_VERIFY_SILENT);
        CHECK(r);
        size_t rsz0 = 0, rsz1 = 0, rsz2 = 0;
        uint8 *rp0 = marshal_allocation_get(r, id0, &rsz0, NULL, NULL, NULL);
        uint8 *rp1 = marshal_allocation_get(r, id1, &rsz1, NULL, NULL, NULL);
        uint8 *rp2 = marshal_allocation_get(r, id2, &rsz2, NULL, NULL, NULL);
        CHECK(rp0 && rsz0 == 200 && rp0[0] == 0x3C && rp0[199] == 0x3C);
        CHECK(rp1 && rsz1 == sz1 && rp1[0] == 0xA5 && rp1[sz1 - 1] == 0xA5);
        CHECK(rp2 && rsz2 == 4096 && rp2[0] == 0x5A && rp2[4095] == 0x5A);
        marshal_handle_free(r);
        free(buf);
    }
}

int main(void)
{
    history(0);
    history(1);
    pool_page_boundary();
    MarshalHandleHeader *h = marshal_handle_create_root(1024, "Diagnostic", 0, NULL);
    CHECK(h && marshal_uint32_root_set_create(h, "pin", 4217) <= MARSHAL_ARC_SUCCESS_CREATED);
    char *out = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&out, &n);
    CHECK(f);
    marshal_print(h, f, 0);
    CHECK(!fclose(f) && n && strstr(out, "pin") && strstr(out, "4217"));
    free(out);
    marshal_handle_free(h);
    return 0;
}
