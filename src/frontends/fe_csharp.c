/*
 * C# + Unity frontend for ManagerC (implements LangFrontend from frontend.h).
 *
 * Extracts:
 *  - Classes, structs, records, interfaces, enums (including nested types)
 *  - Fields & properties with realistic byte sizes, [SerializeField] tagging,
 *    and base type tracking (: MonoBehaviour, : ScriptableObject, etc.)
 *  - Methods (block-bodied and expression-bodied =>) with accurate line spans
 *    and Unity lifecycle hook recognition (Awake, Start, Update, FixedUpdate, etc.)
 *  - O(1) hashed CALL / READ / MUTATE edge resolution across classes & files
 *  - Unity Inspector wiring: maps .cs.meta GUIDs -> .prefab / .unity / .asset
 *    m_Script attachments (adds an [Inspector] summary field to attached classes)
 *    and UnityEvent m_MethodName callbacks.
 */

#include "frontend.h"
#include "core.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int has_ext_ci(const char *path, const char *ext) {
    if (!path || !ext) return 0;
    size_t lp = strlen(path), le = strlen(ext);
    if (lp < le) return 0;
    const char *p = path + lp - le;
    for (size_t i = 0; i < le; i++) {
        if (tolower((unsigned char)p[i]) != tolower((unsigned char)ext[i])) return 0;
    }
    return 1;
}

static int cs_matches_path(const char *path) {
    return has_ext_ci(path, ".cs");
}

static int is_id_start(char c) { return isalpha((unsigned char)c) || c == '_'; }
static int is_id_char(char c)  { return isalnum((unsigned char)c) || c == '_'; }

static void cs_rel_sid(const char *src_root, const char *abs_path, char *out, size_t cap) {
    if (src_root && src_root[0]) {
        size_t rl = strlen(src_root);
#ifdef _WIN32
        if (!_strnicmp(abs_path, src_root, rl) && (abs_path[rl] == '/' || abs_path[rl] == '\\' || abs_path[rl] == '\0')) {
#else
        if (!strncmp(abs_path, src_root, rl) && (abs_path[rl] == '/' || abs_path[rl] == '\0')) {
#endif
            const char *p = abs_path + rl;
            while (*p == '/' || *p == '\\') p++;
            snprintf(out, cap, "file:%s", p);
            return;
        }
    }
    snprintf(out, cap, "file:%s", abs_path);
}

static uint32_t fnv1a_str(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
    return h ? h : 1u;
}

static uint32_t cs_type_size(const char *t) {
    if (!t || !t[0]) return 8;
    if (!strcmp(t, "bool") || !strcmp(t, "byte") || !strcmp(t, "sbyte")) return 1;
    if (!strcmp(t, "short") || !strcmp(t, "ushort") || !strcmp(t, "char")) return 2;
    if (!strcmp(t, "int") || !strcmp(t, "uint") || !strcmp(t, "float")) return 4;
    if (!strcmp(t, "long") || !strcmp(t, "ulong") || !strcmp(t, "double") ||
        !strcmp(t, "Vector2") || !strcmp(t, "Vector2Int")) return 8;
    if (!strcmp(t, "Vector3") || !strcmp(t, "Vector3Int") || !strcmp(t, "Color32")) return 12;
    if (!strcmp(t, "Vector4") || !strcmp(t, "Quaternion") || !strcmp(t, "Color") ||
        !strcmp(t, "Rect") || !strcmp(t, "Bounds2D") || !strcmp(t, "decimal")) return 16;
    if (!strcmp(t, "Bounds")) return 24;
    if (!strcmp(t, "Matrix4x4")) return 64;
    return 8;
}

static int is_cs_keyword(const char *w) {
    static const char *kws[] = {
        "if","else","for","foreach","while","do","switch","case","default","return",
        "break","continue","using","try","catch","finally","throw","new","typeof",
        "sizeof","nameof","default","lock","fixed","checked","unchecked","yield",
        "await","in","out","ref","params","is","as","base","this","true","false",
        "null","where","when","get","set","init","add","remove","value","var",NULL
    };
    for (int i = 0; kws[i]; i++) if (!strcmp(w, kws[i])) return 1;
    return 0;
}

static int is_cs_modifier(const char *w) {
    static const char *mods[] = {
        "public","private","protected","internal","static","readonly","const",
        "sealed","abstract","virtual","override","extern","unsafe","volatile",
        "async","partial","new","ref","required","file",NULL
    };
    for (int i = 0; mods[i]; i++) if (!strcmp(w, mods[i])) return 1;
    return 0;
}

static int is_unity_lifecycle(const char *m) {
    static const char *hooks[] = {
        "Awake","Start","Update","FixedUpdate","LateUpdate",
        "OnEnable","OnDisable","OnDestroy","OnValidate","Reset",
        "OnGUI","OnDrawGizmos","OnDrawGizmosSelected",
        "OnApplicationQuit","OnApplicationPause","OnApplicationFocus",
        "OnTriggerEnter","OnTriggerExit","OnTriggerStay",
        "OnTriggerEnter2D","OnTriggerExit2D","OnTriggerStay2D",
        "OnCollisionEnter","OnCollisionExit","OnCollisionStay",
        "OnCollisionEnter2D","OnCollisionExit2D","OnCollisionStay2D",
        "OnBecameVisible","OnBecameInvisible","OnParticleCollision",
        "OnAnimatorMove","OnAnimatorIK","OnBeforeSerialize","OnAfterDeserialize",
        "OnInspectorGUI","OnSceneGUI","CreateGUI",NULL
    };
    for (int i = 0; hooks[i]; i++) if (!strcmp(m, hooks[i])) return 1;
    return 0;
}

typedef struct {
    McMappedLines ml;
    uint32_t file_idx;
    char file_sid[256];
    char abs_path[1024];
    char guid[40];
} CsFile;

typedef struct {
    char name[96];
    char type_str[112];
    uint32_t size_bytes;
    int is_serialized;
    int storage; /* 0 = instance, 1 = static, 2 = const */
} CsFieldTmp;

typedef struct {
    char name[128];
    char short_name[96];
    char base_type[96];
    uint32_t file_slot;
    uint32_t line;
    int is_public;
    int brace_depth;
    CsFieldTmp *fields;
    uint32_t nfields, cap_fields;
    /* Unity Inspector wiring stats */
    uint32_t prefab_refs;
    uint32_t scene_refs;
    uint32_t asset_refs;
    char sample_refs[104];
    uint32_t ir_struct_idx;
} CsClass;

typedef struct {
    char full_name[192];
    char short_name[96];
    char sig[256];
    uint32_t file_slot;
    int class_idx;
    uint32_t start_line;
    uint32_t end_line;
    int is_public;
    int is_static;
    int is_unity_hook;
    uint32_t ir_fn_idx;
} CsMethod;

/* Simple open-addressing hash map: string -> uint32_t index */
typedef struct {
    const char *key;
    uint32_t val;
    uint32_t aux;
} StrSlot;

typedef struct {
    StrSlot *slots;
    uint32_t cap;
} StrMap;

static void sm_init(StrMap *m, uint32_t cap_hint) {
    uint32_t cap = 64;
    while (cap < cap_hint * 2) cap <<= 1;
    m->slots = (StrSlot *)calloc(cap, sizeof(StrSlot));
    m->cap = cap;
}

static void sm_free(StrMap *m) { free(m->slots); m->slots = NULL; m->cap = 0; }

static void sm_put(StrMap *m, const char *key, uint32_t val, uint32_t aux) {
    if (!m->slots || !key || !key[0]) return;
    uint32_t mask = m->cap - 1;
    uint32_t idx = fnv1a_str(key) & mask;
    for (uint32_t step = 0; step < m->cap; step++) {
        StrSlot *s = &m->slots[(idx + step) & mask];
        if (!s->key) { s->key = key; s->val = val; s->aux = aux; return; }
        if (!strcmp(s->key, key)) return; /* keep first */
    }
}

static int sm_get(const StrMap *m, const char *key, uint32_t *out_val, uint32_t *out_aux) {
    if (!m->slots || !key || !key[0]) return 0;
    uint32_t mask = m->cap - 1;
    uint32_t idx = fnv1a_str(key) & mask;
    for (uint32_t step = 0; step < m->cap; step++) {
        const StrSlot *s = &m->slots[(idx + step) & mask];
        if (!s->key) return 0;
        if (!strcmp(s->key, key)) {
            if (out_val) *out_val = s->val;
            if (out_aux) *out_aux = s->aux;
            return 1;
        }
    }
    return 0;
}

static CsFile load_cs_file(const char *path) {
    CsFile cf;
    memset(&cf, 0, sizeof(cf));
    snprintf(cf.abs_path, sizeof(cf.abs_path), "%s", path);
    if (!mc_mmap_open_lines(path, &cf.ml)) return cf;

    /* Read companion .cs.meta for Unity GUID */
    char mpath[1088];
    snprintf(mpath, sizeof(mpath), "%s.meta", path);
    McMappedFile meta;
    if (mc_mmap_open(mpath, &meta)) {
        const char *cur = meta.data;
        const char *end = meta.data + meta.size;
        const char *lp = NULL;
        uint32_t llen = 0;
        int n = 0;
        while (n++ < 12 && mc_next_line(&cur, end, &lp, &llen)) {
            if (llen >= 5 && memcmp(lp, "guid:", 5) == 0) {
                const char *g = lp + 5;
                const char *lend = lp + llen;
                while (g < lend && (*g == ' ' || *g == '\t')) g++;
                size_t k = 0;
                while (g + k < lend && isxdigit((unsigned char)g[k]) && k + 1 < sizeof(cf.guid)) {
                    cf.guid[k] = (char)tolower((unsigned char)g[k]);
                    k++;
                }
                cf.guid[k] = '\0';
                break;
            }
        }
        mc_mmap_close(&meta);
    }
    return cf;
}

static void free_cs_file(CsFile *cf) {
    mc_mmap_close_lines(&cf->ml);
}

/* Strip C# comments and string literals from a single line (tracking block comment state). */
static void strip_cs_line(McLineView lv, char *dst, size_t cap, int *in_block_comment) {
    size_t o = 0;
    const char *s = lv.ptr;
    const char *end = lv.ptr ? (lv.ptr + lv.len) : NULL;
    while (s && s < end && o + 1 < cap) {
        if (*in_block_comment) {
            if (s + 1 < end && s[0] == '*' && s[1] == '/') { *in_block_comment = 0; s += 2; }
            else s++;
            continue;
        }
        if (s + 1 < end && s[0] == '/' && s[1] == '/') break;
        if (s + 1 < end && s[0] == '/' && s[1] == '*') { *in_block_comment = 1; s += 2; continue; }
        if (s + 1 < end && s[0] == '@' && s[1] == '"') {
            s += 2;
            dst[o++] = ' ';
            while (s < end) {
                if (s + 1 < end && s[0] == '"' && s[1] == '"') s += 2;
                else if (*s == '"') { s++; break; }
                else s++;
            }
            continue;
        }
        if (*s == '"' || *s == '\'') {
            char q = *s++;
            dst[o++] = ' ';
            while (s < end) {
                if (*s == '\\' && s + 1 < end) s += 2;
                else if (*s == q) { s++; break; }
                else s++;
            }
            continue;
        }
        dst[o++] = *s++;
    }
    dst[o] = '\0';
}

static void cs_add_field_tmp(CsClass *c, const char *name, const char *type_str, int is_sf, int storage) {
    if (!name || !name[0]) return;
    for (uint32_t i = 0; i < c->nfields; i++) {
        if (!strcmp(c->fields[i].name, name)) return;
    }
    if (c->nfields >= c->cap_fields) {
        c->cap_fields = c->cap_fields ? c->cap_fields * 2 : 16;
        c->fields = (CsFieldTmp *)realloc(c->fields, c->cap_fields * sizeof(CsFieldTmp));
    }
    CsFieldTmp *f = &c->fields[c->nfields++];
    snprintf(f->name, sizeof(f->name), "%s", name);
    const char *base_t = (type_str && type_str[0]) ? type_str : "obj";
    if (storage == 2)      snprintf(f->type_str, sizeof(f->type_str), "%s [const]", base_t);
    else if (storage == 1) snprintf(f->type_str, sizeof(f->type_str), "%s [static]", base_t);
    else if (is_sf)        snprintf(f->type_str, sizeof(f->type_str), "%s [SF]", base_t);
    else                   snprintf(f->type_str, sizeof(f->type_str), "%s", base_t);
    f->size_bytes = (storage == 0) ? cs_type_size(type_str) : 0u;
    f->is_serialized = (storage == 0) ? is_sf : 0;
    f->storage = storage;
}

static int cs_str_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

/* Recursively scan Unity YAML (.prefab, .unity, .asset) for m_Script guid references. */
static void scan_unity_yaml_dir(const char *dir_path, int depth, const StrMap *guid_to_class,
                                CsClass *classes, uint32_t nclasses,
                                const StrMap *unity_ev_methods, uint8_t *method_wired) {
    if (depth > 48) return;
    DIR *d = opendir(dir_path);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        const char *nm = ent->d_name;
        if (nm[0] == '.') continue;
        if (cs_str_eq_ci(nm, "Library") || cs_str_eq_ci(nm, "Library_External") ||
            cs_str_eq_ci(nm, "Temp") || cs_str_eq_ci(nm, "Obj") ||
            cs_str_eq_ci(nm, "ExportedObj") || cs_str_eq_ci(nm, "Build") ||
            cs_str_eq_ci(nm, "Builds") || cs_str_eq_ci(nm, "Logs") ||
            cs_str_eq_ci(nm, "UserSettings") || cs_str_eq_ci(nm, "MemoryCaptures") ||
            cs_str_eq_ci(nm, "ProfilerCaptures") || cs_str_eq_ci(nm, "Recordings") ||
            cs_str_eq_ci(nm, "Artifacts") || cs_str_eq_ci(nm, "CodeCoverage") ||
            cs_str_eq_ci(nm, "node_modules") || cs_str_eq_ci(nm, "steamworks-sdk") ||
            cs_str_eq_ci(nm, "_Packages") || cs_str_eq_ci(nm, "Packages") ||
            cs_str_eq_ci(nm, "Plugins") || cs_str_eq_ci(nm, "unity-ui-extensions") ||
            cs_str_eq_ci(nm, "IngameDebugConsole") || cs_str_eq_ci(nm, "ShaderControl")) continue;

        char full[1200];
        snprintf(full, sizeof(full), "%s/%s", dir_path, nm);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            scan_unity_yaml_dir(full, depth + 1, guid_to_class, classes, nclasses, unity_ev_methods, method_wired);
            continue;
        }
        if (!S_ISREG(st.st_mode)) continue;
        int kind = 0; /* 1=prefab, 2=scene, 3=asset */
        if (has_ext_ci(nm, ".prefab")) kind = 1;
        else if (has_ext_ci(nm, ".unity")) kind = 2;
        else if (has_ext_ci(nm, ".asset")) kind = 3;
        if (!kind) continue;
        if (st.st_size > 16 * 1024 * 1024) continue; /* skip giant baked blobs */

        McMappedFile ym;
        if (!mc_mmap_open(full, &ym)) continue;
        /* Track per-file dedup (at most 128 distinct scripts per prefab/scene) */
        uint32_t seen_cls[128];
        int nseen = 0;
        const char *p = ym.data;
        const char *end = ym.data + ym.size;
        while (p && p < end) {
            const char *m = (const char *)memchr(p, 'm', (size_t)(end - p));
            if (!m) break;
            if ((size_t)(end - m) >= 9 && memcmp(m, "m_Script:", 9) == 0) {
                const char *nl = (const char *)memchr(m + 9, '\n', (size_t)(end - (m + 9)));
                const char *lend = nl ? nl : end;
                const char *s = m + 9;
                const char *gp = NULL;
                while (s + 5 <= lend) {
                    const char *g = (const char *)memchr(s, 'g', (size_t)(lend - s));
                    if (!g || g + 5 > lend) break;
                    if (memcmp(g, "guid:", 5) == 0) { gp = g + 5; break; }
                    s = g + 1;
                }
                if (gp) {
                    while (gp < lend && (*gp == ' ' || *gp == '\t')) gp++;
                    char gbuf[40]; size_t gk = 0;
                    while (gp + gk < lend && isxdigit((unsigned char)gp[gk]) && gk + 1 < sizeof(gbuf)) {
                        gbuf[gk] = (char)tolower((unsigned char)gp[gk]);
                        gk++;
                    }
                    gbuf[gk] = '\0';
                    uint32_t ci = 0;
                    if (gk >= 16 && sm_get(guid_to_class, gbuf, &ci, NULL) && ci < nclasses) {
                        int dup = 0;
                        for (int k = 0; k < nseen; k++) if (seen_cls[k] == ci) { dup = 1; break; }
                        if (!dup) {
                            if (nseen < 128) seen_cls[nseen++] = ci;
                            if (kind == 1) classes[ci].prefab_refs++;
                            else if (kind == 2) classes[ci].scene_refs++;
                            else classes[ci].asset_refs++;
                            if (strlen(classes[ci].sample_refs) < 64) {
                                size_t cur = strlen(classes[ci].sample_refs);
                                char stem[64];
                                snprintf(stem, sizeof(stem), "%.*s", (int)sizeof(stem) - 1, nm);
                                char *dot = strrchr(stem, '.');
                                if (dot) *dot = '\0';
                                snprintf(classes[ci].sample_refs + cur, sizeof(classes[ci].sample_refs) - cur,
                                         "%s%s", cur ? ", " : "", stem);
                            }
                        }
                    }
                }
                p = nl ? (nl + 1) : end;
            } else if (unity_ev_methods && method_wired &&
                       (size_t)(end - m) >= 13 && memcmp(m, "m_MethodName:", 13) == 0) {
                const char *nl = (const char *)memchr(m + 13, '\n', (size_t)(end - (m + 13)));
                const char *lend = nl ? nl : end;
                const char *mn = m + 13;
                while (mn < lend && (*mn == ' ' || *mn == '\t')) mn++;
                char mname[96]; size_t mk = 0;
                while (mn + mk < lend && is_id_char(mn[mk]) && mk + 1 < sizeof(mname)) { mname[mk] = mn[mk]; mk++; }
                mname[mk] = '\0';
                uint32_t mi = 0;
                if (mk > 0 && sm_get(unity_ev_methods, mname, &mi, NULL)) {
                    method_wired[mi] = 1;
                }
                p = nl ? (nl + 1) : end;
            } else {
                p = m + 1;
            }
        }
        mc_mmap_close(&ym);
    }
    closedir(d);
}

static int cs_index_files(const IRBuilder *ir, const char **files, uint32_t nfiles, const char *src_root) {
    if (!ir || !files || nfiles == 0) return 0;

    CsFile *cfs = (CsFile *)calloc(nfiles, sizeof(CsFile));
    CsClass *classes = NULL; uint32_t nclasses = 0, cap_classes = 0;
    CsMethod *methods = NULL; uint32_t nmethods = 0, cap_methods = 0;

    /* Pass 1: Parse every .cs file for types, fields, properties, and method spans */
    for (uint32_t fi = 0; fi < nfiles; fi++) {
        if ((fi & 31u) == 31u || fi + 1 == nfiles) {
            printf("introspect: progress %u/%u\n", fi + 1, nfiles);
            fflush(stdout);
        }
        cfs[fi] = load_cs_file(files[fi]);
        if (cfs[fi].ml.nlines == 0) continue;

        cs_rel_sid(src_root, files[fi], cfs[fi].file_sid, sizeof(cfs[fi].file_sid));
        cfs[fi].file_idx = ir->add_file(ir->ctx, files[fi], cfs[fi].file_sid, 0);

        int in_blk = 0;
        int brace_depth = 0;
        int type_stack[16];
        int type_sp = 0;
        int pending_sf = 0;
        int open_method = -1;
        int open_method_depth = -1;

        for (uint32_t ln = 0; ln < cfs[fi].ml.nlines; ln++) {
            char clean[2048];
            strip_cs_line(cfs[fi].ml.lines[ln], clean, sizeof(clean), &in_blk);
            char *p = clean;
            while (*p && isspace((unsigned char)*p)) p++;

            /* Track attributes like [SerializeField] */
            if (*p == '[') {
                if (strstr(p, "SerializeField")) pending_sf = 1;
                /* Count braces even on attribute lines just in case */
                for (const char *b = p; *b; b++) {
                    if (*b == '{') brace_depth++;
                    else if (*b == '}') {
                        brace_depth--;
                        if (open_method >= 0 && brace_depth <= open_method_depth) {
                            methods[open_method].end_line = ln + 1;
                            open_method = -1;
                        }
                        while (type_sp > 0 && brace_depth <= classes[type_stack[type_sp - 1]].brace_depth) type_sp--;
                    }
                }
                continue;
            }
            if (!*p || *p == '#') continue;

            int depth_before = brace_depth;
            int opens_here = 0, closes_here = 0;
            for (const char *b = p; *b; b++) {
                if (*b == '{') opens_here++;
                else if (*b == '}') closes_here++;
            }

            /* Only parse declarations when NOT inside a method body */
            if (open_method < 0) {
                /* Skip using/namespace directives */
                if (!strncmp(p, "using ", 6) || !strncmp(p, "namespace ", 10)) {
                    brace_depth += opens_here - closes_here;
                    if (brace_depth < 0) brace_depth = 0;
                    continue;
                }

                /* Tokenize leading modifiers & keywords */
                int is_pub = 0, is_stat = 0, is_const = 0, is_priv = 0;
                const char *q = p;
                char tok[128];
                int found_type_kw = 0;
                char type_kw[32] = {0};

                while (*q) {
                    while (*q && isspace((unsigned char)*q)) q++;
                    if (!is_id_start(*q)) break;
                    const char *t0 = q;
                    size_t tk = 0;
                    while (*q && is_id_char(*q) && tk + 1 < sizeof(tok)) tok[tk++] = *q++;
                    tok[tk] = '\0';
                    if (is_cs_modifier(tok)) {
                        if (!strcmp(tok, "public") || !strcmp(tok, "internal")) is_pub = 1;
                        if (!strcmp(tok, "private")) is_priv = 1;
                        if (!strcmp(tok, "static")) is_stat = 1;
                        if (!strcmp(tok, "const")) is_const = 1;
                        continue;
                    }
                    if (!strcmp(tok, "class") || !strcmp(tok, "struct") || !strcmp(tok, "record") ||
                        !strcmp(tok, "interface") || !strcmp(tok, "enum")) {
                        found_type_kw = 1;
                        snprintf(type_kw, sizeof(type_kw), "%.*s", (int)sizeof(type_kw) - 1, tok);
                        break;
                    }
                    q = t0;
                    break;
                }

                if (found_type_kw) {
                    while (*q && isspace((unsigned char)*q)) q++;
                    char tname[96]; size_t k = 0;
                    while (*q && is_id_char(*q) && k + 1 < sizeof(tname)) tname[k++] = *q++;
                    tname[k] = '\0';
                    if (tname[0]) {
                        if (nclasses >= cap_classes) {
                            cap_classes = cap_classes ? cap_classes * 2 : 128;
                            classes = (CsClass *)realloc(classes, cap_classes * sizeof(CsClass));
                        }
                        int ci = (int)nclasses++;
                        CsClass *cc = &classes[ci];
                        memset(cc, 0, sizeof(*cc));
                        if (type_sp > 0)
                            snprintf(cc->name, sizeof(cc->name), "%.63s.%.62s", classes[type_stack[type_sp - 1]].short_name, tname);
                        else
                            snprintf(cc->name, sizeof(cc->name), "%s", tname);
                        snprintf(cc->short_name, sizeof(cc->short_name), "%s", tname);
                        cc->file_slot = fi;
                        cc->line = ln + 1;
                        cc->is_public = is_pub || !is_priv;
                        cc->brace_depth = depth_before;
                        cc->ir_struct_idx = INDEX_INVALID_IDX;

                        /* Extract optional base class after ':' */
                        const char *colon = strchr(q, ':');
                        if (colon) {
                            colon++;
                            while (*colon && isspace((unsigned char)*colon)) colon++;
                            size_t bk = 0;
                            while (*colon && is_id_char(*colon) && bk + 1 < sizeof(cc->base_type))
                                cc->base_type[bk++] = *colon++;
                            cc->base_type[bk] = '\0';
                        }

                        if (type_sp < 16) type_stack[type_sp++] = ci;
                        pending_sf = 0;
                    }
                } else if (type_sp > 0) {
                    int cur_ci = type_stack[type_sp - 1];
                    CsClass *cc = &classes[cur_ci];

                    /* Inside a type at its direct member level */
                    if (depth_before == cc->brace_depth + 1) {
                        /* Parse return/field type (handles generics List<T>, arrays T[], nullable T?, dotted A.B) */
                        const char *r = q;
                        char rtype[96]; size_t rk = 0;
                        int gen = 0;
                        while (*r) {
                            if (*r == '<') { gen++; char ch = *r++; if (rk + 1 < sizeof(rtype)) rtype[rk++] = ch; continue; }
                            if (*r == '>') { if (gen > 0) gen--; char ch = *r++; if (rk + 1 < sizeof(rtype)) rtype[rk++] = ch; continue; }
                            if (gen > 0 || is_id_char(*r) || *r == '.' || *r == '[' || *r == ']' || *r == '?') {
                                char ch = *r++;
                                if (rk + 1 < sizeof(rtype)) rtype[rk++] = ch;
                            } else break;
                        }
                        rtype[rk] = '\0';
                        while (*r && isspace((unsigned char)*r)) r++;

                        /* Check constructor: ClassName(...) */
                        int is_ctor = (!strcmp(rtype, cc->short_name) && *r == '(');
                        char mname[96] = {0};
                        if (is_ctor) {
                            snprintf(mname, sizeof(mname), "%s", rtype);
                        } else if (is_id_start(*r)) {
                            size_t mk = 0;
                            while (*r && is_id_char(*r) && mk + 1 < sizeof(mname)) mname[mk++] = *r++;
                            mname[mk] = '\0';
                            while (*r && isspace((unsigned char)*r)) r++;
                        }

                        if (mname[0] && !is_cs_keyword(mname) && !is_cs_keyword(rtype)) {
                            /* Skip generic method params <T> before '(' */
                            if (*r == '<') {
                                int gd = 1; r++;
                                while (*r && gd > 0) { if (*r == '<') gd++; else if (*r == '>') gd--; r++; }
                                while (*r && isspace((unsigned char)*r)) r++;
                            }

                            if (*r == '(') {
                                /* Method or Constructor */
                                if (nmethods >= cap_methods) {
                                    cap_methods = cap_methods ? cap_methods * 2 : 256;
                                    methods = (CsMethod *)realloc(methods, cap_methods * sizeof(CsMethod));
                                }
                                int mi = (int)nmethods++;
                                CsMethod *cm = &methods[mi];
                                memset(cm, 0, sizeof(*cm));
                                snprintf(cm->full_name, sizeof(cm->full_name), "%s.%s", cc->short_name, mname);
                                snprintf(cm->short_name, sizeof(cm->short_name), "%s", mname);
                                snprintf(cm->sig, sizeof(cm->sig), "%.*s", (int)sizeof(cm->sig) - 1, p);
                                cm->file_slot = fi;
                                cm->class_idx = cur_ci;
                                cm->start_line = ln + 1;
                                cm->end_line = ln + 1;
                                cm->is_unity_hook = is_unity_lifecycle(mname);
                                cm->is_public = is_pub || cm->is_unity_hook;
                                cm->is_static = is_stat && !cm->is_unity_hook;
                                cm->ir_fn_idx = INDEX_INVALID_IDX;

                                /* If not expression-bodied or abstract ';', track brace span */
                                if (!strstr(r, "=>") && !strchr(r, ';')) {
                                    if (opens_here > closes_here) {
                                        open_method = mi;
                                        open_method_depth = depth_before;
                                    } else if (opens_here == 0) {
                                        /* Brace on next line (Allman style — standard in C#!) */
                                        open_method = mi;
                                        open_method_depth = depth_before;
                                    }
                                }
                                pending_sf = 0;
                            } else if (*r == ';' || *r == '=' || *r == ',' || *r == '{') {
                                /* Field or Property (possibly multi-declarator: float a = 1f, b;) */
                                int storage = is_const ? 2 : (is_stat ? 1 : 0);
                                int sf = (storage == 0) && (pending_sf || (is_pub &&
                                         (!strcmp(cc->base_type, "MonoBehaviour") ||
                                          !strcmp(cc->base_type, "ScriptableObject"))));
                                cs_add_field_tmp(cc, mname, rtype, sf, storage);
                                /* Handle comma-separated declarators on same line (e.g. float a = 1, b = 2;) */
                                if (*r == ',' || (*r == '=' && r[1] != '>')) {
                                    int par = 0;
                                    for (const char *s = r; *s && *s != ';'; s++) {
                                        if (*s == '(' || *s == '[' || *s == '{') par++;
                                        else if (*s == ')' || *s == ']' || *s == '}') { if (par > 0) par--; }
                                        else if (*s == ',' && par == 0) {
                                            s++;
                                            while (*s && isspace((unsigned char)*s)) s++;
                                            if (!*s || *s == ';') break;
                                            char extra[96]; size_t ek = 0;
                                            while (*s && is_id_char(*s)) {
                                                char ch = *s++;
                                                if (ek + 1 < sizeof(extra)) extra[ek++] = ch;
                                            }
                                            extra[ek] = '\0';
                                            if (extra[0] && !is_cs_keyword(extra)) cs_add_field_tmp(cc, extra, rtype, sf, storage);
                                            if (*s == '\0' || *s == ';') break;
                                            s--;
                                        }
                                    }
                                }
                                pending_sf = 0;
                            }
                        }
                    }
                }
            }

            brace_depth += opens_here - closes_here;
            if (brace_depth < 0) brace_depth = 0;
            if (open_method >= 0 && closes_here > 0 && brace_depth <= open_method_depth) {
                methods[open_method].end_line = ln + 1;
                open_method = -1;
            }
            while (type_sp > 0 && closes_here > 0 && brace_depth <= classes[type_stack[type_sp - 1]].brace_depth) {
                type_sp--;
            }
        }
    }

    /* Pass 1b: Map .cs.meta GUIDs -> primary class in each file, then scan Unity .prefab/.unity/.asset */
    StrMap guid_to_class;
    sm_init(&guid_to_class, nclasses + 16);
    for (uint32_t ci = 0; ci < nclasses; ci++) {
        const char *g = cfs[classes[ci].file_slot].guid;
        if (g[0]) sm_put(&guid_to_class, g, ci, 0);
    }

    StrMap short_method_map;
    sm_init(&short_method_map, nmethods + 16);
    for (uint32_t mi = 0; mi < nmethods; mi++) {
        sm_put(&short_method_map, methods[mi].short_name, mi, 0);
    }
    uint8_t *method_wired = (uint8_t *)calloc(nmethods ? nmethods : 1, 1);

    if (src_root && src_root[0] && nclasses > 0) {
        scan_unity_yaml_dir(src_root, 0, &guid_to_class, classes, nclasses, &short_method_map, method_wired);
    }
    sm_free(&guid_to_class);

    /* Pass 1c: Emit all structs & contiguous fields into IRBuilder, and build O(1) lookup maps */
    StrMap class_field_map, global_field_map, full_method_map, class_name_map;
    uint32_t total_fields = 0;
    for (uint32_t ci = 0; ci < nclasses; ci++) total_fields += classes[ci].nfields + 1;
    sm_init(&class_field_map, total_fields + 32);
    sm_init(&global_field_map, total_fields + 32);
    sm_init(&full_method_map, nmethods + 32);
    sm_init(&class_name_map, nclasses + 32);

    /* Arena for composite lookup keys ("Class.Field") */
    char **key_pool = (char **)malloc((total_fields + nmethods + 16) * sizeof(char *));
    uint32_t nkeys = 0;

    for (uint32_t ci = 0; ci < nclasses; ci++) {
        CsClass *cc = &classes[ci];
        CsFile *cf = &cfs[cc->file_slot];
        uint32_t si = ir->add_struct(ir->ctx, cc->name, cf->file_idx, cf->file_sid,
                                     cc->line, 0, 8, cc->is_public);
        cc->ir_struct_idx = si;
        sm_put(&class_name_map, cc->short_name, ci, si);

        uint32_t off = 0;
        if (cc->prefab_refs + cc->scene_refs + cc->asset_refs > 0) {
            char insp[128];
            snprintf(insp, sizeof(insp), "\"%uP %uS %uA: %s\"",
                     cc->prefab_refs, cc->scene_refs, cc->asset_refs, cc->sample_refs);
            ir->add_field(ir->ctx, si, "[UnityRefs]", insp, off, 8);
            off += 8;
        }
        /* Emit instance fields first (accurate instance byte size & offsets),
           then static & const class members with size_bytes = 0 so they stay part of
           the class without inflating instance size! */
        for (int pass = 0; pass < 3; pass++) {
            for (uint32_t k = 0; k < cc->nfields; k++) {
                if (cc->fields[k].storage != pass) continue;
                uint32_t f_off = (pass == 0) ? off : off;
                uint32_t f_sz  = (pass == 0) ? cc->fields[k].size_bytes : 0u;
                uint32_t fi_idx = ir->add_field(ir->ctx, si, cc->fields[k].name,
                                                cc->fields[k].type_str, f_off, f_sz);
                off += f_sz;
                if (fi_idx != INDEX_INVALID_IDX) {
                    char ckey[224];
                    snprintf(ckey, sizeof(ckey), "%s.%s", cc->short_name, cc->fields[k].name);
                    char *dup = strdup(ckey);
                    key_pool[nkeys++] = dup;
                    sm_put(&class_field_map, dup, si, fi_idx);
                    sm_put(&global_field_map, cc->fields[k].name, si, fi_idx);
                }
            }
        }
    }

    for (uint32_t mi = 0; mi < nmethods; mi++) {
        CsMethod *cm = &methods[mi];
        CsFile *cf = &cfs[cm->file_slot];
        int is_pub = cm->is_public || method_wired[mi];
        cm->ir_fn_idx = ir->add_func(ir->ctx, cm->full_name, cf->file_idx, cf->file_sid,
                                     cm->start_line, cm->end_line, cm->sig, is_pub, cm->is_static);
        sm_put(&full_method_map, cm->full_name, cm->ir_fn_idx, (uint32_t)cm->class_idx);
    }

    /* Rebuild short_method_map to point to ir_fn_idx */
    sm_free(&short_method_map);
    sm_init(&short_method_map, nmethods + 32);
    for (uint32_t mi = 0; mi < nmethods; mi++) {
        sm_put(&short_method_map, methods[mi].short_name, methods[mi].ir_fn_idx, (uint32_t)methods[mi].class_idx);
    }

    /* Pass 2: Scan method bodies for CALL and field READ/MUTATE edges (all O(1) hash lookups) */
    for (uint32_t mi = 0; mi < nmethods; mi++) {
        CsMethod *cm = &methods[mi];
        if (cm->ir_fn_idx == INDEX_INVALID_IDX) continue;
        CsFile *cf = &cfs[cm->file_slot];
        const char *own_cls = (cm->class_idx >= 0) ? classes[cm->class_idx].short_name : "";
        int in_blk = 0;

        for (uint32_t ln = cm->start_line; ln <= cm->end_line && ln <= cf->ml.nlines; ln++) {
            char clean[2048];
            strip_cs_line(cf->ml.lines[ln - 1], clean, sizeof(clean), &in_blk);
            if (ln == cm->start_line) {
                const char *body = strstr(clean, "=>");
                if (!body) body = strchr(clean, '{');
                if (!body) continue;
                memmove(clean, body + 1, strlen(body + 1) + 1);
            }

            for (const char *q = clean; *q; q++) {
                if (!is_id_start(*q)) continue;
                const char *id0 = q;
                char id[96]; size_t k = 0;
                while (*q && is_id_char(*q) && k + 1 < sizeof(id)) id[k++] = *q++;
                id[k] = '\0';
                if (!id[0] || is_cs_keyword(id)) { if (q > id0) q--; continue; }

                const char *after = q;
                while (*after == ' ') after++;

                /* Qualified access: A.B(...) or A.B */
                if (*after == '.' && is_id_start(after[1])) {
                    const char *m0 = after + 1;
                    char rhs[96]; size_t rk = 0;
                    const char *r = m0;
                    while (*r && is_id_char(*r) && rk + 1 < sizeof(rhs)) rhs[rk++] = *r++;
                    rhs[rk] = '\0';
                    const char *ra = r;
                    while (*ra == ' ') ra++;

                    if (*ra == '(') {
                        /* Qualified method call: Class.Method(...) or obj.Method(...) */
                        char qkey[224];
                        snprintf(qkey, sizeof(qkey), "%s.%s", id, rhs);
                        uint32_t to_fn = INDEX_INVALID_IDX;
                        if (sm_get(&full_method_map, qkey, &to_fn, NULL) ||
                            sm_get(&short_method_map, rhs, &to_fn, NULL)) {
                            if (to_fn != cm->ir_fn_idx) {
                                ir->add_edge(ir->ctx, EDGE_CALL, cm->ir_fn_idx, to_fn,
                                             INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, rhs);
                            }
                        }
                    } else if (rhs[0]) {
                        /* Qualified field access: Class.field or obj.field */
                        char qkey[224];
                        snprintf(qkey, sizeof(qkey), "%s.%s", id, rhs);
                        uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
                        if (sm_get(&class_field_map, qkey, &sidx, &fidx) ||
                            sm_get(&global_field_map, rhs, &sidx, &fidx)) {
                            int is_w = ((*ra == '=' && ra[1] != '=') ||
                                        (ra[0] == '+' && (ra[1] == '=' || ra[1] == '+')) ||
                                        (ra[0] == '-' && (ra[1] == '=' || ra[1] == '-')));
                            ir->add_edge(ir->ctx, is_w ? EDGE_MUTATE : EDGE_READ,
                                         cm->ir_fn_idx, INDEX_INVALID_IDX, sidx, fidx, ln, rhs);
                        }
                    }
                    q = r - 1;
                    continue;
                }

                /* Unqualified call: Method(...) */
                if (*after == '(') {
                    char qkey[224];
                    snprintf(qkey, sizeof(qkey), "%s.%s", own_cls, id);
                    uint32_t to_fn = INDEX_INVALID_IDX;
                    if (sm_get(&full_method_map, qkey, &to_fn, NULL) ||
                        sm_get(&short_method_map, id, &to_fn, NULL)) {
                        if (to_fn != cm->ir_fn_idx) {
                            ir->add_edge(ir->ctx, EDGE_CALL, cm->ir_fn_idx, to_fn,
                                         INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, id);
                        }
                    }
                } else if (own_cls[0]) {
                    /* Unqualified same-class field READ/MUTATE */
                    char qkey[224];
                    snprintf(qkey, sizeof(qkey), "%s.%s", own_cls, id);
                    uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
                    if (sm_get(&class_field_map, qkey, &sidx, &fidx)) {
                        int is_w = ((*after == '=' && after[1] != '=') ||
                                    (after[0] == '+' && (after[1] == '=' || after[1] == '+')) ||
                                    (after[0] == '-' && (after[1] == '=' || after[1] == '-')));
                        ir->add_edge(ir->ctx, is_w ? EDGE_MUTATE : EDGE_READ,
                                     cm->ir_fn_idx, INDEX_INVALID_IDX, sidx, fidx, ln, id);
                    }
                }
                if (q > id0) q--;
            }
        }
    }

    for (uint32_t i = 0; i < nkeys; i++) free(key_pool[i]);
    free(key_pool);
    sm_free(&class_field_map);
    sm_free(&global_field_map);
    sm_free(&full_method_map);
    sm_free(&short_method_map);
    sm_free(&class_name_map);
    free(method_wired);
    for (uint32_t i = 0; i < nclasses; i++) free(classes[i].fields);
    free(classes);
    free(methods);
    for (uint32_t i = 0; i < nfiles; i++) free_cs_file(&cfs[i]);
    free(cfs);
    return (int)nfiles;
}

const LangFrontend g_fe_csharp = {
    "csharp",
    cs_matches_path,
    cs_index_files
};
