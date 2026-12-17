/* Resolve edges through the row indices used by consumers, not the redundant
 * text in the edge SID. Compare sorted facts without dropping duplicate sites. */
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "os_proc.h"
#include "core.h"
#include "marshal.h"

static int graph(const CodebaseIndex *g) {
    for (uint32_t i = 0; i < g->file_count; i++)
        puts(g->files[i].sid);
    for (uint32_t i = 0; i < g->function_count; i++) {
        const FuncRow *f = &g->funcs[i];
        if (f->file_idx >= g->file_count) return 1;
        printf("fn %s %s%s%s\n", g->files[f->file_idx].sid, f->name,
               f->is_static ? " static" : "", f->is_definition ? "" : " decl");
    }
    printf("fields %u\n", g->field_count);
    for (uint32_t i = 0; i < g->struct_count; i++) {
        const StructRow *s = &g->structs[i];
        if (s->file_idx >= g->file_count || s->field_start > g->field_count ||
            s->field_count > g->field_count - s->field_start) return 1;
        printf("struct %s %s\n", g->files[s->file_idx].sid, s->name);
        for (uint32_t j = 0; j < s->field_count; j++) {
            const FieldRow *f = &g->fields[s->field_start + j];
            printf("field %s.%s %s\n", s->name, f->name, f->type_spelling);
        }
    }
    for (uint32_t i = 0; i < g->edge_count; i++) {
        const EdgeRow *e = &g->edges[i];
        if (e->from_fn >= g->function_count) return 1;
        printf("%s %s %u ", edge_kind_name(e->kind), g->funcs[e->from_fn].name, e->line);
        if (e->field_idx != INDEX_INVALID_IDX) {
            if (e->struct_idx >= g->struct_count || e->to_fn != INDEX_INVALID_IDX) return 1;
            const StructRow *s = &g->structs[e->struct_idx];
            if (e->field_idx - s->field_start >= s->field_count) return 1;
            printf("%s.%s\n", s->name, g->fields[e->field_idx].name);
        } else if (e->struct_idx != INDEX_INVALID_IDX) {
            return 1;
        } else if (e->to_fn < g->function_count) {
            puts(g->funcs[e->to_fn].name);
        } else if (e->to_fn == INDEX_INVALID_IDX) {
            printf("?%s\n", e->target_name);
        } else return 1;
    }
    return 0;
}

static int events(MarshalHandleHeader *h) {
    MarshalAccessReturnCode rc;
    uint32_t version = marshal_uint32_root_get(h, "version", 0, &rc);
    if (rc != MARSHAL_ARC_SUCCESS || version != 1) return 1;
    uint32_t count = marshal_uint32_root_get(h, "event_count", 0, &rc);
    if (rc != MARSHAL_ARC_SUCCESS) return 1;
    if (!count) return 0;
    MarshalAllocationID id = marshal_pointer_root_get(h, "events", &rc);
    if (rc != MARSHAL_ARC_SUCCESS || !id) return 1;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t kind = marshal_uint32_index_get(h, id, i, "kind", 0, &rc);
        if (rc != MARSHAL_ARC_SUCCESS) return 1;
        printf("%u %s ", kind, marshal_text_index_get(h, id, i, "sid", "", &rc));
        if (rc != MARSHAL_ARC_SUCCESS) return 1;
        puts(marshal_text_index_get(h, id, i, "detail", "", &rc));
        if (rc != MARSHAL_ARC_SUCCESS) return 1;
    }
    return 0;
}

static int dump(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--diff")) {
        MarshalHandleHeader *h = marshal_handle_read_file(argv[2], 0, MARSHAL_VL_VERIFY);
        if (!h) return 1;
        int status = events(h);
        marshal_handle_free(h);
        return status;
    }
    if (argc != 2) return 2;
    CodebaseIndex g;
    char err[256];
    if (!core_load_index(argv[1], &g, err, sizeof(err))) {
        fprintf(stderr, "%s: %s\n", argv[1], err);
        return 1;
    }
    int status = graph(&g);
    core_free(&g);
    return status;
}

#define FIX "tests/fixtures"
static const char *self;
static char bin[PATH_MAX], out[PATH_MAX];

static void fail(const char *msg) {
    fprintf(stderr, "%s\n", msg);
    exit(1);
}

static void path(char *dst, const char *dir, const char *name, const char *suffix) {
    int n = snprintf(dst, PATH_MAX, "%s/%s%s", dir, name, suffix);
    if (n < 0 || n >= PATH_MAX) fail("path too long");
}

static void fresh(char *dst, const char *name, const char *suffix) {
    path(dst, out, name, suffix);
    if (unlink(dst) && errno != ENOENT) { perror(dst); exit(1); }
}

static char *command(int status, const char *diagnostic, const char *const *args) {
    OsProcOpts opts = {.timeout_ms = 60000, .max_bytes = 8 << 20, .merge_stderr = !!diagnostic};
    OsProcResult r = {0};
    if (!os_proc_run(args, &opts, &r) || r.truncated || r.timed_out || !r.out ||
        r.exit_code != status || (diagnostic && !strstr(r.out, diagnostic))) {
        for (int i = 0; args[i]; i++) fprintf(stderr, "%s ", args[i]);
        fprintf(stderr, "expected exit %d %s, got %d\n%s\n", status,
                diagnostic ? diagnostic : "", r.exit_code, r.out ? r.out : "");
        exit(1);
    }
    if (diagnostic) printf("negative control: exit %d, %s\n", status, diagnostic);
    return r.out;
}

#define RUN(...) command(0, NULL, (const char *[]){__VA_ARGS__, NULL})
#define REJECT(code, msg, ...) free(command(code, msg, (const char *[]){self, "--stderr", __VA_ARGS__, NULL}))

static char *line_next(char **text) {
    if (!*text || !**text) return NULL;
    char *line = strsep(text, "\n");
    size_t n = strlen(line);
    if (n && line[n-1] == '\r') line[n-1] = 0;
    return line;
}

static int order(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static size_t sorted(char *text, char **rows, int findings) {
    size_t n = 0;
    for (char *s; (s = line_next(&text)); ) {
        if (findings && strncmp(s, "MT ", 3) && strncmp(s, "unused ", 7)) continue;
        if (n == 4096) fail("too many facts");
        rows[n++] = s;
    }
    qsort(rows, n, sizeof(*rows), order);
    return n;
}

static void compare(const char *name, char *expected, char *actual, int findings) {
    char *a[4096], *b[4096];
    size_t na = sorted(expected, a, 0), nb = sorted(actual, b, findings);
    int mismatch = 0;
    for (size_t i = 0, j = 0; i < na || j < nb; ) {
        int d = i == na ? 1 : j == nb ? -1 : strcmp(a[i], b[j]);
        if (!d) { i++; j++; continue; }
        if (!mismatch) fprintf(stderr, "%s%s: graph mismatch\n", name, findings ? " viewer" : "");
        mismatch = 1;
        if (d < 0) fprintf(stderr, "-%s\n", a[i++]);
        else fprintf(stderr, "+%s\n", b[j++]);
    }
    if (mismatch) exit(1);
    free(actual);
}

static void facts(const char *name, const char *fixture, char *actual, int wrong) {
    char expected[65536] = {0};
    if (fixture) {
        char file[PATH_MAX];
        path(file, FIX, fixture, ".facts");
        FILE *f = fopen(file, "r");
        if (!f) { perror(file); exit(1); }
        if (fread(expected, 1, sizeof(expected), f) == sizeof(expected) || ferror(f) || fclose(f))
            fail(file);
    }
    if (wrong) {
        char *edge = strstr(expected, "CALL start 4 clear");
        if (!edge) fail("missing asm control edge");
        memcpy(edge + strlen("CALL start 4 "), "start", 5);
    }
    compare(name, expected, actual, 0);
}

typedef struct {
    const char *name, *dir, *first, *second, *findings;
} Fixture;

static void check_index(Fixture test, int manifest) {
    char root[PATH_MAX], first[PATH_MAX], second[PATH_MAX], list[PATH_MAX];
    char tool[PATH_MAX], target[PATH_MAX], profile[PATH_MAX];
    const char *name = manifest ? "packet_demo_from" : test.name;
    if (!realpath(test.dir, root)) fail(test.dir);
    path(first, root, test.first, "");
    if (test.second) path(second, root, test.second, "");
    fresh(target, name, ".marshal");
    path(tool, bin, "introspect", "");
    if (manifest) {
        path(list, out, "files_from.txt", "");
        FILE *f = fopen(list, "w");
        if (!f || fprintf(f, "%s\n%s\n", first, second) < 0 || fclose(f)) fail(list);
        free(RUN(tool, "--files-from", list, "--src-root", root, "--out", target));
    } else if (test.second) {
        free(RUN(tool, "--files", first, second, "--src-root", root, "--out", target));
    } else {
        free(RUN(tool, "--files", first, "--src-root", root, "--out", target));
    }
    /* Only Clang emits absolute FileRow SIDs. */
    char *actual = RUN(self, target);
    size_t n = strlen(root);
    for (char *p = actual; (p = strstr(p, "file:")); ) {
        p += 5;
        if (!strncmp(p, root, n) && p[n] == '/') memmove(p, p+n+1, strlen(p+n+1)+1);
    }
    facts(name, test.name, actual, 0);
    path(tool, bin, "ManagerC", "");
    path(profile, out, "headless.spall", "");
    char *report = RUN(tool, target, "--headless-check", "--prof-out", profile);
    if (!strstr(report, "viewer --headless-check: PASS")) fail("missing viewer result");
    char *expected = strdup(test.findings);
    if (!expected) fail("out of memory");
    compare(name, expected, report, 1);
    free(expected);
}

static void check_diff(void) {
    char tool[PATH_MAX], before[PATH_MAX], after[PATH_MAX], target[PATH_MAX];
    path(tool, bin, "diff_contracts", "");
    path(before, out, "before.marshal", "");
    path(after, out, "after.marshal", "");
    fresh(target, "diff", ".marshal");
    free(RUN(tool, before, after, target));
    facts("diff", "diff", RUN(self, "--diff", target), 0);
    fresh(target, "unchanged", ".marshal");
    free(RUN(tool, after, after, target));
    facts("unchanged", NULL, RUN(self, "--diff", target), 0);
}

static void check_packet(void) {
    char packet[PATH_MAX], trace[PATH_MAX], tool[PATH_MAX];
    path(packet, out, "packet_demo.marshal", "");
    fresh(trace, "hitch", ".spall");
    path(tool, bin, "ManagerC", "");
    char *log = RUN(tool, packet, "--headless-check", "--check-spike", "--prof-out", trace);
    path(tool, bin, "mc_prof_dump", "");
    char *zones = RUN(tool, trace, "--spikes", "50");
    char *p = log, *line;
    while ((line = line_next(&p)) && !strstr(line, "scope=injected_hitch")) {}
    if (!line) fail("injected hitch missing from spike log");
    puts(line);
    p = zones;
    while ((line = line_next(&p)))
        if (strstr(line, "injected_hitch") && strstr(line, "t=")) break;
    if (!line) fail("injected hitch missing from trace");
    free(log);
    free(zones);

    path(tool, bin, "mc_dump", "");
    const char *symbols[] = {"fn sim_step", "fn ui_render"};
    for (int i = 0; i < 2; i++) {
        char *text = RUN(tool, packet, "--fn", symbols[i]+3);
        p = text;
        while ((line = line_next(&p)) && strcmp(line, symbols[i])) {}
        if (!line) fail(symbols[i]);
        free(text);
    }
    REJECT(1, "no function missing_symbol", tool, packet, "--fn", "missing_symbol");
    REJECT(2, "--fn requires a name", tool, packet, "--fn");
}

int main(int argc, char **argv) {
    self = argv[0];
    /* os_proc merges streams; discard stdout for stderr-only controls. */
    if (argc >= 4 && !strcmp(argv[1], "--stderr")) {
        if (!freopen("/dev/null", "w", stdout)) return 127;
        execvp(argv[2], argv+2);
        return 127;
    }
    if (argc != 3 || !strcmp(argv[1], "--diff")) return dump(argc, argv);
    if (!strcmp(argv[1], "--wrong-edge")) {
        facts("asm", "asm", RUN(self, argv[2]), 1);
        return 0;
    }
    if (!*argv[2]) fail("empty OUT path");
    for (char *p = argv[2] + 1; ; p++) {
        if (*p && *p != '/') continue;
        char c = *p;
        *p = 0;
        if (mkdir(argv[2], 0777) && errno != EEXIST) fail(argv[2]);
        *p = c;
        if (!c) break;
    }
    if (!realpath(argv[1], bin) || !realpath(argv[2], out)) fail("invalid BIN or OUT");
    char parent[PATH_MAX];
    strcpy(parent, out);
    char *slash = strrchr(parent, '/');
    slash[slash == parent] = 0;
    if (setenv("HOME", out, 1) || setenv("MC_CHECK_FINDINGS", "1", 1) ||
        setenv("GIT_CEILING_DIRECTORIES", parent, 1)) fail("setenv failed");

    Fixture packet = {"packet_demo", "samples/packet_demo", "sim.c", "ui.c", "unused fn:sim_is_empty"};
    check_index(packet, 0);
    check_index(packet, 1);
    check_index((Fixture){"thread", FIX, "thread.c", NULL, "unused fn:unused\nMT struct:Shared"}, 0);
    check_index((Fixture){"cpp", FIX "/cpp", "counter.cpp", NULL, ""}, 0);
    check_index((Fixture){"unity", FIX "/unity", "Meter.cs", NULL, ""}, 0);
    check_index((Fixture){"java", FIX "/java", "Counter.java", NULL, ""}, 0);
    check_index((Fixture){"python", FIX "/python", "tally.py", NULL, "unused struct:Tally"}, 0);
    check_index((Fixture){"asm", FIX "/asm", "start.asm", NULL, ""}, 0);
    check_index((Fixture){"before", FIX, "clamp.c", "before/state.c", ""}, 0);
    check_index((Fixture){"after", FIX, "clamp.c", "after/state.c", ""}, 0);
    check_diff();
    check_packet();
    char assembly[PATH_MAX];
    path(assembly, out, "asm.marshal", "");
    REJECT(1, "-CALL start 4 start", self, "--wrong-edge", assembly);
    puts("Graph fixtures and structural diffs passed");
    return 0;
}
