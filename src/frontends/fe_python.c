#include "frontend.h"
#include "core.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int py_matches_path(const char *path) {
    size_t lp = strlen(path);
    return lp >= 3 && !strcmp(path + lp - 3, ".py");
}

static int is_id_start(char c) { return isalpha((unsigned char)c) || c == '_'; }
static int is_id_char(char c)  { return isalnum((unsigned char)c) || c == '_'; }

static void py_rel_sid(const char *src_root, const char *path, char *out, size_t cap) {
    const char *rel = path;
    if (src_root && src_root[0]) {
        size_t rl = strlen(src_root);
#ifdef _WIN32
        if (_strnicmp(path, src_root, rl) == 0 && (path[rl] == '/' || path[rl] == '\\')) rel = path + rl + 1;
#else
        if (strncmp(path, src_root, rl) == 0 && path[rl] == '/') rel = path + rl + 1;
#endif
    }
    snprintf(out, cap, "file:%s", rel);
}

static int count_indent(const char *s) {
    int n = 0;
    while (*s == ' ' || *s == '\t') { n += (*s == '\t') ? 4 : 1; s++; }
    return n;
}

typedef struct {
    McMappedLines ml;
    uint32_t file_idx;
    char file_sid[256];
} PyFile;

typedef struct {
    uint32_t fn_idx;
    uint32_t file_slot;
    uint32_t start_line;
    uint32_t end_line;
    uint32_t class_struct_idx;
} PyFnSpan;

static PyFile load_py_file(const char *path) {
    PyFile pf;
    memset(&pf, 0, sizeof(pf));
    mc_mmap_open_lines(path, &pf.ml);
    return pf;
}

static void free_py_file(PyFile *pf) {
    mc_mmap_close_lines(&pf->ml);
}

static int is_py_keyword(const char *w) {
    static const char *kws[] = {
        "if","elif","else","for","while","with","return","yield","assert","print",
        "range","len","int","str","float","bool","list","dict","set","tuple",
        "isinstance","hasattr","getattr","setattr","super","type","enumerate",
        "zip","map","filter","sorted","min","max","sum","any","all","open",NULL
    };
    for (int i = 0; kws[i]; i++) if (!strcmp(w, kws[i])) return 1;
    return 0;
}

/* Find the first top-level assignment '=' on a Python statement line (ignoring ==, !=, <=, >=, and quotes). */
static const char *find_py_assign_eq(const char *p) {
    int paren = 0;
    char quote = 0;
    for (const char *s = p; *s && *s != '#'; s++) {
        if (quote) {
            if (*s == '\\' && s[1]) { s++; continue; }
            if (*s == quote) quote = 0;
            continue;
        }
        if (*s == '"' || *s == '\'') { quote = *s; continue; }
        if (*s == '(' || *s == '[' || *s == '{') paren++;
        else if (*s == ')' || *s == ']' || *s == '}') { if (paren > 0) paren--; }
        else if (*s == '=' && paren == 0) {
            char prev = (s > p) ? s[-1] : ' ';
            if (s[1] != '=' && prev != '!' && prev != '<' && prev != '>') return s;
            if (s[1] == '=') s++;
        }
    }
    return NULL;
}

static int py_index_files(const IRBuilder *ir, const char **files, uint32_t nfiles, const char *src_root) {
    if (!ir || !files || nfiles == 0) return 0;

    PyFile *pfs = (PyFile *)calloc(nfiles, sizeof(PyFile));
    PyFnSpan *spans = NULL;
    uint32_t nspans = 0, cap_spans = 0;

    /* Pass 1: Extract classes & functions with indentation-based line spans */
    for (uint32_t fi = 0; fi < nfiles; fi++) {
        if ((fi & 31u) == 31u || fi + 1 == nfiles) {
            printf("introspect: progress %u/%u\n", fi + 1, nfiles);
            fflush(stdout);
        }
        pfs[fi] = load_py_file(files[fi]);
        if (pfs[fi].ml.nlines == 0) continue;

        py_rel_sid(src_root, files[fi], pfs[fi].file_sid, sizeof(pfs[fi].file_sid));
        pfs[fi].file_idx = ir->add_file(ir->ctx, files[fi], pfs[fi].file_sid, 0);

        uint32_t cur_class = INDEX_INVALID_IDX;
        int cur_class_indent = -1;
        uint32_t cur_class_field_off = 0;

        for (uint32_t ln = 0; ln < pfs[fi].ml.nlines; ln++) {
            char raw[2048];
            mc_line_copy(pfs[fi].ml.lines[ln], raw, sizeof(raw));
            int ind = count_indent(raw);
            const char *p = raw;
            while (*p == ' ' || *p == '\t') p++;
            if (!*p || *p == '#') continue;

            if (cur_class != INDEX_INVALID_IDX && ind <= cur_class_indent) {
                cur_class = INDEX_INVALID_IDX;
                cur_class_indent = -1;
            }

            if (strncmp(p, "class ", 6) == 0) {
                const char *q = p + 6;
                while (*q == ' ') q++;
                char cname[128]; size_t k = 0;
                while (*q && is_id_char(*q) && k + 1 < sizeof(cname)) cname[k++] = *q++;
                cname[k] = '\0';
                if (cname[0]) {
                    cur_class = ir->add_struct(ir->ctx, cname, pfs[fi].file_idx, pfs[fi].file_sid,
                                               ln + 1, 0, 8, cname[0] != '_');
                    cur_class_indent = ind;
                    cur_class_field_off = 0;
                }
            } else if (strncmp(p, "def ", 4) == 0 || strncmp(p, "async def ", 10) == 0) {
                const char *q = (p[0] == 'a') ? (p + 10) : (p + 4);
                while (*q == ' ') q++;
                char fname[128]; size_t k = 0;
                while (*q && is_id_char(*q) && k + 1 < sizeof(fname)) fname[k++] = *q++;
                fname[k] = '\0';
                if (!fname[0]) continue;

                /* Find end_line by scanning until indentation returns to <= ind */
                uint32_t end_ln = ln + 1;
                for (uint32_t j = ln + 1; j < pfs[fi].ml.nlines; j++) {
                    McLineView jv = pfs[fi].ml.lines[j];
                    uint32_t ji = 0;
                    int jind = 0;
                    while (ji < jv.len && (jv.ptr[ji] == ' ' || jv.ptr[ji] == '\t')) {
                        jind += (jv.ptr[ji] == '\t') ? 4 : 1;
                        ji++;
                    }
                    if (ji >= jv.len || jv.ptr[ji] == '#') continue;
                    if (jind <= ind) break;
                    end_ln = j + 1;
                }

                char sig[256];
                snprintf(sig, sizeof(sig), "%.*s", (int)sizeof(sig) - 1, p);
                int is_priv = (fname[0] == '_' && fname[1] != '_');
                uint32_t fn = ir->add_func(ir->ctx, fname, pfs[fi].file_idx, pfs[fi].file_sid,
                                           ln + 1, end_ln, sig, !is_priv, is_priv);
                if (nspans >= cap_spans) {
                    cap_spans = cap_spans ? cap_spans * 2 : 128;
                    spans = (PyFnSpan *)realloc(spans, cap_spans * sizeof(PyFnSpan));
                }
                spans[nspans++] = (PyFnSpan){ fn, fi, ln + 1, end_ln, cur_class };
            } else if (cur_class != INDEX_INVALID_IDX) {
                /* Extract single, annotated, or tuple-unpacked `self.a, self.b = ...` fields on the LHS */
                const char *eq = find_py_assign_eq(p);
                if (eq) {
                    for (const char *s = p; s < eq; s++) {
                        if (strncmp(s, "self.", 5) == 0 && (s == p || !is_id_char(s[-1]))) {
                            const char *q = s + 5;
                            char fld[128]; size_t k = 0;
                            while (q < eq && is_id_char(*q) && k + 1 < sizeof(fld)) fld[k++] = *q++;
                            fld[k] = '\0';
                            if (fld[0] && *q != '(' && *q != '.') {
                                ir->add_field(ir->ctx, cur_class, fld, "py_obj", cur_class_field_off, 8);
                                cur_class_field_off += 8;
                            }
                            s = q - 1;
                        }
                    }
                }
            }
        }
    }

    /* Pass 2: Extract CALL and self.field READ/MUTATE edges */
    for (uint32_t s = 0; s < nspans; s++) {
        PyFile *pf = &pfs[spans[s].file_slot];
        uint32_t from_fn = spans[s].fn_idx;
        for (uint32_t ln = spans[s].start_line + 1; ln <= spans[s].end_line && ln <= pf->ml.nlines; ln++) {
            char raw[2048];
            mc_line_copy(pf->ml.lines[ln - 1], raw, sizeof(raw));
            const char *p = raw;
            while (*p == ' ' || *p == '\t') p++;
            if (!*p || *p == '#') continue;

            const char *assign_eq = find_py_assign_eq(p);
            for (const char *q = p; *q && *q != '#'; q++) {
                if (is_id_start(*q)) {
                    const char *start = q;
                    char id[128]; size_t k = 0;
                    while (*q && is_id_char(*q) && k + 1 < sizeof(id)) id[k++] = *q++;
                    id[k] = '\0';
                    if (*q == '(' && id[0] && !is_py_keyword(id)) {
                        uint32_t to_fn = ir->find_func(ir->ctx, id);
                        if (to_fn != INDEX_INVALID_IDX && to_fn != from_fn) {
                            ir->add_edge(ir->ctx, EDGE_CALL, from_fn, to_fn,
                                         INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, id);
                        }
                    } else if (!strcmp(id, "self") && *q == '.' && spans[s].class_struct_idx != INDEX_INVALID_IDX) {
                        q++;
                        char fld[128]; size_t fk = 0;
                        while (*q && is_id_char(*q) && fk + 1 < sizeof(fld)) fld[fk++] = *q++;
                        fld[fk] = '\0';
                        if (fld[0] && *q != '(') {
                            int is_w = (assign_eq != NULL && start < assign_eq);
                            uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
                            if (ir->find_field(ir->ctx, fld, &sidx, &fidx)) {
                                ir->add_edge(ir->ctx, is_w ? EDGE_MUTATE : EDGE_READ,
                                             from_fn, INDEX_INVALID_IDX, sidx, fidx, ln, fld);
                            }
                        }
                    }
                    if (q > start) q--;
                }
            }
        }
    }

    for (uint32_t fi = 0; fi < nfiles; fi++) free_py_file(&pfs[fi]);
    free(pfs);
    free(spans);
    return (int)nfiles;
}

const LangFrontend g_fe_python = {
    "python",
    py_matches_path,
    py_index_files
};
