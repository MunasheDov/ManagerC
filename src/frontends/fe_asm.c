#include "frontend.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int has_ext_ci(const char *path, const char *ext) {
    size_t lp = strlen(path), le = strlen(ext);
    if (lp < le) return 0;
    const char *p = path + lp - le;
    for (size_t i = 0; i < le; i++) {
        if (tolower((unsigned char)p[i]) != tolower((unsigned char)ext[i])) return 0;
    }
    return 1;
}

static int asm_matches_path(const char *path) {
    return has_ext_ci(path, ".asm") || has_ext_ci(path, ".inc") ||
           has_ext_ci(path, ".s")   || has_ext_ci(path, ".uasm");
}

static int is_ident_start(char c) {
    return isalpha((unsigned char)c) || c == '_';
}

static int is_ident_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

static void make_rel_sid(const char *src_root, const char *path, char *out, size_t cap) {
    const char *rel = path;
    if (src_root && src_root[0]) {
        size_t rl = strlen(src_root);
        if (strncmp(path, src_root, rl) == 0 && path[rl] == '/') rel = path + rl + 1;
    }
    snprintf(out, cap, "file:%s", rel);
}

static void basename_no_ext(const char *path, char *out, size_t cap) {
    const char *sl = strrchr(path, '/');
    const char *b = sl ? sl + 1 : path;
    const char *dot = strrchr(b, '.');
    size_t len = dot ? (size_t)(dot - b) : strlen(b);
    if (len >= cap) len = cap - 1;
    memcpy(out, b, len);
    out[len] = '\0';
}

/* Evaluate simple count expressions like "512*64", "32*4096", "16384", "1" */
static uint32_t eval_simple_count(const char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    if (!*s) return 1;
    unsigned long acc = strtoul(s, (char **)&s, 0);
    if (acc == 0) return 1;
    while (*s) {
        while (*s && isspace((unsigned char)*s)) s++;
        if (*s == '*') {
            s++;
            while (*s && isspace((unsigned char)*s)) s++;
            unsigned long rhs = strtoul(s, (char **)&s, 0);
            if (rhs > 0) acc *= rhs;
        } else {
            break;
        }
    }
    return (acc > 0x7fffffffUL) ? 0x7fffffffU : (uint32_t)acc;
}

/* Measure byte size and optional string preview of a `db`/`dw`/`dd`/`dq` initializer list. */
static uint32_t eval_data_init(const char *s, uint32_t elem_sz, char *str_preview, size_t preview_cap) {
    if (str_preview && preview_cap > 0) str_preview[0] = '\0';
    while (*s && isspace((unsigned char)*s)) s++;
    if (!*s) return elem_sz;
    uint32_t total = 0;
    size_t plen = 0;
    int truncated = 0;
    while (*s) {
        while (*s && (isspace((unsigned char)*s) || *s == ',')) s++;
        if (!*s) break;
        if (*s == '"' || *s == '\'') {
            char q = *s++;
            const char *st = s;
            uint32_t slen = 0;
            while (*s && *s != q) {
                if (*s == '\\' && s[1]) { s += 2; slen++; }
                else { s++; slen++; }
            }
            if (str_preview && preview_cap > 5 && slen > 0) {
                size_t raw_len = (size_t)(s - st);
                if (plen == 0) str_preview[plen++] = '"';
                size_t max_content = preview_cap - 4; /* room for closing '"' + ".." + '\0' */
                for (size_t k = 0; k < raw_len; k++) {
                    if (plen < max_content) {
                        str_preview[plen++] = st[k];
                    } else {
                        truncated = 1;
                        break;
                    }
                }
            }
            if (*s == q) s++;
            total += slen * elem_sz;
        } else {
            /* Single numeric/expression item until next comma */
            while (*s && *s != ',') s++;
            total += elem_sz;
        }
    }
    if (plen > 0 && str_preview) {
        if (truncated && plen + 3 < preview_cap) {
            str_preview[plen++] = '.';
            str_preview[plen++] = '.';
        }
        if (plen + 1 < preview_cap) str_preview[plen++] = '"';
        str_preview[plen] = '\0';
    }
    return total ? total : elem_sz;
}
/* Check if token is a NASM/GAS data reservation or definition directive.
   Returns element size in bytes (1/2/4/8), or 0 if not a data directive. */
static uint32_t data_directive_size(const char *tok, int *is_res) {
    *is_res = 0;
    if (!strcasecmp(tok, "resb") || !strcasecmp(tok, ".space") || !strcasecmp(tok, ".skip")) { *is_res = 1; return 1; }
    if (!strcasecmp(tok, "resw")) { *is_res = 1; return 2; }
    if (!strcasecmp(tok, "resd")) { *is_res = 1; return 4; }
    if (!strcasecmp(tok, "resq")) { *is_res = 1; return 8; }
    if (!strcasecmp(tok, "resy")) { *is_res = 1; return 32; }
    if (!strcasecmp(tok, "resz")) { *is_res = 1; return 64; }
    if (!strcasecmp(tok, "db") || !strcasecmp(tok, ".byte") || !strcasecmp(tok, ".ascii") || !strcasecmp(tok, ".asciz")) return 1;
    if (!strcasecmp(tok, "dw") || !strcasecmp(tok, ".word") || !strcasecmp(tok, ".short")) return 2;
    if (!strcasecmp(tok, "dd") || !strcasecmp(tok, ".long") || !strcasecmp(tok, ".int")) return 4;
    if (!strcasecmp(tok, "dq") || !strcasecmp(tok, ".quad")) return 8;
    return 0;
}

static int is_asm_register(const char *w) {
    static const char *regs[] = {
        "rax","rbx","rcx","rdx","rsi","rdi","rbp","rsp","rip",
        "r8","r9","r10","r11","r12","r13","r14","r15",
        "eax","ebx","ecx","edx","esi","edi","ebp","esp",
        "ax","bx","cx","dx","si","di","bp","sp",
        "al","bl","cl","dl","ah","bh","ch","dh","sil","dil","bpl","spl",
        "r8d","r9d","r10d","r11d","r12d","r13d","r14d","r15d",
        "r8b","r9b","r10b","r11b","r12b","r13b","r14b","r15b",
        "xmm0","xmm1","xmm2","xmm3","xmm4","xmm5","xmm6","xmm7",
        "ymm0","ymm1","ymm2","ymm3","zmm0","zmm1",
        "rel","byte","word","dword","qword","ptr","abs","short","near",
        NULL
    };
    for (int i = 0; regs[i]; i++) if (!strcasecmp(w, regs[i])) return 1;
    return 0;
}

typedef struct {
    char **lines;
    uint32_t nlines;
    uint32_t file_idx;
    char file_sid[256];
} AsmFile;

typedef struct {
    uint32_t fn_idx;
    uint32_t file_slot;
    uint32_t start_line;
    uint32_t end_line;
} AsmFnSpan;

static AsmFile load_asm_file(const char *path) {
    AsmFile af;
    memset(&af, 0, sizeof(af));
    FILE *f = fopen(path, "r");
    if (!f) return af;
    uint32_t cap = 128;
    af.lines = (char **)malloc(cap * sizeof(char *));
    char buf[1024];
    while (fgets(buf, sizeof(buf), f)) {
        size_t len = strlen(buf);
        while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = '\0';
        if (af.nlines >= cap) {
            cap *= 2;
            af.lines = (char **)realloc(af.lines, cap * sizeof(char *));
        }
        af.lines[af.nlines++] = strdup(buf);
    }
    fclose(f);
    return af;
}

static void free_asm_file(AsmFile *af) {
    for (uint32_t i = 0; i < af->nlines; i++) free(af->lines[i]);
    free(af->lines);
    af->lines = NULL;
    af->nlines = 0;
}

static void strip_asm_comment(const char *src, char *dst, size_t cap) {
    size_t j = 0;
    int in_sq = 0, in_dq = 0;
    for (size_t i = 0; src[i] && j + 1 < cap; i++) {
        char c = src[i];
        if (c == '\'' && !in_dq) in_sq = !in_sq;
        else if (c == '"' && !in_sq) in_dq = !in_dq;
        else if (!in_sq && !in_dq && (c == ';' || (c == '/' && src[i + 1] == '/'))) break;
        dst[j++] = c;
    }
    while (j > 0 && isspace((unsigned char)dst[j - 1])) j--;
    dst[j] = '\0';
}

static int asm_index_files(const IRBuilder *ir, const char **files, uint32_t nfiles, const char *src_root) {
    if (!ir || !files || nfiles == 0) return 0;

    AsmFile *afs = (AsmFile *)calloc(nfiles, sizeof(AsmFile));
    AsmFnSpan *spans = NULL;
    uint32_t nspans = 0, cap_spans = 0;

    /* Pass 1: Register files, data structs/fields, and functions/macros */
    for (uint32_t fi = 0; fi < nfiles; fi++) {
        afs[fi] = load_asm_file(files[fi]);
        if (afs[fi].nlines == 0) continue;

        make_rel_sid(src_root, files[fi], afs[fi].file_sid, sizeof(afs[fi].file_sid));
        int is_hdr = has_ext_ci(files[fi], ".inc");
        afs[fi].file_idx = ir->add_file(ir->ctx, files[fi], afs[fi].file_sid, is_hdr);

        uint32_t data_struct = INDEX_INVALID_IDX;
        uint32_t data_off = 0;
        uint32_t rodata_struct = INDEX_INVALID_IDX;
        uint32_t rodata_off = 0;
        int in_rodata = 0;
        uint32_t cur_struc = INDEX_INVALID_IDX;
        uint32_t struc_off = 0;

        /* Track pending function spans in this file so we can set end_line accurately */
        int cur_span = -1;
        int in_macro = 0;

        for (uint32_t ln = 0; ln < afs[fi].nlines; ln++) {
            char line[1024];
            strip_asm_comment(afs[fi].lines[ln], line, sizeof(line));
            char *p = line;
            while (*p && isspace((unsigned char)*p)) p++;
            if (!*p) continue;

            /* NASM struc / endstruc */
            if (!strncasecmp(p, "struc ", 6) || !strncasecmp(p, "struc\t", 6)) {
                char *q = p + 6;
                while (*q && isspace((unsigned char)*q)) q++;
                char sname[128]; size_t k = 0;
                while (*q && is_ident_char(*q) && k + 1 < sizeof(sname)) sname[k++] = *q++;
                sname[k] = '\0';
                if (sname[0]) {
                    cur_struc = ir->add_struct(ir->ctx, sname, afs[fi].file_idx, afs[fi].file_sid, ln + 1, 0, 8, 1);
                    struc_off = 0;
                }
                continue;
            }
            if (!strncasecmp(p, "endstruc", 8) && (p[8] == '\0' || isspace((unsigned char)p[8]))) {
                cur_struc = INDEX_INVALID_IDX;
                continue;
            }

            /* NASM %macro / %endmacro */
            if (!strncasecmp(p, "%macro ", 7) || !strncasecmp(p, "%macro\t", 7)) {
                if (cur_span >= 0 && !in_macro) {
                    spans[cur_span].end_line = (ln > spans[cur_span].start_line) ? ln : spans[cur_span].start_line;
                    cur_span = -1;
                }
                char *q = p + 7;
                while (*q && isspace((unsigned char)*q)) q++;
                char mname[128]; size_t k = 0;
                while (*q && is_ident_char(*q) && k + 1 < sizeof(mname)) mname[k++] = *q++;
                mname[k] = '\0';
                if (mname[0]) {
                    char sig[256];
                    snprintf(sig, sizeof(sig), "macro %s", p + 7);
                    uint32_t fn = ir->add_func(ir->ctx, mname, afs[fi].file_idx, afs[fi].file_sid,
                                               ln + 1, ln + 1, sig, 1, 0);
                    if (nspans >= cap_spans) {
                        cap_spans = cap_spans ? cap_spans * 2 : 128;
                        spans = (AsmFnSpan *)realloc(spans, cap_spans * sizeof(AsmFnSpan));
                    }
                    cur_span = (int)nspans;
                    spans[nspans++] = (AsmFnSpan){ fn, fi, ln + 1, ln + 1 };
                    in_macro = 1;
                }
                continue;
            }
            if (!strncasecmp(p, "%endmacro", 9)) {
                if (cur_span >= 0 && in_macro) {
                    spans[cur_span].end_line = ln + 1;
                    cur_span = -1;
                }
                in_macro = 0;
                continue;
            }

            /* Section directives end any open function span and track .rodata vs mutable data */
            if (!strncasecmp(p, "section ", 8) || !strncasecmp(p, ".section ", 9) ||
                !strncasecmp(p, ".data", 5) || !strncasecmp(p, ".bss", 4) || !strncasecmp(p, ".rodata", 7) ||
                !strncasecmp(p, ".text", 5)) {
                if (cur_span >= 0 && !in_macro) {
                    spans[cur_span].end_line = (ln > spans[cur_span].start_line) ? ln : spans[cur_span].start_line;
                    cur_span = -1;
                }
                if (strstr(p, "rodata") || strstr(p, "RODATA")) in_rodata = 1;
                else if (strstr(p, "bss") || strstr(p, "data") || strstr(p, "text")) in_rodata = 0;
                continue;
            }

            /* Check for label: `ident:` (skip local `.foo:` labels unless inside struc) */
            if (is_ident_start(*p) || (cur_struc != INDEX_INVALID_IDX && *p == '.')) {
                char *q = p;
                if (*q == '.') q++;
                char lname[128]; size_t k = 0;
                while (*q && is_ident_char(*q) && k + 1 < sizeof(lname)) lname[k++] = *q++;
                lname[k] = '\0';
                if (*q == ':' && q[1] != ':' && lname[0]) {
                    char *after = q + 1;
                    while (*after && isspace((unsigned char)*after)) after++;
                    char dir[32]; size_t dk = 0;
                    char *ad = after;
                    while (*ad && !isspace((unsigned char)*ad) && dk + 1 < sizeof(dir)) dir[dk++] = *ad++;
                    dir[dk] = '\0';

                    int is_res = 0;
                    uint32_t dsz = data_directive_size(dir, &is_res);
                    if (dsz > 0) {
                        uint32_t total_b = dsz;
                        char tbuf[128];
                        if (is_res) {
                            uint32_t cnt = eval_simple_count(ad);
                            total_b = dsz * cnt;
                            if (cnt > 1) snprintf(tbuf, sizeof(tbuf), "%s[%u]", dir, cnt);
                            else snprintf(tbuf, sizeof(tbuf), "%s", dir);
                        } else {
                            char sprev[128] = {0};
                            total_b = eval_data_init(ad, dsz, sprev, sizeof(sprev));
                            if (sprev[0]) snprintf(tbuf, sizeof(tbuf), "%s", sprev);
                            else if (total_b > dsz) snprintf(tbuf, sizeof(tbuf), "%s[%u]", dir, total_b / dsz);
                            else snprintf(tbuf, sizeof(tbuf), "%s", dir);
                        }

                        if (cur_struc != INDEX_INVALID_IDX) {
                            ir->add_field(ir->ctx, cur_struc, lname, tbuf, struc_off, total_b);
                            struc_off += total_b;
                        } else if (in_rodata) {
                            if (rodata_struct == INDEX_INVALID_IDX) {
                                char bname[128], dname[160];
                                basename_no_ext(files[fi], bname, sizeof(bname));
                                snprintf(dname, sizeof(dname), "%s_rodata", bname);
                                rodata_struct = ir->add_struct(ir->ctx, dname, afs[fi].file_idx, afs[fi].file_sid,
                                                               ln + 1, 0, 1, 1);
                                rodata_off = 0;
                            }
                            ir->add_field(ir->ctx, rodata_struct, lname, tbuf, rodata_off, total_b);
                            rodata_off += total_b;
                        } else {
                            if (data_struct == INDEX_INVALID_IDX) {
                                char bname[128], dname[160];
                                basename_no_ext(files[fi], bname, sizeof(bname));
                                snprintf(dname, sizeof(dname), "%s_data", bname);
                                data_struct = ir->add_struct(ir->ctx, dname, afs[fi].file_idx, afs[fi].file_sid,
                                                             ln + 1, 0, 8, 1);
                                data_off = 0;
                            }
                            ir->add_field(ir->ctx, data_struct, lname, tbuf, data_off, total_b);
                            data_off += total_b;
                        }
                        continue;
                    }

                    /* Inside macro, labels are local implementation details */
                    if (in_macro || cur_struc != INDEX_INVALID_IDX) continue;

                    /* Top-level code label -> function */
                    if (cur_span >= 0) {
                        spans[cur_span].end_line = (ln > spans[cur_span].start_line) ? ln : spans[cur_span].start_line;
                    }
                    int is_entry = (!strcmp(lname, "entry") || !strcmp(lname, "_start") ||
                                    !strcmp(lname, "main") || !strcmp(lname, "efi_main"));
                    char sig[160];
                    snprintf(sig, sizeof(sig), "asm %s:", lname);
                    uint32_t fn = ir->add_func(ir->ctx, lname, afs[fi].file_idx, afs[fi].file_sid,
                                               ln + 1, ln + 1, sig, is_entry ? 1 : 1, 0);
                    if (nspans >= cap_spans) {
                        cap_spans = cap_spans ? cap_spans * 2 : 128;
                        spans = (AsmFnSpan *)realloc(spans, cap_spans * sizeof(AsmFnSpan));
                    }
                    cur_span = (int)nspans;
                    spans[nspans++] = (AsmFnSpan){ fn, fi, ln + 1, ln + 1 };
                }
            }
        }
        if (cur_span >= 0) {
            spans[cur_span].end_line = afs[fi].nlines;
        }
    }

    /* Update end_line on functions via a second add_func (idempotent merge in introspect.c) */
    for (uint32_t s = 0; s < nspans; s++) {
        AsmFile *af = &afs[spans[s].file_slot];
        /* Re-extract name from start_line */
        char line[1024];
        strip_asm_comment(af->lines[spans[s].start_line - 1], line, sizeof(line));
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (!strncasecmp(p, "%macro ", 7) || !strncasecmp(p, "%macro\t", 7)) {
            p += 7;
            while (*p && isspace((unsigned char)*p)) p++;
        }
        char nm[128]; size_t k = 0;
        while (*p && is_ident_char(*p) && k + 1 < sizeof(nm)) nm[k++] = *p++;
        nm[k] = '\0';
        if (nm[0]) {
            ir->add_func(ir->ctx, nm, af->file_idx, af->file_sid,
                         spans[s].start_line, spans[s].end_line, NULL, 1, 0);
        }
    }

    /* Pass 2: Extract CALL, READ, and MUTATE edges inside every function/macro span */
    for (uint32_t s = 0; s < nspans; s++) {
        AsmFile *af = &afs[spans[s].file_slot];
        uint32_t from_fn = spans[s].fn_idx;
        for (uint32_t ln = spans[s].start_line; ln <= spans[s].end_line && ln <= af->nlines; ln++) {
            char line[1024];
            strip_asm_comment(af->lines[ln - 1], line, sizeof(line));
            char *p = line;
            while (*p && isspace((unsigned char)*p)) p++;
            if (!*p || *p == '%') continue;

            /* Read mnemonic */
            char mn[32]; size_t mk = 0;
            while (*p && !isspace((unsigned char)*p) && *p != ':' && mk + 1 < sizeof(mn)) mn[mk++] = *p++;
            mn[mk] = '\0';
            if (*p == ':') continue; /* label line */
            while (*p && isspace((unsigned char)*p)) p++;

            /* Direct call / branch to function or macro */
            if (!strcasecmp(mn, "call") || !strcasecmp(mn, "bl") || !strcasecmp(mn, "jmp")) {
                char tgt[128]; size_t tk = 0;
                char *q = p;
                if (!strncasecmp(q, "rel ", 4)) { q += 4; while (*q && isspace((unsigned char)*q)) q++; }
                if (is_ident_start(*q)) {
                    while (*q && is_ident_char(*q) && tk + 1 < sizeof(tgt)) tgt[tk++] = *q++;
                    tgt[tk] = '\0';
                    if (tgt[0] && !is_asm_register(tgt)) {
                        uint32_t to_fn = ir->find_func(ir->ctx, tgt);
                        if (to_fn != INDEX_INVALID_IDX || !strcasecmp(mn, "call") || !strcasecmp(mn, "bl")) {
                            ir->add_edge(ir->ctx, EDGE_CALL, from_fn, to_fn,
                                         INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, tgt);
                        }
                    }
                }
            } else if (is_ident_start(mn[0])) {
                /* Check if mnemonic itself is a %macro invocation */
                uint32_t to_fn = ir->find_func(ir->ctx, mn);
                if (to_fn != INDEX_INVALID_IDX && to_fn != from_fn) {
                    ir->add_edge(ir->ctx, EDGE_CALL, from_fn, to_fn,
                                 INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, mn);
                }
            }

            /* Scan memory operand brackets `[...]` for READ/MUTATE to data fields */
            char *comma = strchr(p, ',');
            int is_write_op = (!strcasecmp(mn, "mov") || !strcasecmp(mn, "add") || !strcasecmp(mn, "sub") ||
                               !strcasecmp(mn, "or") || !strcasecmp(mn, "and") || !strcasecmp(mn, "xor") ||
                               !strcasecmp(mn, "inc") || !strcasecmp(mn, "dec") || !strcasecmp(mn, "xchg") ||
                               !strcasecmp(mn, "movzx") || !strcasecmp(mn, "movsx"));
            for (char *b = strchr(p, '['); b; b = strchr(b + 1, '[')) {
                char *eb = strchr(b + 1, ']');
                if (!eb) break;
                int lhs = (!comma && (!strcasecmp(mn, "inc") || !strcasecmp(mn, "dec"))) ||
                          (comma && b < comma && is_write_op);
                char *q = b + 1;
                while (q < eb) {
                    if (is_ident_start(*q)) {
                        char sym[128]; size_t sk = 0;
                        while (q < eb && is_ident_char(*q) && sk + 1 < sizeof(sym)) sym[sk++] = *q++;
                        sym[sk] = '\0';
                        if (sym[0] && !is_asm_register(sym)) {
                            uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
                            if (ir->find_field(ir->ctx, sym, &sidx, &fidx)) {
                                ir->add_edge(ir->ctx, lhs ? EDGE_MUTATE : EDGE_READ,
                                             from_fn, INDEX_INVALID_IDX, sidx, fidx, ln, sym);
                            }
                        }
                    } else {
                        q++;
                    }
                }
            }
        }
    }

    for (uint32_t fi = 0; fi < nfiles; fi++) free_asm_file(&afs[fi]);
    free(afs);
    free(spans);
    return (int)nfiles;
}

const LangFrontend g_fe_asm = {
    "asm",
    asm_matches_path,
    asm_index_files
};
