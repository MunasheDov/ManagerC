// Benchmark prebuilt binaries. Cold means empty TU cache, not empty page cache.
#define _GNU_SOURCE
#include "os_proc.h"
#include <err.h>
#include <errno.h>
#include <fts.h>
#include <ftw.h>
#include <getopt.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static char scratch[PATH_MAX];

static void join(char *dst, const char *dir, const char *name) {
    if (snprintf(dst, PATH_MAX, "%s/%s", dir, name) >= PATH_MAX) errx(1, "path too long");
}

static int erase(const char *path, const struct stat *st, int type, struct FTW *info) {
    return remove(path);
}

static void clear(const char *path) {
    if (nftw(path, erase, 32, FTW_DEPTH | FTW_PHYS) && errno != ENOENT) err(1, "%s", path);
}

static void cleanup(void) { clear(scratch); }

static FILE *open_file(const char *path, const char *mode) {
    FILE *f = fopen(path, mode);
    if (!f) err(1, "%s", path);
    return f;
}

static void finish(FILE *f) {
    if (ferror(f) || fclose(f)) err(1, "file I/O");
}

static void copy(const char *src, const char *dst) {
    FILE *in = open_file(src, "r"), *out = open_file(dst, "w");
    char buf[32768];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, in)))
        if (fwrite(buf, 1, n, out) != n) err(1, "%s", dst);
    finish(in);
    finish(out);
}

static int by_name(const FTSENT **a, const FTSENT **b) {
    return strcmp((*a)->fts_name, (*b)->fts_name);
}

static int listed(const char *list, const char *name) {
    for (const char *p = list; *p; p += strlen(p) + 1)
        if (!strcmp(p, name)) return 1;
    return 0;
}

// Walk in path-component order. Copy dependencies but never index vendor trees.
static int sources(char *root, int manager, char *edit, int *tus) {
    FILE *list = open_file("files.txt", "w");
    FTS *tree = fts_open((char *[]){root, NULL}, FTS_PHYSICAL | FTS_NOCHDIR, by_name);
    if (!tree) err(1, "%s", root);
    int count = 0;
    FTSENT *e;
    while ((e = fts_read(tree))) {
        if (e->fts_info == FTS_ERR || e->fts_info == FTS_DNR || e->fts_info == FTS_NS) errx(1, "%s: %s", e->fts_path, strerror(e->fts_errno));
        if (!e->fts_level) continue;
        const char *name = e->fts_name, *rel = e->fts_path + strlen(root) + 1;
        if (e->fts_info == FTS_D) {
            if (*name == '.' || listed("bin\0build\0node_modules\0Library\0Temp\0obj\0__pycache__\0", name) ||
                (manager && e->fts_level == 1 && !listed("src\0include\0third_party\0", name))) {
                fts_set(tree, e, FTS_SKIP);
            } else if (mkdir(rel, 0700)) err(1, "%s", rel);
            continue;
        }
        if (e->fts_info != FTS_F || (manager && e->fts_level == 1)) continue;
        const char *ext = strrchr(name, '.');
        if (!ext || ext == name) continue;
        int tu = listed(".c\0.cpp\0.cc\0.cxx\0", ext);
        int source = tu || listed(".asm\0.s\0.S\0.uasm\0.py\0.cs\0", ext);
        if (!source && !listed(".h\0.hpp\0.hxx\0.hh\0.inl\0.inc\0.ipp\0.meta\0.unity\0.prefab\0.asset\0", ext)) continue;
        copy(e->fts_path, rel);
        if (!source || !strncmp(rel, "third_party/", 12) || !strncmp(rel, "vendor/", 7)) continue;
        fprintf(list, "%s\n", rel);
        count++;
        if (tu && (*tus)++ == 0) strcpy(edit, rel); // copied path fits PATH_MAX
    }
    if (errno || fts_close(tree)) err(1, "%s", root);
    finish(list);
    return count;
}

typedef struct { char key[96]; double *v; size_t n; } Metric;
typedef struct { Metric items[64]; int count, perf, timer; } Run;

// Negative or missing values register the metric without contributing a sample.
static void sample(Run *r, const char *group, const char *field, double value) {
    char key[96];
    if (snprintf(key, sizeof key, "%s.%s", group, field) >= (int)sizeof key) errx(1, "long metric");
    int i = 0;
    while (i < r->count && strcmp(key, r->items[i].key)) i++;
    if (i == 64) errx(1, "too many metrics");
    Metric *m = &r->items[i];
    if (i == r->count) { strcpy(m->key, key); r->count++; }
    if (value < 0 || !isfinite(value)) return;
    m->v = reallocarray(m->v, m->n + 1, sizeof *m->v);
    if (!m->v) err(1, "samples");
    m->v[m->n++] = value;
}

static int compare(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static double quartile(double *v, size_t n, int q) {
    size_t x = (n - 1) * q, i = x / 4;
    return x % 4 ? v[i] + (v[i+1] - v[i]) * (x % 4) / 4 : v[i];
}

static void report(Metric m) {
    size_t n = m.n;
    double *v = m.v;
    printf("  %s: ", m.key);
    if (!n) { puts("unavailable"); return; }
    qsort(v, n, sizeof *v, compare);
    printf("n=%zu median=%.3f IQR=", n, quartile(v,n,2));
    if (n > 1) printf("%.3f", quartile(v,n,3) - quartile(v,n,1));
    else printf("unavailable");
    if (strstr(m.key, ".frame_ms"))
        printf(" p95=%.3f p99=%.3f worst=%.3f", v[(95*n-1)/100], v[(99*n-1)/100], v[n-1]);
    if (strstr(m.key, ".rss_MiB")) printf(" peak=%.3f", v[n-1]);
    puts("");
}

static OsProcResult run(const char **cmd) {
    OsProcResult p;
    OsProcOpts opts = {.timeout_ms=300000, .merge_stderr=1};
    if (!os_proc_run(cmd, &opts, &p)) err(1, "%s", cmd[0]);
    if (p.timed_out) errx(1, "%s timed out after 300 seconds", cmd[0]);
    if (p.truncated) errx(1, "%s output truncated", cmd[0]);
    return p;
}

static double now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) err(1, "clock");
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

static int measure(Run *r, const char *phase, const char **args) {
    const char *cmd[40] = {"perf","stat","-x;","-o","perf.csv","-e","instructions","--"};
    int n = r->perf ? 8 : 0;
    if (r->timer) {
        cmd[n++] = "time"; cmd[n++] = "-f"; cmd[n++] = "%M";
        cmd[n++] = "-o"; cmd[n++] = "rss";
    }
    while (*args) cmd[n++] = *args++;
    cmd[n] = NULL;
    double start = now();
    OsProcResult p = run(cmd);
    double elapsed = now() - start;
    if (p.exit_code) errx(1, "%s exited %d: %s", phase, p.exit_code, p.out + (p.len > 500 ? p.len-500 : 0));
    int hits = 0, total, end = 0;
    char *s = strstr(p.out, "tucache ");
    if (s) sscanf(s, "tucache %d/%d hits%n", &hits, &total, &end);
    os_proc_free(&p);
    sample(r, phase, "wall_ms", elapsed);
    if (r->timer) {
        FILE *f = open_file("rss", "r");
        double kb;
        if (fscanf(f, "%lf", &kb) != 1) errx(1, "invalid rss");
        finish(f);
        sample(r, phase, "rss_MiB", kb / 1024);
    }
    if (r->perf) {
        FILE *f = open_file("perf.csv", "r");
        char line[1024];
        sample(r, phase, "instructions", -1);
        while (fgets(line, sizeof line, f)) {
            char *tail;
            double count = strtod(line, &tail);
            if (tail != line && *tail == ';' && strstr(line, ";instructions;")) sample(r, phase, "instructions", count);
        }
        finish(f);
    }
    return end ? hits : 0;
}

static void profile(Run *r, const char *viewer) {
    sample(r, "headless", "decode_ms", -1);
    sample(r, "headless", "FileTU.layout_ms", -1);
    if (access(viewer, X_OK) || access("bench.spall", F_OK)) return;
    OsProcResult p = run((const char *[]){viewer,"--prof-dump","bench.spall",NULL});
    char *text = p.out, *line;
    while (!p.exit_code && (line = strsep(&text, "\n"))) {
        char zone[64], extra;
        double ms; // per call, not total (open and check both build FileTU)
        if (sscanf(line, "%63s %*s %*s %lf %*s %c", zone, &ms, &extra) != 2) continue;
        if (!strcmp(zone, "index_decode")) sample(r,"headless","decode_ms",ms);
        if (!strcmp(zone, "layout_build_total")) sample(r,"headless","FileTU.layout_ms",ms);
    }
    os_proc_free(&p);
}

static void views(Run *r) {
    FILE *f = open_file("views.csv", "r");
    char line[512], names[5][64];
    int rows = 0, count = 0;
    if (!fgets(line,sizeof line,f) || strcmp(line,"view,layout_ms,first_frame_ms,input_ms,frame_ms\n"))
        errx(1, "invalid bench_views header");
    while (fgets(line,sizeof line,f)) {
        char *row = line, *view = strsep(&row, ",");
        int i = 0;
        while (i < count && strcmp(names[i]+4, view)) i++;
        if (i == 5 || strlen(view) >= 60) errx(1, "invalid view");
        if (i == count) { strcpy(names[i], "gui."); strcat(names[i], view); count++; }
        const char *fields[] = {"layout_ms","first_frame_ms","input_ms","frame_ms"};
        for (int j = 0; j < 4; j++) {
            char *s = strsep(&row, ",\r\n"), *end;
            if (j == 1 && strcmp(view,"FileTU")) continue;
            double v = s && *s ? strtod(s,&end) : -1;
            if (s && *s && *end) errx(1, "invalid bench_views value");
            sample(r,names[i],fields[j],v);
        }
        rows++;
    }
    finish(f);
    if (rows != 60 || count != 5) errx(1, "incomplete bench_views output");
}

static int enabled(const char *key) {
    const char *s = getenv(key);
    return s && *s;
}

static int probe(const char **cmd) {
    OsProcResult p = run(cmd);
    int ok = !p.exit_code;
    os_proc_free(&p);
    return ok;
}

static void discard(const char *path) {
    if (unlink(path) && errno != ENOENT) err(1, "%s", path);
}

static void benchmark(char *root, char *repo, int trials, int gui) {
    int manager = root == repo;
    const char *label = manager ? "ManagerC" : "Ramshackle";
    char work[PATH_MAX], edit[PATH_MAX], viewer[PATH_MAX], data[PATH_MAX];
    join(work,scratch,label);
    size_t n = strlen(root);
    if (n == 1 || (!strncmp(work,root,n) && (!work[n] || work[n] == '/')))
        errx(1,"temporary directory must be outside the measured tree");
    if (mkdir(work,0700) || chdir(work)) err(1,"%s",work);
    int tus = 0, files = sources(root,manager,edit,&tus);
    if (!files) {
        if (manager) errx(1,"ManagerC: no sources");
        puts("Ramshackle: unavailable (no sources)");
        return;
    }
    if (!tus) puts("  No libclang TUs: measure full indexing, not fictitious cache hits.");
    printf("%s: %d sources, %d cacheable TUs",label,files,tus);
    if (tus) { printf(", edit=%s",edit); copy(edit,"original"); }
    puts("");
    fflush(stdout);
    join(viewer,repo,"bin/ManagerC");
    join(data,work,"index.mcidx");
    const char *args[] = {viewer,"--introspect","--files-from","files.txt","--out","index.mcidx","--src-root",".",
        "-I.","-Iinclude","-Isrc","-Ithird_party","-Ithird_party/imgui","-Ithird_party/imgui/backends",
        "-Ithird_party/imgui/misc/freetype","-Ithird_party/stb","-I/usr/include/SDL2",NULL};
    FILE *script = open_file("bench.script","w");
    fputs("bench_views views.csv\nquit\n",script);
    finish(script);
    const char *keys[] = {"HOME","TMPDIR","XDG_CONFIG_HOME","XDG_CACHE_HOME","XDG_STATE_HOME",NULL};
    for (int i = 0; keys[i]; i++) if (setenv(keys[i],work,1)) err(1,"setenv");
    if (setenv("MC_DEBUG","1",1) || setenv("MC_NO_CACHE","0",1) || setenv("LC_ALL","C",1) ||
        setenv("GIT_CEILING_DIRECTORIES",scratch,1)) err(1,"setenv");
    Run r = {0};
    r.perf = probe((const char *[]){"perf","stat","-x;","-o","perf.csv","-e","instructions","--","true",NULL});
    r.timer = probe((const char *[]){"time","-f","%M","-o","rss","true",NULL});
    if (!r.perf) puts("  perf stat instructions: unavailable");
    if (!r.timer) puts("  RSS: unavailable");
    if (!gui) puts("  GUI layout/first frame/input/frame tails: unavailable (disabled or no display)");
    for (int t = 0; t <= trials; t++) {
        clear(".managerc_tucache");
        if (tus) copy("original",edit);
        const char *phases[] = {tus ? "cold" : "full","warm","incremental"};
        for (int i = 0; i < (tus ? 3 : 1); i++) {
            if (i == 2) {
                FILE *f = open_file(edit,"a");
                fputs("\n\n",f); // change size even on coarse clocks
                finish(f);
            }
            discard("index.mcidx");
            int hits = measure(&r,phases[i],args);
            if (tus) sample(&r,phases[i],"TU_hits",hits);
            if ((i == 1 && hits != tus) || (i == 2 && hits == tus))
                errx(1,"%s: unexpected cache hits %d/%d",phases[i],hits,tus);
        }
        discard("bench.spall");
        measure(&r,"headless",(const char *[]){viewer,data,"--prof-out","bench.spall","--headless-check",NULL});
        profile(&r,viewer);
        if (gui) {
            discard("views.csv");
            measure(&r,"gui",(const char *[]){viewer,data,"--prof-out","bench.spall","--script","bench.script",NULL});
            views(&r);
        }
        if (!t) for (int i = 0; i < r.count; i++) r.items[i].n = 0; // discard warmup
    }
    for (int i = 0; i < r.count; i++) { report(r.items[i]); free(r.items[i].v); }
}

int main(int argc, char **argv) {
    const struct option opts[] = {{"trials",1,0,'t'},{"build",1,0,'b'},{"ramshackle",1,0,'r'},
        {"only-ramshackle",0,0,'o'},{"no-gui",0,0,'n'},{"help",0,0,'h'},{0}};
    const char *build = "unavailable (prebuilt binaries)", *ram = getenv("RAMSHACKLE");
    int only = 0, gui = enabled("DISPLAY") || enabled("WAYLAND_DISPLAY") || enabled("SDL_VIDEODRIVER");
    long trials = 5;
    int c;
    while ((c = getopt_long(argc,argv,"h",opts,NULL)) != -1) {
        char *end;
        switch (c) {
        case 't': trials = strtol(optarg,&end,10);
            if (*end || trials < 1 || trials >= INT_MAX) errx(2,"--trials must be positive");
            break;
        case 'b': build = optarg; break;
        case 'r': ram = optarg; break;
        case 'o': only = 1; break;
        case 'n': gui = 0; break;
        case 'h': puts("Benchmark prebuilt ManagerC binaries (one warmup, five trials by default).\n"
                       "bench_gate [--build LABEL] [--trials N] [--no-gui] [--ramshackle PATH] [--only-ramshackle]"); return 0;
        default: return 2;
        }
    }
    if (optind < argc) errx(2,"unexpected argument: %s",argv[optind]);
    char repo[PATH_MAX], project[PATH_MAX], tmp[PATH_MAX];
    struct stat st;
    int found = realpath(ram ? ram : "Ramshackle",project) && !stat(project,&st) && S_ISDIR(st.st_mode);
    if (!realpath(enabled("TMPDIR") ? getenv("TMPDIR") : "/tmp",tmp)) err(1,"TMPDIR");
    // Installed in build/test/ or bin/; allow standalone builds run from the repository root.
    if (!realpath("/proc/self/exe",repo)) err(1,"executable");
    *strrchr(repo,'/') = 0;
    char *slash = strrchr(repo,'/');
    if (slash && !strcmp(slash,"/test")) {
        *slash = 0;
        slash = strrchr(repo,'/');
        if (slash && !strcmp(slash,"/build")) *slash = 0;
    } else if (slash && !strcmp(slash,"/bin")) {
        *slash = 0;
    } else if (!getcwd(repo,sizeof repo)) {
        err(1,"getcwd");
    }
    if (chdir(repo)) err(1,"%s",repo);
    OsProcResult rev = run((const char *[]){"git","rev-parse","--short","HEAD",NULL});
    rev.out[strcspn(rev.out,"\n")] = 0;
    time_t t = time(NULL);
    char stamp[64];
    strftime(stamp,sizeof stamp,"%FT%T%z",localtime(&t));
    printf("%.22s:%s rev=%s build=%s warmup=1 trials=%ld\n",stamp,stamp+22,
           rev.exit_code || !*rev.out ? "unavailable" : rev.out,build,trials);
    os_proc_free(&rev);
    join(scratch,tmp,"managerc-bench-XXXXXX");
    if (!mkdtemp(scratch)) err(1,"mkdtemp");
    atexit(cleanup);
    if (!only) benchmark(repo,repo,trials,gui);
    if (found) benchmark(project,repo,trials,gui);
    else puts("Ramshackle: unavailable (not found)");
    return 0;
}
