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
    h = marshal_handle_read_buffer(d.data, d.n, 0, MARSHAL_VL_VERIFY_SILENT);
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

int main(void)
{
    history(0);
    history(1);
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
