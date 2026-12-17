/*
 * Java frontend for ManagerC (implements LangFrontend from frontend.h).
 *
 * Extracts:
 *  - Classes, interfaces, sealed interfaces, enums, records, and annotation
 *    types (including nested types named Outer.Inner)
 *  - Instance fields, static fields, static final constants, enum constants,
 *    and Java 16+ record components with JVM-style byte sizes
 *  - Methods, constructors, compact record constructors, and static
 *    initializer blocks (<clinit>), including multi-line headers/annotations
 *    and generic type parameters
 *  - O(1) hashed CALL / CALLBACK (::) / READ / MUTATE / INIT edge resolution
 *    with per-method parameter/local variable type tracking, dot-chain type
 *    propagation, inheritance lookup, record accessor resolution, and
 *    disambiguated short-name fallback
 */

#include "frontend.h"
#include "core.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static int java_matches_path(const char *path) {
    return has_ext_ci(path, ".java");
}

static int is_id_start(char c) { return isalpha((unsigned char)c) || c == '_' || c == '$'; }
static int is_id_char(char c)  { return isalnum((unsigned char)c) || c == '_' || c == '$'; }

static void java_rel_sid(const char *src_root, const char *abs_path, char *out, size_t cap) {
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

static uint32_t java_type_size(const char *t) {
    if (!t || !t[0]) return 8;
    if (!strcmp(t, "boolean") || !strcmp(t, "byte")) return 1;
    if (!strcmp(t, "short") || !strcmp(t, "char")) return 2;
    if (!strcmp(t, "int") || !strcmp(t, "float")) return 4;
    if (!strcmp(t, "long") || !strcmp(t, "double")) return 8;
    return 8; /* object or array reference */
}

/* Strip generics <...>, array brackets [], varargs ..., and whitespace from a type spelling. */
static void strip_type_base(const char *in, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!in) return;
    size_t o = 0;
    int gen = 0;
    for (const char *p = in; *p && o + 1 < cap; p++) {
        if (*p == '<') { gen++; continue; }
        if (*p == '>') { if (gen > 0) gen--; continue; }
        if (gen > 0) continue;
        if (*p == '[' || *p == ']' || isspace((unsigned char)*p)) continue;
        if (p[0] == '.' && p[1] == '.' && p[2] == '.') { p += 2; continue; }
        if (is_id_char(*p) || *p == '.') out[o++] = *p;
    }
    while (o > 0 && out[o - 1] == '.') o--;
    out[o] = '\0';
}

static int is_java_keyword(const char *w) {
    static const char *const kws[] = {
        "abstract","assert","boolean","break","byte","case","catch","char","class",
        "const","continue","default","do","double","else","enum","extends","final",
        "finally","float","for","goto","if","implements","import","instanceof","int",
        "interface","long","native","new","null","package","private","protected",
        "public","return","short","static","strictfp","super","switch","synchronized",
        "this","throw","throws","transient","true","false","try","void","volatile",
        "while","yield","var","record","sealed","permits","non-sealed","when",NULL
    };
    for (int i = 0; kws[i]; i++) if (!strcmp(w, kws[i])) return 1;
    return 0;
}

static int is_java_modifier(const char *w) {
    static const char *const mods[] = {
        "public","private","protected","static","final","abstract","synchronized",
        "volatile","transient","native","strictfp","default","sealed","non-sealed",NULL
    };
    for (int i = 0; mods[i]; i++) if (!strcmp(w, mods[i])) return 1;
    return 0;
}

static int is_java_primitive_or_void(const char *w) {
    static const char *const prims[] = {
        "void","boolean","byte","short","char","int","long","float","double",NULL
    };
    for (int i = 0; prims[i]; i++) if (!strcmp(w, prims[i])) return 1;
    return 0;
}

static int is_framework_annotation(const char *name) {
    static const char *const hooks[] = {
        "Test","ParameterizedTest","RepeatedTest","BeforeEach","AfterEach",
        "BeforeAll","AfterAll","SubscribeEvent","GameTest","GameTestGenerator",
        "Inject","Redirect","ModifyArg","ModifyArgs","ModifyVariable",
        "ModifyConstant","ModifyExpressionValue","ModifyReturnValue",
        "WrapOperation","WrapMethod","WrapWithCondition","Overwrite",
        "Shadow","Accessor","Invoker","Mod","Mixin","EventBusSubscriber",NULL
    };
    const char *dot = strrchr(name, '.');
    const char *simple = dot ? dot + 1 : name;
    for (int i = 0; hooks[i]; i++) if (!strcmp(simple, hooks[i])) return 1;
    return 0;
}

/* Common JDK/collection/Minecraft method names that should never blindly match
   an unrelated project class via global short-name fallback. */
static int is_common_stdlib_method(const char *w) {
    static const char *const common[] = {
        "toString","equals","hashCode","getClass","clone","compareTo","finalize",
        "notify","notifyAll","wait","get","set","add","addAll","put","putAll",
        "putIfAbsent","computeIfAbsent","merge","remove","clear","size","length",
        "isEmpty","contains","containsKey","containsValue","getOrDefault","keySet",
        "values","entrySet","iterator","forEach","stream","parallelStream","map",
        "mapToInt","mapToLong","mapToDouble","flatMap","filter","collect","toList",
        "toArray","findFirst","findAny","anyMatch","allMatch","noneMatch","orElse",
        "orElseGet","orElseThrow","isPresent","isEmpty","of","copyOf","valueOf",
        "name","ordinal","close","flush","read","write","open","start","stop",
        "run","call","apply","accept","test","supply","join","complete","cancel",
        "sleep","format","append","substring","indexOf","lastIndexOf","startsWith",
        "endsWith","trim","strip","split","replace","toLowerCase","toUpperCase",
        "charAt","getBytes","min","max","abs","floor","ceil","round","sqrt",
        "clamp","build","create","register","init","tick","save","load","copy",
        "info","warn","error","debug","trace","println","print","printf",
        "assertEquals","assertTrue","assertFalse","assertNull","assertNotNull",
        "assertThrows","fail",NULL
    };
    for (int i = 0; common[i]; i++) if (!strcmp(w, common[i])) return 1;
    return 0;
}

typedef struct {
    char key[96];
    char target[128];
    int is_static;
} JavaImport;

typedef struct {
    McMappedLines ml;
    uint32_t file_idx;
    char file_sid[256];
    char abs_path[1024];
    char package_name[128];
    JavaImport *imports;
    uint32_t nimports, cap_imports;
} JavaFile;

typedef struct {
    char name[96];
    char type_str[112];
    char base_type[96];
    uint32_t size_bytes;
    int storage; /* 0 = instance, 1 = static, 2 = const (static final), 3 = enum const */
    uint32_t ir_field_idx;
} JavaFieldTmp;

typedef struct {
    char name[128];
    char short_name[96];
    char base_type[96];
    char iface_type[96];
    uint32_t file_slot;
    uint32_t line;
    int parent_ci; /* enclosing class index, or -1 */
    int is_public;
    int is_enum;
    int is_record;
    int is_interface;
    int in_enum_consts;
    int brace_depth;
    JavaFieldTmp *fields;
    uint32_t nfields, cap_fields;
    uint32_t ir_struct_idx;
} JavaClass;

typedef struct {
    char full_name[192];
    char short_name[96];
    char ret_type[96];
    char sig[256];
    char params[512];
    uint32_t file_slot;
    int class_idx;
    uint32_t start_line;
    uint32_t body_start_line;
    uint32_t end_line;
    int arity;
    int is_public;
    int is_static; /* IRBuilder internal-linkage flag (private non-hook methods) */
    int has_body;
    int is_ctor;
    uint32_t ir_fn_idx;
} JavaMethod;

typedef struct {
    uint32_t file_slot;
    int class_idx;
    uint32_t start_line;
    uint32_t end_line;
    int is_static;
} JavaFieldInitSpan;

/* Open-addressing hash map: string -> (val, aux, count) */
typedef struct {
    const char *key;
    uint32_t val;
    uint32_t aux;
    uint32_t count;
} StrSlot;

typedef struct {
    StrSlot *slots;
    uint32_t cap;
} StrMap;

static void sm_init(StrMap *m, uint32_t cap_hint) {
    uint32_t cap = 64;
    while (cap < cap_hint * 2 + 16) cap <<= 1;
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
        if (!s->key) {
            s->key = key;
            s->val = val;
            s->aux = aux;
            s->count = 1;
            return;
        }
        if (!strcmp(s->key, key)) {
            if (s->val != val || s->aux != aux) s->count++;
            return; /* keep first, record ambiguity */
        }
    }
}

static int sm_get(const StrMap *m, const char *key, uint32_t *out_val, uint32_t *out_aux, uint32_t *out_count) {
    if (!m->slots || !key || !key[0]) return 0;
    uint32_t mask = m->cap - 1;
    uint32_t idx = fnv1a_str(key) & mask;
    for (uint32_t step = 0; step < m->cap; step++) {
        const StrSlot *s = &m->slots[(idx + step) & mask];
        if (!s->key) return 0;
        if (!strcmp(s->key, key)) {
            if (out_val) *out_val = s->val;
            if (out_aux) *out_aux = s->aux;
            if (out_count) *out_count = s->count;
            return 1;
        }
    }
    return 0;
}

static JavaFile load_java_file(const char *path) {
    JavaFile jf;
    memset(&jf, 0, sizeof(jf));
    snprintf(jf.abs_path, sizeof(jf.abs_path), "%s", path);
    mc_mmap_open_lines(path, &jf.ml);
    return jf;
}

static void free_java_file(JavaFile *jf) {
    mc_mmap_close_lines(&jf->ml);
    free(jf->imports);
    jf->imports = NULL;
    jf->nimports = jf->cap_imports = 0;
}

static void jf_add_import(JavaFile *jf, const char *target, int is_static) {
    if (!target || !target[0]) return;
    const char *dot = strrchr(target, '.');
    const char *simple = dot ? dot + 1 : target;
    if (!simple[0] || !strcmp(simple, "*")) return;
    if (jf->nimports >= jf->cap_imports) {
        jf->cap_imports = jf->cap_imports ? jf->cap_imports * 2 : 16;
        jf->imports = (JavaImport *)realloc(jf->imports, jf->cap_imports * sizeof(JavaImport));
    }
    JavaImport *im = &jf->imports[jf->nimports++];
    snprintf(im->key, sizeof(im->key), "%.*s", (int)sizeof(im->key) - 1, simple);
    snprintf(im->target, sizeof(im->target), "%.*s", (int)sizeof(im->target) - 1, target);
    im->is_static = is_static;
}

/* Strip Java comments, text blocks ("""..."""), string literals, and char literals. */
static void strip_java_line(McLineView lv, char *dst, size_t cap,
                            int *in_block_comment, int *in_text_block) {
    size_t o = 0;
    const char *s = lv.ptr;
    const char *end = lv.ptr ? (lv.ptr + lv.len) : NULL;
    while (s && s < end && o + 1 < cap) {
        if (*in_text_block) {
            if (*s == '\\' && s + 1 < end) { s += 2; continue; }
            if (s + 2 < end && s[0] == '"' && s[1] == '"' && s[2] == '"') {
                *in_text_block = 0;
                s += 3;
                dst[o++] = ' ';
            } else {
                s++;
            }
            continue;
        }
        if (*in_block_comment) {
            if (s + 1 < end && s[0] == '*' && s[1] == '/') {
                *in_block_comment = 0;
                s += 2;
            } else {
                s++;
            }
            continue;
        }
        if (s + 1 < end && s[0] == '/' && s[1] == '/') break;
        if (s + 1 < end && s[0] == '/' && s[1] == '*') {
            *in_block_comment = 1;
            s += 2;
            continue;
        }
        if (s + 2 < end && s[0] == '"' && s[1] == '"' && s[2] == '"') {
            *in_text_block = 1;
            s += 3;
            dst[o++] = ' ';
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

/* Skip zero or more Java annotations (@Foo, @pkg.Foo(...)) at *pp.
   Sets *out_hook if any framework/test annotation is seen.
   Updates *annot_paren_depth if an annotation's '(' remains open at EOL. */
static const char *skip_annotations(const char *p, int *out_hook, int *annot_paren_depth) {
    while (*p) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p != '@') break;
        /* Do NOT eat '@interface' (annotation type declaration) */
        if (!strncmp(p + 1, "interface", 9) && !is_id_char(p[10])) break;
        p++;
        char aname[96];
        size_t ak = 0;
        while (*p && (is_id_char(*p) || *p == '.')) {
            char ch = *p++;
            if (ak + 1 < sizeof(aname)) aname[ak++] = ch;
        }
        aname[ak] = '\0';
        if (aname[0] && out_hook && is_framework_annotation(aname)) *out_hook = 1;
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == '(') {
            int pd = 1;
            p++;
            while (*p && pd > 0) {
                if (*p == '(') pd++;
                else if (*p == ')') pd--;
                p++;
            }
            if (pd > 0 && annot_paren_depth) {
                *annot_paren_depth = pd;
                return p;
            }
        }
    }
    while (*p && isspace((unsigned char)*p)) p++;
    return p;
}

static void java_add_field_tmp(JavaClass *c, const char *name, const char *type_str, int storage) {
    if (!name || !name[0] || is_java_keyword(name)) return;
    for (uint32_t i = 0; i < c->nfields; i++) {
        if (!strcmp(c->fields[i].name, name)) return;
    }
    if (c->nfields >= c->cap_fields) {
        c->cap_fields = c->cap_fields ? c->cap_fields * 2 : 16;
        c->fields = (JavaFieldTmp *)realloc(c->fields, c->cap_fields * sizeof(JavaFieldTmp));
    }
    JavaFieldTmp *f = &c->fields[c->nfields++];
    memset(f, 0, sizeof(*f));
    snprintf(f->name, sizeof(f->name), "%s", name);
    const char *base_t = (type_str && type_str[0]) ? type_str : "Object";
    strip_type_base(base_t, f->base_type, sizeof(f->base_type));
    if (storage == 3)      snprintf(f->type_str, sizeof(f->type_str), "%s [enum]", base_t);
    else if (storage == 2) snprintf(f->type_str, sizeof(f->type_str), "%s [const]", base_t);
    else if (storage == 1) snprintf(f->type_str, sizeof(f->type_str), "%s [static]", base_t);
    else                   snprintf(f->type_str, sizeof(f->type_str), "%s", base_t);
    f->size_bytes = (storage == 0) ? (strchr(base_t, '[') ? 8u : java_type_size(f->base_type)) : 0u;
    f->storage = storage;
    f->ir_field_idx = INDEX_INVALID_IDX;
}

/* Parse a Java parameter/record-component list (contents inside '(...)' without outer parens)
   into fields of a record or local vars of a method. */
typedef struct {
    char name[96];
    char type[96];
} ParamPair;

static int parse_param_list(const char *s, ParamPair *out, int max_out) {
    int n = 0;
    const char *p = s;
    while (*p && n < max_out) {
        while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
        if (!*p) break;

        /* Extract one comma-separated parameter (respecting <...> and (...)) */
        const char *seg_start = p;
        int gen = 0, par = 0;
        while (*p) {
            if (*p == '<') gen++;
            else if (*p == '>') { if (gen > 0) gen--; }
            else if (*p == '(') par++;
            else if (*p == ')') { if (par > 0) par--; else break; }
            else if (*p == ',' && gen == 0 && par == 0) break;
            p++;
        }
        const char *seg_end = p;
        while (seg_end > seg_start && isspace((unsigned char)seg_end[-1])) seg_end--;
        if (seg_end <= seg_start) continue;

        /* Copy segment to scratch buffer and skip leading annotations/final */
        char buf[256];
        size_t slen = (size_t)(seg_end - seg_start);
        if (slen >= sizeof(buf)) slen = sizeof(buf) - 1;
        memcpy(buf, seg_start, slen);
        buf[slen] = '\0';

        const char *q = skip_annotations(buf, NULL, NULL);
        if (!strncmp(q, "final", 5) && isspace((unsigned char)q[5])) {
            q += 5;
            while (*q && isspace((unsigned char)*q)) q++;
            q = skip_annotations(q, NULL, NULL);
        }

        /* Last identifier (possibly followed by []) is the parameter name */
        const char *e = q + strlen(q);
        while (e > q && (isspace((unsigned char)e[-1]) || e[-1] == '[' || e[-1] == ']')) e--;
        const char *name_end = e;
        while (e > q && is_id_char(e[-1])) e--;
        const char *name_start = e;
        if (name_end <= name_start || !is_id_start(*name_start)) continue;

        char pname[96];
        size_t nl = (size_t)(name_end - name_start);
        if (nl >= sizeof(pname)) nl = sizeof(pname) - 1;
        memcpy(pname, name_start, nl);
        pname[nl] = '\0';
        if (is_java_keyword(pname)) continue;

        /* Everything before name_start is the type */
        const char *type_end = name_start;
        while (type_end > q && isspace((unsigned char)type_end[-1])) type_end--;
        if (type_end <= q) continue;
        char raw_type[128];
        size_t tl = (size_t)(type_end - q);
        if (tl >= sizeof(raw_type)) tl = sizeof(raw_type) - 1;
        memcpy(raw_type, q, tl);
        raw_type[tl] = '\0';

        snprintf(out[n].name, sizeof(out[n].name), "%.*s", (int)sizeof(out[n].name) - 1, pname);
        snprintf(out[n].type, sizeof(out[n].type), "%.*s", (int)sizeof(out[n].type) - 1, raw_type);
        n++;
    }
    return n;
}

/* Parse Java type spelling at *pp (supports annotations, generics <...>, arrays [], dotted A.B). */
static void parse_java_type(const char **pp, char *out, size_t cap) {
    const char *r = *pp;
    size_t rk = 0;
    int gen = 0;
    while (*r) {
        if (*r == '<') {
            gen++;
            char ch = *r++;
            if (rk + 1 < cap) out[rk++] = ch;
            continue;
        }
        if (*r == '>') {
            if (gen > 0) gen--;
            char ch = *r++;
            if (rk + 1 < cap) out[rk++] = ch;
            continue;
        }
        if (gen > 0) {
            char ch = *r++;
            if (rk + 1 < cap) out[rk++] = ch;
            continue;
        }
        if (is_id_char(*r) || *r == '.' || *r == '[' || *r == ']') {
            char ch = *r++;
            if (rk + 1 < cap) out[rk++] = ch;
        } else {
            break;
        }
    }
    out[rk] = '\0';
    while (*r && isspace((unsigned char)*r)) r++;
    *pp = r;
}

/* Parse enum constant names from a cleaned line slice (updates *in_consts = 0 on ';'). */
static void parse_enum_consts_slice(JavaClass *cc, const char *s, int *paren_depth, int *in_consts) {
    const char *p = s;
    while (*p && *in_consts) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p || *p == '}') break;
        if (*paren_depth > 0) {
            if (*p == '(') (*paren_depth)++;
            else if (*p == ')') (*paren_depth)--;
            p++;
            continue;
        }
        if (*p == ';') { *in_consts = 0; break; }
        if (*p == ',') { p++; continue; }
        if (*p == '@') {
            int dummy = 0;
            p = skip_annotations(p, NULL, &dummy);
            if (dummy > 0) { *paren_depth += dummy; break; }
            continue;
        }
        if (*p == '{') {
            /* Skip inline anonymous body of enum constant */
            int bd = 1;
            p++;
            while (*p && bd > 0) {
                if (*p == '{') bd++;
                else if (*p == '}') bd--;
                p++;
            }
            continue;
        }
        if (is_id_start(*p)) {
            char cname[96];
            size_t k = 0;
            while (*p && is_id_char(*p)) {
                char ch = *p++;
                if (k + 1 < sizeof(cname)) cname[k++] = ch;
            }
            cname[k] = '\0';
            if (cname[0] && !is_java_keyword(cname)) {
                java_add_field_tmp(cc, cname, cc->short_name, 3);
            }
            while (*p && isspace((unsigned char)*p)) p++;
            if (*p == '(') {
                (*paren_depth)++;
                p++;
            }
            continue;
        }
        p++;
    }
}

/* Append trimmed fragment to a fixed buffer with space separator. */
static void append_frag(char *dst, size_t cap, const char *src) {
    if (!src || !src[0] || cap == 0) return;
    size_t cur = strlen(dst);
    if (cur + 2 >= cap) return;
    if (cur > 0) dst[cur++] = ' ';
    snprintf(dst + cur, cap - cur, "%s", src);
}

/* Extract first type identifier after 'extends' or 'implements' in a class header. */
static void parse_heritage(const char *q, char *out_extends, size_t ext_cap,
                           char *out_implements, size_t imp_cap) {
    const char *p = q;
    int gen = 0, par = 0;
    while (*p && *p != '{') {
        if (*p == '<') { gen++; p++; continue; }
        if (*p == '>') { if (gen > 0) gen--; p++; continue; }
        if (*p == '(') { par++; p++; continue; }
        if (*p == ')') { if (par > 0) par--; p++; continue; }
        if (gen > 0 || par > 0) { p++; continue; }
        if (is_id_start(*p)) {
            char tok[64];
            size_t tk = 0;
            while (*p && is_id_char(*p)) {
                char ch = *p++;
                if (tk + 1 < sizeof(tok)) tok[tk++] = ch;
            }
            tok[tk] = '\0';
            if (!strcmp(tok, "extends") && out_extends && !out_extends[0]) {
                while (*p && isspace((unsigned char)*p)) p++;
                char bt[96];
                parse_java_type(&p, bt, sizeof(bt));
                strip_type_base(bt, out_extends, ext_cap);
                continue;
            }
            if (!strcmp(tok, "implements") && out_implements && !out_implements[0]) {
                while (*p && isspace((unsigned char)*p)) p++;
                char bt[96];
                parse_java_type(&p, bt, sizeof(bt));
                strip_type_base(bt, out_implements, imp_cap);
                continue;
            }
            continue;
        }
        p++;
    }
}

/* ---- Pass 2: Local variable & type resolution helpers ---- */

typedef struct {
    char name[96];
    char type[96];
} LocalVar;

typedef struct {
    LocalVar vars[128];
    int count;
} LocalTable;

static void lt_add(LocalTable *lt, const char *name, const char *raw_type) {
    if (!name || !name[0] || is_java_keyword(name)) return;
    char bt[96];
    strip_type_base(raw_type, bt, sizeof(bt));
    if (!bt[0]) return;
    for (int i = 0; i < lt->count; i++) {
        if (!strcmp(lt->vars[i].name, name)) {
            snprintf(lt->vars[i].type, sizeof(lt->vars[i].type), "%s", bt);
            return;
        }
    }
    if (lt->count < 128) {
        snprintf(lt->vars[lt->count].name, sizeof(lt->vars[lt->count].name), "%s", name);
        snprintf(lt->vars[lt->count].type, sizeof(lt->vars[lt->count].type), "%s", bt);
        lt->count++;
    }
}

static const char *lt_find(const LocalTable *lt, const char *name) {
    for (int i = 0; i < lt->count; i++) {
        if (!strcmp(lt->vars[i].name, name)) return lt->vars[i].type;
    }
    return NULL;
}

/* Scan a cleaned method-body line for local variable declarations, enhanced-for
   vars, catch vars, and instanceof pattern variables. */
static void lt_scan_line(LocalTable *lt, const char *clean, const StrMap *class_name_map) {
    const char *p = clean;
    while (*p && isspace((unsigned char)*p)) p++;
    if (!*p) return;

    /* 1. Statement-leading local declaration: [final] Type var [= ... | ; | ,] */
    {
        const char *q = p;
        if (!strncmp(q, "final", 5) && isspace((unsigned char)q[5])) {
            q += 5;
            while (*q && isspace((unsigned char)*q)) q++;
        }
        if (is_id_start(*q)) {
            char tbuf[96];
            const char *q0 = q;
            parse_java_type(&q, tbuf, sizeof(tbuf));
            char bt[96];
            strip_type_base(tbuf, bt, sizeof(bt));
            int looks_type = (bt[0] && (isupper((unsigned char)bt[0]) || is_java_primitive_or_void(bt) ||
                              sm_get(class_name_map, bt, NULL, NULL, NULL)));
            if (looks_type && !is_java_keyword(bt) && is_id_start(*q)) {
                char vname[96];
                size_t vk = 0;
                const char *v0 = q;
                while (*q && is_id_char(*q)) {
                    char ch = *q++;
                    if (vk + 1 < sizeof(vname)) vname[vk++] = ch;
                }
                vname[vk] = '\0';
                while (*q && isspace((unsigned char)*q)) q++;
                if (vname[0] && !is_java_keyword(vname) &&
                    (*q == '=' || *q == ';' || *q == ',')) {
                    lt_add(lt, vname, bt);
                }
                (void)v0;
            }
            (void)q0;
        }
    }

    /* 2. Scan inline patterns: 'for (Type v', 'catch (Type v', 'instanceof Type v', '(Type v) ->' */
    for (const char *q = p; *q; q++) {
        if (!is_id_start(*q)) continue;
        const char *t0 = q;
        char kw[64];
        size_t kk = 0;
        while (*q && is_id_char(*q)) {
            char ch = *q++;
            if (kk + 1 < sizeof(kw)) kw[kk++] = ch;
        }
        kw[kk] = '\0';

        if (!strcmp(kw, "for") || !strcmp(kw, "catch")) {
            const char *r = q;
            while (*r && isspace((unsigned char)*r)) r++;
            if (*r == '(') {
                r++;
                while (*r && isspace((unsigned char)*r)) r++;
                if (!strncmp(r, "final", 5) && isspace((unsigned char)r[5])) {
                    r += 5;
                    while (*r && isspace((unsigned char)*r)) r++;
                }
                char tbuf[96];
                parse_java_type(&r, tbuf, sizeof(tbuf));
                char bt[96];
                strip_type_base(tbuf, bt, sizeof(bt));
                if (bt[0] && is_id_start(*r)) {
                    char vname[96];
                    size_t vk = 0;
                    while (*r && is_id_char(*r)) {
                        char ch = *r++;
                        if (vk + 1 < sizeof(vname)) vname[vk++] = ch;
                    }
                    vname[vk] = '\0';
                    while (*r && isspace((unsigned char)*r)) r++;
                    if (vname[0] && !is_java_keyword(vname) &&
                        (*r == ':' || *r == '=' || *r == ')' || *r == ';')) {
                        lt_add(lt, vname, bt);
                    }
                }
            }
        } else if (!strcmp(kw, "instanceof")) {
            const char *r = q;
            while (*r && isspace((unsigned char)*r)) r++;
            if (!strncmp(r, "final", 5) && isspace((unsigned char)r[5])) {
                r += 5;
                while (*r && isspace((unsigned char)*r)) r++;
            }
            char tbuf[96];
            parse_java_type(&r, tbuf, sizeof(tbuf));
            char bt[96];
            strip_type_base(tbuf, bt, sizeof(bt));
            if (bt[0] && is_id_start(*r)) {
                char vname[96];
                size_t vk = 0;
                while (*r && is_id_char(*r)) {
                    char ch = *r++;
                    if (vk + 1 < sizeof(vname)) vname[vk++] = ch;
                }
                vname[vk] = '\0';
                if (vname[0] && !is_java_keyword(vname)) {
                    lt_add(lt, vname, bt);
                }
            }
        }
        if (q > t0) q--;
    }

    /* 3. Typed lambda parameters: (Type name) -> */
    const char *arr = strstr(p, "->");
    if (arr && arr > p) {
        const char *rp = arr - 1;
        while (rp > p && isspace((unsigned char)*rp)) rp--;
        if (*rp == ')') {
            const char *lp = rp;
            int pd = 1;
            while (lp > p) {
                lp--;
                if (*lp == ')') pd++;
                else if (*lp == '(') { pd--; if (pd == 0) break; }
            }
            if (pd == 0 && *lp == '(' && rp > lp + 1) {
                char pbuf[256];
                size_t plen = (size_t)(rp - (lp + 1));
                if (plen >= sizeof(pbuf)) plen = sizeof(pbuf) - 1;
                memcpy(pbuf, lp + 1, plen);
                pbuf[plen] = '\0';
                ParamPair lps[8];
                int nl = parse_param_list(pbuf, lps, 8);
                for (int i = 0; i < nl; i++) lt_add(lt, lps[i].name, lps[i].type);
            }
        }
    }
}

/* Check if the token right after an identifier is a mutation operator (=, +=, -=, ++, --, etc.)
   or if the token right before is ++ / --. */
static int is_write_context(const char *line_start, const char *tok_start, const char *after) {
    if (!after) return 0;
    while (*after == ' ' || *after == '\t') after++;
    if (after[0] == '=' && after[1] != '=') return 1;
    if ((after[0] == '+' || after[0] == '-') && (after[1] == '=' || after[1] == after[0])) return 1;
    if ((after[0] == '*' || after[0] == '/' || after[0] == '%' ||
         after[0] == '&' || after[0] == '|' || after[0] == '^') && after[1] == '=') return 1;
    if ((after[0] == '<' && after[1] == '<' && after[2] == '=') ||
        (after[0] == '>' && after[1] == '>' && (after[2] == '=' || (after[2] == '>' && after[3] == '='))))
        return 1;
    /* Check prefix ++ or -- immediately preceding tok_start */
    if (tok_start && line_start && tok_start >= line_start + 2) {
        const char *pr = tok_start - 1;
        while (pr > line_start && (*pr == ' ' || *pr == '\t')) pr--;
        if (pr > line_start && ((pr[0] == '+' && pr[-1] == '+') || (pr[0] == '-' && pr[-1] == '-')))
            return 1;
    }
    return 0;
}

typedef struct {
    const JavaClass *classes;
    uint32_t nclasses;
    const JavaMethod *methods;
    uint32_t nmethods;
    const StrMap *class_name_map;
    const StrMap *class_field_map;
    const StrMap *class_field_type_map;
    const StrMap *global_field_map;
    const StrMap *full_method_map;
    const StrMap *short_method_map;
} JavaResolveCtx;

/* Resolve a type name (possibly nested or short) to a JavaClass index, or -1 if external/unknown. */
static int resolve_class_idx(const JavaResolveCtx *rc, const char *type_name, int own_ci) {
    if (!type_name || !type_name[0]) return -1;
    if (!strcmp(type_name, "this")) return own_ci;
    if (!strcmp(type_name, "super")) {
        if (own_ci >= 0 && rc->classes[own_ci].base_type[0])
            return resolve_class_idx(rc, rc->classes[own_ci].base_type, rc->classes[own_ci].parent_ci);
        return -1;
    }

    /* 1. Nested inside own class: Own.Name */
    if (own_ci >= 0) {
        char qk[224];
        snprintf(qk, sizeof(qk), "%s.%s", rc->classes[own_ci].name, type_name);
        uint32_t ci = 0;
        if (sm_get(rc->class_name_map, qk, &ci, NULL, NULL) && ci < rc->nclasses) return (int)ci;
        /* Sibling nested class inside parent class */
        int pci = rc->classes[own_ci].parent_ci;
        if (pci >= 0) {
            snprintf(qk, sizeof(qk), "%s.%s", rc->classes[pci].name, type_name);
            if (sm_get(rc->class_name_map, qk, &ci, NULL, NULL) && ci < rc->nclasses) return (int)ci;
        }
    }

    /* 2. Exact match in class_name_map (full Outer.Inner or top-level short name) */
    uint32_t ci = 0;
    if (sm_get(rc->class_name_map, type_name, &ci, NULL, NULL) && ci < rc->nclasses) return (int)ci;

    /* 3. Dotted external prefix? Try last 2 segments (e.g. dev.autisnautics.npc.ai.Order.Type -> Order.Type) */
    const char *dot = strrchr(type_name, '.');
    if (dot && dot[1]) {
        if (sm_get(rc->class_name_map, dot + 1, &ci, NULL, NULL) && ci < rc->nclasses) return (int)ci;
    }
    return -1;
}

/* Count top-level comma-separated arguments inside '(...)' starting at *p == '('.
   Returns >= 0 if ')' closes on this line, or -1 if multi-line / unbalanced. */
static int count_call_arity(const char *p) {
    if (!p || *p != '(') return -1;
    p++;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p == ')') return 0;
    if (!*p) return -1;
    int arity = 1;
    int par = 1, brk = 0, brc = 0, gen = 0;
    for (; *p && par > 0; p++) {
        if (*p == '(') par++;
        else if (*p == ')') { par--; if (par == 0) return arity; }
        else if (*p == '[') brk++;
        else if (*p == ']') { if (brk > 0) brk--; }
        else if (*p == '{') brc++;
        else if (*p == '}') { if (brc > 0) brc--; }
        else if (*p == '<') gen++;
        else if (*p == '>') { if (gen > 0) gen--; }
        else if (*p == ',' && par == 1 && brk == 0 && brc == 0 && gen == 0) arity++;
    }
    return -1;
}

/* Lookup method in class ci or its superclass/interface chain (up to 4 hops).
   When arity >= 0, prefers an exact-arity overload match ("Class.method#arity"). */
static int lookup_class_method(const JavaResolveCtx *rc, int ci, const char *mname, int arity,
                               uint32_t *out_ir_fn, int *out_mi) {
    int cur = ci;
    for (int hop = 0; hop < 4 && cur >= 0 && (uint32_t)cur < rc->nclasses; hop++) {
        char qk[240];
        uint32_t ir_fn = INDEX_INVALID_IDX, mi = INDEX_INVALID_IDX;
        if (arity >= 0) {
            snprintf(qk, sizeof(qk), "%s.%s#%d", rc->classes[cur].name, mname, arity);
            if (sm_get(rc->full_method_map, qk, &ir_fn, &mi, NULL)) {
                if (out_ir_fn) *out_ir_fn = ir_fn;
                if (out_mi) *out_mi = (int)mi;
                return 1;
            }
        }
        snprintf(qk, sizeof(qk), "%s.%s", rc->classes[cur].name, mname);
        if (sm_get(rc->full_method_map, qk, &ir_fn, &mi, NULL)) {
            if (out_ir_fn) *out_ir_fn = ir_fn;
            if (out_mi) *out_mi = (int)mi;
            return 1;
        }
        /* Try superclass, else interface */
        int next = -1;
        if (rc->classes[cur].base_type[0])
            next = resolve_class_idx(rc, rc->classes[cur].base_type, rc->classes[cur].parent_ci);
        if (next < 0 && rc->classes[cur].iface_type[0])
            next = resolve_class_idx(rc, rc->classes[cur].iface_type, rc->classes[cur].parent_ci);
        if (next == cur) break;
        cur = next;
    }
    return 0;
}

/* Lookup field in class ci or its superclass chain (up to 4 hops). */
static int lookup_class_field(const JavaResolveCtx *rc, int ci, const char *fname,
                              uint32_t *out_sidx, uint32_t *out_fidx, const char **out_ftype) {
    int cur = ci;
    for (int hop = 0; hop < 4 && cur >= 0 && (uint32_t)cur < rc->nclasses; hop++) {
        char qk[224];
        snprintf(qk, sizeof(qk), "%s.%s", rc->classes[cur].name, fname);
        uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
        if (sm_get(rc->class_field_map, qk, &sidx, &fidx, NULL)) {
            if (out_sidx) *out_sidx = sidx;
            if (out_fidx) *out_fidx = fidx;
            if (out_ftype) {
                uint32_t cslot = 0, fslot = 0;
                if (sm_get(rc->class_field_type_map, qk, &cslot, &fslot, NULL) &&
                    cslot < rc->nclasses && fslot < rc->classes[cslot].nfields) {
                    *out_ftype = rc->classes[cslot].fields[fslot].base_type;
                } else {
                    *out_ftype = NULL;
                }
            }
            return 1;
        }
        int next = -1;
        if (rc->classes[cur].base_type[0])
            next = resolve_class_idx(rc, rc->classes[cur].base_type, rc->classes[cur].parent_ci);
        if (next == cur) break;
        cur = next;
    }
    return 0;
}

/* Skip balanced (...) starting at *p == '('. Returns pointer past ')'. */
static const char *skip_parens(const char *p) {
    if (*p != '(') return p;
    int pd = 1;
    p++;
    while (*p && pd > 0) {
        if (*p == '(') pd++;
        else if (*p == ')') pd--;
        p++;
    }
    return p;
}

static int java_index_files(const IRBuilder *ir, const char **files, uint32_t nfiles, const char *src_root) {
    if (!ir || !files || nfiles == 0) return 0;

    JavaFile *jfs = (JavaFile *)calloc(nfiles, sizeof(JavaFile));
    JavaClass *classes = NULL; uint32_t nclasses = 0, cap_classes = 0;
    JavaMethod *methods = NULL; uint32_t nmethods = 0, cap_methods = 0;
    JavaFieldInitSpan *finits = NULL; uint32_t nfinits = 0, cap_finits = 0;

    /* Pass 1: Parse every .java file for types, fields, record components, enum constants, and methods */
    for (uint32_t fi = 0; fi < nfiles; fi++) {
        if ((fi & 31u) == 31u || fi + 1 == nfiles) {
            printf("introspect: progress %u/%u\n", fi + 1, nfiles);
            fflush(stdout);
        }
        jfs[fi] = load_java_file(files[fi]);
        if (jfs[fi].ml.nlines == 0) continue;

        java_rel_sid(src_root, files[fi], jfs[fi].file_sid, sizeof(jfs[fi].file_sid));
        jfs[fi].file_idx = ir->add_file(ir->ctx, files[fi], jfs[fi].file_sid, 0);

        int in_blk = 0;
        int in_txt = 0;
        int brace_depth = 0;
        int type_stack[16];
        int type_sp = 0;

        int open_method = -1;
        int open_method_depth = -1;

        int pending_hook = 0;
        int annot_paren_depth = 0;

        int in_field_init = 0;
        int field_init_depth = 0;
        int open_finit_idx = -1;

        int pending_rec_ci = -1;
        int rec_paren_depth = 0;
        char rec_params_buf[2048];
        rec_params_buf[0] = '\0';

        int pending_mh = -1;
        int mh_paren_depth = 0;

        int enum_paren_depth = 0;

        for (uint32_t ln = 0; ln < jfs[fi].ml.nlines; ln++) {
            char clean[2048];
            strip_java_line(jfs[fi].ml.lines[ln], clean, sizeof(clean), &in_blk, &in_txt);
            const char *p = clean;
            while (*p && isspace((unsigned char)*p)) p++;
            if (!*p) continue;

            int depth_before = brace_depth;
            int opens_here = 0, closes_here = 0;
            for (const char *b = p; *b; b++) {
                if (*b == '{') opens_here++;
                else if (*b == '}') closes_here++;
            }

            /* 1. Continuing a multi-line annotation @Foo(\n ... ) */
            if (annot_paren_depth > 0) {
                while (*p && annot_paren_depth > 0) {
                    if (*p == '(') annot_paren_depth++;
                    else if (*p == ')') annot_paren_depth--;
                    p++;
                }
                while (*p && isspace((unsigned char)*p)) p++;
                if (!*p) {
                    brace_depth += opens_here - closes_here;
                    if (brace_depth < 0) brace_depth = 0;
                    goto end_of_line;
                }
            }

            /* 2. Continuing a multi-line record header: record Foo(\n ... ) implements Bar { */
            if (pending_rec_ci >= 0) {
                const char *r = p;
                char frag[1024];
                size_t fk = 0;
                while (*r && rec_paren_depth > 0) {
                    if (*r == '(') rec_paren_depth++;
                    else if (*r == ')') {
                        rec_paren_depth--;
                        if (rec_paren_depth == 0) { r++; break; }
                    }
                    if (fk + 1 < sizeof(frag)) frag[fk++] = *r;
                    r++;
                }
                frag[fk] = '\0';
                append_frag(rec_params_buf, sizeof(rec_params_buf), frag);
                if (rec_paren_depth == 0) {
                    ParamPair rps[48];
                    int nr = parse_param_list(rec_params_buf, rps, 48);
                    for (int k = 0; k < nr; k++) {
                        java_add_field_tmp(&classes[pending_rec_ci], rps[k].name, rps[k].type, 0);
                    }
                    parse_heritage(r, classes[pending_rec_ci].base_type, sizeof(classes[pending_rec_ci].base_type),
                                   classes[pending_rec_ci].iface_type, sizeof(classes[pending_rec_ci].iface_type));
                    pending_rec_ci = -1;
                    rec_params_buf[0] = '\0';
                }
                brace_depth += opens_here - closes_here;
                if (brace_depth < 0) brace_depth = 0;
                goto end_of_line;
            }

            /* 3. Continuing a multi-line method header before '{' or ';' */
            if (pending_mh >= 0) {
                JavaMethod *cm = &methods[pending_mh];
                const char *r = p;
                if (mh_paren_depth > 0) {
                    char frag[512];
                    size_t fk = 0;
                    while (*r && mh_paren_depth > 0) {
                        if (*r == '(') mh_paren_depth++;
                        else if (*r == ')') {
                            mh_paren_depth--;
                            if (mh_paren_depth == 0) { r++; break; }
                        }
                        if (fk + 1 < sizeof(frag)) frag[fk++] = *r;
                        r++;
                    }
                    frag[fk] = '\0';
                    append_frag(cm->params, sizeof(cm->params), frag);
                }
                if (mh_paren_depth == 0) {
                    const char *ob = strchr(r, '{');
                    const char *sc = strchr(r, ';');
                    if (ob && (!sc || ob < sc)) {
                        cm->has_body = 1;
                        cm->body_start_line = ln + 1;
                        if (depth_before + opens_here - closes_here > classes[cm->class_idx].brace_depth + 1) {
                            open_method = pending_mh;
                            open_method_depth = classes[cm->class_idx].brace_depth + 1;
                        } else {
                            cm->end_line = ln + 1;
                        }
                        pending_mh = -1;
                    } else if (sc) {
                        cm->end_line = ln + 1;
                        pending_mh = -1;
                    }
                }
                brace_depth += opens_here - closes_here;
                if (brace_depth < 0) brace_depth = 0;
                goto end_of_line;
            }

            /* 4. Continuing a multi-line field initializer */
            if (in_field_init) {
                int bd = depth_before;
                int ended = 0;
                for (const char *s = p; *s; s++) {
                    if (*s == '{') bd++;
                    else if (*s == '}') { if (bd > 0) bd--; }
                    else if (*s == ';' && bd == field_init_depth) { ended = 1; }
                }
                brace_depth += opens_here - closes_here;
                if (brace_depth < 0) brace_depth = 0;
                if (ended && brace_depth <= field_init_depth) {
                    if (open_finit_idx >= 0) {
                        finits[open_finit_idx].end_line = ln + 1;
                        open_finit_idx = -1;
                    }
                    in_field_init = 0;
                }
                goto end_of_line;
            }

            /* 5. Only parse declarations when NOT inside a method body */
            if (open_method < 0) {
                /* package / import directives */
                if (!strncmp(p, "package ", 8)) {
                    const char *q = p + 8;
                    while (*q && isspace((unsigned char)*q)) q++;
                    size_t pk = 0;
                    while (*q && (is_id_char(*q) || *q == '.') && pk + 1 < sizeof(jfs[fi].package_name))
                        jfs[fi].package_name[pk++] = *q++;
                    jfs[fi].package_name[pk] = '\0';
                    brace_depth += opens_here - closes_here;
                    goto end_of_line;
                }
                if (!strncmp(p, "import ", 7)) {
                    const char *q = p + 7;
                    while (*q && isspace((unsigned char)*q)) q++;
                    int is_st = 0;
                    if (!strncmp(q, "static ", 7)) { is_st = 1; q += 7; while (*q && isspace((unsigned char)*q)) q++; }
                    char imp[128];
                    size_t ik = 0;
                    while (*q && (is_id_char(*q) || *q == '.' || *q == '*') && ik + 1 < sizeof(imp))
                        imp[ik++] = *q++;
                    imp[ik] = '\0';
                    jf_add_import(&jfs[fi], imp, is_st);
                    brace_depth += opens_here - closes_here;
                    goto end_of_line;
                }

                /* If inside an enum's constants header, parse enum constants until ';' */
                if (type_sp > 0) {
                    JavaClass *cur_cc = &classes[type_stack[type_sp - 1]];
                    if (cur_cc->is_enum && cur_cc->in_enum_consts &&
                        depth_before == cur_cc->brace_depth + 1) {
                        parse_enum_consts_slice(cur_cc, p, &enum_paren_depth, &cur_cc->in_enum_consts);
                        brace_depth += opens_here - closes_here;
                        if (brace_depth < 0) brace_depth = 0;
                        goto end_of_line;
                    }
                }

                /* Skip leading annotations (may leave annot_paren_depth > 0 on multi-line annotation) */
                const char *q = skip_annotations(p, &pending_hook, &annot_paren_depth);
                if (!*q) {
                    brace_depth += opens_here - closes_here;
                    if (brace_depth < 0) brace_depth = 0;
                    goto end_of_line;
                }

                /* Tokenize leading modifiers & type keywords */
                int is_pub = 0, is_priv = 0, is_stat = 0, is_final = 0;
                int found_type_kw = 0;
                char type_kw[32] = {0};

                while (*q) {
                    q = skip_annotations(q, &pending_hook, &annot_paren_depth);
                    if (!*q) break;
                    /* Annotation type: @interface */
                    if (*q == '@' && !strncmp(q + 1, "interface", 9) && !is_id_char(q[10])) {
                        found_type_kw = 1;
                        snprintf(type_kw, sizeof(type_kw), "@interface");
                        q += 10;
                        break;
                    }
                    if (!is_id_start(*q)) break;
                    const char *t0 = q;
                    char tok[64];
                    size_t tk = 0;
                    /* Handle hyphenated 'non-sealed' modifier */
                    if (!strncmp(q, "non-sealed", 10) && !is_id_char(q[10])) {
                        q += 10;
                        continue;
                    }
                    while (*q && is_id_char(*q)) {
                        char ch = *q++;
                        if (tk + 1 < sizeof(tok)) tok[tk++] = ch;
                    }
                    tok[tk] = '\0';
                    if (is_java_modifier(tok)) {
                        if (!strcmp(tok, "public")) is_pub = 1;
                        else if (!strcmp(tok, "private")) is_priv = 1;
                        else if (!strcmp(tok, "static")) is_stat = 1;
                        else if (!strcmp(tok, "final")) is_final = 1;
                        continue;
                    }
                    if (!strcmp(tok, "class") || !strcmp(tok, "interface") ||
                        !strcmp(tok, "enum") || !strcmp(tok, "record")) {
                        found_type_kw = 1;
                        snprintf(type_kw, sizeof(type_kw), "%.*s", (int)sizeof(type_kw) - 1, tok);
                        break;
                    }
                    q = t0;
                    break;
                }

                if (found_type_kw) {
                    while (*q && isspace((unsigned char)*q)) q++;
                    char tname[96];
                    size_t k = 0;
                    while (*q && is_id_char(*q)) {
                        char ch = *q++;
                        if (k + 1 < sizeof(tname)) tname[k++] = ch;
                    }
                    tname[k] = '\0';
                    if (tname[0]) {
                        if (nclasses >= cap_classes) {
                            cap_classes = cap_classes ? cap_classes * 2 : 128;
                            classes = (JavaClass *)realloc(classes, cap_classes * sizeof(JavaClass));
                        }
                        int ci = (int)nclasses++;
                        JavaClass *cc = &classes[ci];
                        memset(cc, 0, sizeof(*cc));
                        cc->parent_ci = (type_sp > 0) ? type_stack[type_sp - 1] : -1;
                        if (type_sp > 0) {
                            snprintf(cc->name, sizeof(cc->name), "%.63s.%.62s",
                                     classes[type_stack[type_sp - 1]].name, tname);
                        } else {
                            snprintf(cc->name, sizeof(cc->name), "%s", tname);
                        }
                        snprintf(cc->short_name, sizeof(cc->short_name), "%s", tname);
                        cc->file_slot = fi;
                        cc->line = ln + 1;
                        cc->is_public = is_pub || !is_priv;
                        cc->is_enum = !strcmp(type_kw, "enum");
                        cc->is_record = !strcmp(type_kw, "record");
                        cc->is_interface = (!strcmp(type_kw, "interface") || !strcmp(type_kw, "@interface"));
                        cc->in_enum_consts = cc->is_enum;
                        cc->brace_depth = depth_before;
                        cc->ir_struct_idx = INDEX_INVALID_IDX;

                        /* Skip optional type parameters <T, U> on class/interface/record */
                        while (*q && isspace((unsigned char)*q)) q++;
                        if (*q == '<') {
                            int gd = 1;
                            q++;
                            while (*q && gd > 0) {
                                if (*q == '<') gd++;
                                else if (*q == '>') gd--;
                                q++;
                            }
                            while (*q && isspace((unsigned char)*q)) q++;
                        }

                        /* Record component header: record Foo(int x, String y) implements Bar { */
                        if (cc->is_record && *q == '(') {
                            q++;
                            int pd = 1;
                            char rfrag[1024];
                            size_t rk = 0;
                            while (*q && pd > 0) {
                                if (*q == '(') pd++;
                                else if (*q == ')') {
                                    pd--;
                                    if (pd == 0) { q++; break; }
                                }
                                if (rk + 1 < sizeof(rfrag)) rfrag[rk++] = *q;
                                q++;
                            }
                            rfrag[rk] = '\0';
                            if (pd == 0) {
                                ParamPair rps[48];
                                int nr = parse_param_list(rfrag, rps, 48);
                                for (int i = 0; i < nr; i++) {
                                    java_add_field_tmp(cc, rps[i].name, rps[i].type, 0);
                                }
                                parse_heritage(q, cc->base_type, sizeof(cc->base_type),
                                               cc->iface_type, sizeof(cc->iface_type));
                            } else {
                                pending_rec_ci = ci;
                                rec_paren_depth = pd;
                                snprintf(rec_params_buf, sizeof(rec_params_buf), "%s", rfrag);
                            }
                        } else {
                            parse_heritage(q, cc->base_type, sizeof(cc->base_type),
                                           cc->iface_type, sizeof(cc->iface_type));
                        }

                        /* Single-line enum constants: public enum Type { A, B, C } */
                        if (cc->is_enum) {
                            const char *ob = strchr(q, '{');
                            if (ob) {
                                enum_paren_depth = 0;
                                parse_enum_consts_slice(cc, ob + 1, &enum_paren_depth, &cc->in_enum_consts);
                            }
                        }

                        if (type_sp < 16) type_stack[type_sp++] = ci;
                        pending_hook = 0;
                    }
                } else if (type_sp > 0) {
                    int cur_ci = type_stack[type_sp - 1];
                    JavaClass *cc = &classes[cur_ci];

                    /* Direct member level of enclosing type */
                    if (depth_before == cc->brace_depth + 1) {
                        /* Static initializer block: static { ... } */
                        if (is_stat && *q == '{') {
                            if (nmethods >= cap_methods) {
                                cap_methods = cap_methods ? cap_methods * 2 : 256;
                                methods = (JavaMethod *)realloc(methods, cap_methods * sizeof(JavaMethod));
                            }
                            int mi = (int)nmethods++;
                            JavaMethod *cm = &methods[mi];
                            memset(cm, 0, sizeof(*cm));
                            snprintf(cm->full_name, sizeof(cm->full_name), "%.140s.<clinit>", cc->name);
                            snprintf(cm->short_name, sizeof(cm->short_name), "<clinit>");
                            snprintf(cm->sig, sizeof(cm->sig), "static { ... }");
                            cm->file_slot = fi;
                            cm->class_idx = cur_ci;
                            cm->start_line = ln + 1;
                            cm->body_start_line = ln + 1;
                            cm->end_line = ln + 1;
                            cm->is_public = 1;
                            cm->is_static = 0;
                            cm->has_body = 1;
                            cm->ir_fn_idx = INDEX_INVALID_IDX;
                            if (opens_here > closes_here) {
                                open_method = mi;
                                open_method_depth = depth_before;
                            }
                            pending_hook = 0;
                            brace_depth += opens_here - closes_here;
                            if (brace_depth < 0) brace_depth = 0;
                            goto end_of_line;
                        }

                        /* Skip generic method type params: <T extends Foo> ReturnType name(...) */
                        const char *r = q;
                        if (*r == '<') {
                            int gd = 1;
                            r++;
                            while (*r && gd > 0) {
                                if (*r == '<') gd++;
                                else if (*r == '>') gd--;
                                r++;
                            }
                            while (*r && isspace((unsigned char)*r)) r++;
                            r = skip_annotations(r, &pending_hook, &annot_paren_depth);
                        }

                        char rtype[96];
                        parse_java_type(&r, rtype, sizeof(rtype));
                        /* Skip any inline type annotation before identifier */
                        if (*r == '@') r = skip_annotations(r, &pending_hook, &annot_paren_depth);

                        int is_ctor = (!strcmp(rtype, cc->short_name) &&
                                       (*r == '(' || (cc->is_record && *r == '{')));
                        char mname[96] = {0};
                        if (is_ctor) {
                            snprintf(mname, sizeof(mname), "%s", rtype);
                        } else if (is_id_start(*r)) {
                            size_t mk = 0;
                            while (*r && is_id_char(*r)) {
                                char ch = *r++;
                                if (mk + 1 < sizeof(mname)) mname[mk++] = ch;
                            }
                            mname[mk] = '\0';
                            while (*r && isspace((unsigned char)*r)) r++;
                        }

                        int valid_rtype = (rtype[0] && (is_ctor || is_java_primitive_or_void(rtype) ||
                                                        !is_java_keyword(rtype)));
                        if (mname[0] && !is_java_keyword(mname) && valid_rtype) {
                            if (*r == '(' || (is_ctor && cc->is_record && *r == '{')) {
                                /* Method or Constructor */
                                if (nmethods >= cap_methods) {
                                    cap_methods = cap_methods ? cap_methods * 2 : 256;
                                    methods = (JavaMethod *)realloc(methods, cap_methods * sizeof(JavaMethod));
                                }
                                int mi = (int)nmethods++;
                                JavaMethod *cm = &methods[mi];
                                memset(cm, 0, sizeof(*cm));
                                snprintf(cm->full_name, sizeof(cm->full_name), "%.110s.%.78s", cc->name, mname);
                                snprintf(cm->short_name, sizeof(cm->short_name), "%s", mname);
                                if (!is_ctor) strip_type_base(rtype, cm->ret_type, sizeof(cm->ret_type));
                                else snprintf(cm->ret_type, sizeof(cm->ret_type), "%.*s", (int)sizeof(cm->ret_type) - 1, cc->name);
                                snprintf(cm->sig, sizeof(cm->sig), "%.*s", (int)sizeof(cm->sig) - 1, p);
                                cm->file_slot = fi;
                                cm->class_idx = cur_ci;
                                cm->start_line = ln + 1;
                                cm->body_start_line = ln + 1;
                                cm->end_line = ln + 1;
                                cm->is_ctor = is_ctor;
                                cm->ir_fn_idx = INDEX_INVALID_IDX;

                                /* Extract parameter slice (single or multi-line) */
                                int pd = 0;
                                const char *after_params = r;
                                if (*r == '(') {
                                    pd = 1;
                                    r++;
                                    size_t pk = 0;
                                    while (*r && pd > 0) {
                                        if (*r == '(') pd++;
                                        else if (*r == ')') {
                                            pd--;
                                            if (pd == 0) { r++; break; }
                                        }
                                        if (pk + 1 < sizeof(cm->params)) cm->params[pk++] = *r;
                                        r++;
                                    }
                                    cm->params[pk] = '\0';
                                    after_params = r;
                                }

                                /* Empty private no-arg utility constructor (e.g. private Foo() {}) is intentional */
                                int is_empty_priv_ctor = (is_ctor && is_priv && !cm->params[0] &&
                                                          opens_here > 0 && opens_here == closes_here);
                                int is_priv_helper = (is_priv && !pending_hook && !is_empty_priv_ctor && !cc->is_interface);
                                cm->is_public = !is_priv_helper;
                                cm->is_static = is_priv_helper;

                                if (pd > 0) {
                                    /* Multi-line parameter list */
                                    pending_mh = mi;
                                    mh_paren_depth = pd;
                                } else {
                                    const char *ob = strchr(after_params, '{');
                                    const char *sc = strchr(after_params, ';');
                                    if (ob && (!sc || ob < sc)) {
                                        cm->has_body = 1;
                                        if (opens_here > closes_here) {
                                            open_method = mi;
                                            open_method_depth = depth_before;
                                        }
                                    } else if (!sc) {
                                        /* '{' or 'throws ... {' is on a following line */
                                        pending_mh = mi;
                                        mh_paren_depth = 0;
                                    }
                                }
                                pending_hook = 0;
                            } else if (*r == ';' || *r == '=' || *r == ',' || *r == '[') {
                                /* Field declaration (possibly C-style array name[] or multi-declarator) */
                                while (*r == '[' || *r == ']' || isspace((unsigned char)*r)) r++;
                                int storage = ((is_stat && is_final) || cc->is_interface) ? 2 : (is_stat ? 1 : 0);
                                java_add_field_tmp(cc, mname, rtype, storage);

                                /* Comma-separated declarators on the same line: int x = 1, y = 2; */
                                int has_semi = 0;
                                int par = 0, br = 0;
                                for (const char *s = r; *s; s++) {
                                    if (*s == '(' || *s == '[') par++;
                                    else if (*s == ')' || *s == ']') { if (par > 0) par--; }
                                    else if (*s == '{') br++;
                                    else if (*s == '}') { if (br > 0) br--; }
                                    else if (*s == ';' && par == 0 && br == 0) { has_semi = 1; break; }
                                    else if (*s == ',' && par == 0 && br == 0) {
                                        s++;
                                        while (*s && isspace((unsigned char)*s)) s++;
                                        if (!*s || *s == ';') break;
                                        char extra[96];
                                        size_t ek = 0;
                                        while (*s && is_id_char(*s)) {
                                            char ch = *s++;
                                            if (ek + 1 < sizeof(extra)) extra[ek++] = ch;
                                        }
                                        extra[ek] = '\0';
                                        if (extra[0] && !is_java_keyword(extra))
                                            java_add_field_tmp(cc, extra, rtype, storage);
                                        if (!*s || *s == ';') { if (*s == ';') has_semi = 1; break; }
                                        s--;
                                    }
                                }
                                if (strchr(r, '=')) {
                                    if (nfinits >= cap_finits) {
                                        cap_finits = cap_finits ? cap_finits * 2 : 128;
                                        finits = (JavaFieldInitSpan *)realloc(finits, cap_finits * sizeof(JavaFieldInitSpan));
                                    }
                                    int fii = (int)nfinits++;
                                    finits[fii] = (JavaFieldInitSpan){ fi, cur_ci, ln + 1, ln + 1, is_stat };
                                    if (!has_semi) open_finit_idx = fii;
                                }
                                if (!has_semi) {
                                    in_field_init = 1;
                                    field_init_depth = depth_before;
                                }
                                pending_hook = 0;
                            }
                        }
                    }
                }
            }

            brace_depth += opens_here - closes_here;
            if (brace_depth < 0) brace_depth = 0;

end_of_line:
            if (open_method >= 0 && closes_here > 0 && brace_depth <= open_method_depth) {
                methods[open_method].end_line = ln + 1;
                open_method = -1;
            }
            while (type_sp > 0 && closes_here > 0 && brace_depth <= classes[type_stack[type_sp - 1]].brace_depth) {
                type_sp--;
                enum_paren_depth = 0;
            }
        }
    }

    /* Pass 1b: Emit structs, fields, and methods into IRBuilder; build O(1) lookup maps */
    StrMap class_name_map, class_field_map, class_field_type_map, global_field_map;
    StrMap full_method_map, short_method_map;
    uint32_t total_fields = 0;
    for (uint32_t ci = 0; ci < nclasses; ci++) total_fields += classes[ci].nfields + 1;

    sm_init(&class_name_map, nclasses * 2 + 32);
    sm_init(&class_field_map, total_fields * 2 + 32);
    sm_init(&class_field_type_map, total_fields * 2 + 32);
    sm_init(&global_field_map, total_fields + 32);
    sm_init(&full_method_map, nmethods * 2 + 32);
    sm_init(&short_method_map, nmethods + 32);

    uint32_t key_cap = total_fields * 2 + nmethods * 2 + 64;
    char **key_pool = (char **)malloc(key_cap * sizeof(char *));
    uint32_t nkeys = 0;

    for (uint32_t ci = 0; ci < nclasses; ci++) {
        JavaClass *cc = &classes[ci];
        JavaFile *jf = &jfs[cc->file_slot];
        uint32_t si = ir->add_struct(ir->ctx, cc->name, jf->file_idx, jf->file_sid,
                                     cc->line, 0, 8, cc->is_public);
        cc->ir_struct_idx = si;
        sm_put(&class_name_map, cc->name, ci, si);
        if (strcmp(cc->name, cc->short_name) != 0) {
            sm_put(&class_name_map, cc->short_name, ci, si);
        }

        uint32_t off = 0;
        for (int pass = 0; pass < 4; pass++) {
            for (uint32_t k = 0; k < cc->nfields; k++) {
                if (cc->fields[k].storage != pass) continue;
                uint32_t f_sz = (pass == 0) ? cc->fields[k].size_bytes : 0u;
                uint32_t fi_idx = ir->add_field(ir->ctx, si, cc->fields[k].name,
                                                cc->fields[k].type_str, off, f_sz);
                off += f_sz;
                cc->fields[k].ir_field_idx = fi_idx;
                if (fi_idx != INDEX_INVALID_IDX) {
                    char ckey[256];
                    snprintf(ckey, sizeof(ckey), "%s.%s", cc->name, cc->fields[k].name);
                    char *dup = strdup(ckey);
                    if (nkeys >= key_cap) {
                        key_cap *= 2;
                        key_pool = (char **)realloc(key_pool, key_cap * sizeof(char *));
                    }
                    key_pool[nkeys++] = dup;
                    sm_put(&class_field_map, dup, si, fi_idx);
                    sm_put(&class_field_type_map, dup, ci, k);
                    if (pass != 3) {
                        sm_put(&global_field_map, cc->fields[k].name, si, fi_idx);
                    }
                }
            }
        }
    }

    for (uint32_t mi = 0; mi < nmethods; mi++) {
        JavaMethod *cm = &methods[mi];
        JavaFile *jf = &jfs[cm->file_slot];
        ParamPair ptmp[32];
        cm->arity = cm->params[0] ? parse_param_list(cm->params, ptmp, 32) : 0;
        cm->ir_fn_idx = ir->add_func(ir->ctx, cm->full_name, jf->file_idx, jf->file_sid,
                                     cm->start_line, cm->end_line, cm->sig,
                                     cm->is_public, cm->is_static);
        sm_put(&full_method_map, cm->full_name, cm->ir_fn_idx, mi);
        char akey[224];
        snprintf(akey, sizeof(akey), "%s#%d", cm->full_name, cm->arity);
        char *adup = strdup(akey);
        if (nkeys >= key_cap) {
            key_cap *= 2;
            key_pool = (char **)realloc(key_pool, key_cap * sizeof(char *));
        }
        key_pool[nkeys++] = adup;
        sm_put(&full_method_map, adup, cm->ir_fn_idx, mi);
        if (!cm->is_ctor && strcmp(cm->short_name, "<clinit>") != 0) {
            sm_put(&short_method_map, cm->short_name, cm->ir_fn_idx, mi);
        }
    }

    JavaResolveCtx rc = {
        classes, nclasses,
        methods, nmethods,
        &class_name_map, &class_field_map, &class_field_type_map,
        &global_field_map, &full_method_map, &short_method_map
    };

    /* Pass 2: Scan method bodies for CALL, CALLBACK (::), READ, MUTATE, and INIT edges */
    for (uint32_t mi = 0; mi < nmethods; mi++) {
        JavaMethod *cm = &methods[mi];
        if (cm->ir_fn_idx == INDEX_INVALID_IDX || !cm->has_body) continue;
        JavaFile *jf = &jfs[cm->file_slot];
        int own_ci = cm->class_idx;

        LocalTable locals;
        locals.count = 0;
        if (cm->params[0]) {
            ParamPair ps[32];
            int np = parse_param_list(cm->params, ps, 32);
            for (int i = 0; i < np; i++) lt_add(&locals, ps[i].name, ps[i].type);
        }

        int in_blk = 0;
        int in_txt = 0;
        uint32_t scan_start = cm->body_start_line ? cm->body_start_line : cm->start_line;

        for (uint32_t ln = scan_start; ln <= cm->end_line && ln <= jf->ml.nlines; ln++) {
            char clean[2048];
            strip_java_line(jf->ml.lines[ln - 1], clean, sizeof(clean), &in_blk, &in_txt);
            if (ln == scan_start) {
                const char *body = strchr(clean, '{');
                if (!body) continue;
                memmove(clean, body + 1, strlen(body + 1) + 1);
            }
            if (!clean[0]) continue;

            lt_scan_line(&locals, clean, &class_name_map);

            for (const char *q = clean; *q; q++) {
                if (!is_id_start(*q)) continue;
                const char *id0 = q;
                char id[96];
                size_t k = 0;
                while (*q && is_id_char(*q)) {
                    char ch = *q++;
                    if (k + 1 < sizeof(id)) id[k++] = ch;
                }
                id[k] = '\0';
                if (!id[0]) continue;

                /* 1. Constructor instantiation: new Foo(...) / new Outer.Inner(...) */
                if (!strcmp(id, "new")) {
                    const char *r = q;
                    while (*r && isspace((unsigned char)*r)) r++;
                    if (is_id_start(*r)) {
                        char tbuf[128];
                        parse_java_type(&r, tbuf, sizeof(tbuf));
                        char bt[96];
                        strip_type_base(tbuf, bt, sizeof(bt));
                        int tci = resolve_class_idx(&rc, bt, own_ci);
                        if (tci >= 0) {
                            int carity = (*r == '(') ? count_call_arity(r) : -1;
                            uint32_t to_fn = INDEX_INVALID_IDX;
                            int cmi = -1;
                            if (lookup_class_method(&rc, tci, classes[tci].short_name, carity, &to_fn, &cmi)) {
                                if (to_fn != cm->ir_fn_idx) {
                                    ir->add_edge(ir->ctx, EDGE_CALL, cm->ir_fn_idx, to_fn,
                                                 INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, classes[tci].short_name);
                                }
                            } else if (classes[tci].ir_struct_idx != INDEX_INVALID_IDX &&
                                       classes[tci].nfields > 0 &&
                                       classes[tci].fields[0].ir_field_idx != INDEX_INVALID_IDX) {
                                /* Record or class with implicit default constructor -> INIT edge on first field */
                                ir->add_edge(ir->ctx, EDGE_INIT, cm->ir_fn_idx, INDEX_INVALID_IDX,
                                             classes[tci].ir_struct_idx, classes[tci].fields[0].ir_field_idx,
                                             ln, classes[tci].fields[0].name);
                            }
                        }
                        q = (r > id0) ? (r - 1) : id0;
                        continue;
                    }
                    if (q > id0) q--;
                    continue;
                }

                /* Allow 'this' and 'super' as dot/:: receivers; skip other keywords */
                int is_this_super = (!strcmp(id, "this") || !strcmp(id, "super"));
                if (!is_this_super && is_java_keyword(id)) {
                    if (q > id0) q--;
                    continue;
                }

                const char *after = q;
                while (*after == ' ' || *after == '\t') after++;

                /* 2. Method reference: Target::method or Target::new */
                if (after[0] == ':' && after[1] == ':') {
                    const char *r = after + 2;
                    while (*r == ' ' || *r == '\t') r++;
                    if (is_id_start(*r)) {
                        char mref[96];
                        size_t mk = 0;
                        while (*r && is_id_char(*r)) {
                            char ch = *r++;
                            if (mk + 1 < sizeof(mref)) mref[mk++] = ch;
                        }
                        mref[mk] = '\0';

                        /* Determine target class of 'id' */
                        int tci = -1;
                        int known_ext = 0;
                        if (is_this_super) {
                            tci = resolve_class_idx(&rc, id, own_ci);
                        } else {
                            const char *lt = lt_find(&locals, id);
                            if (lt) {
                                tci = resolve_class_idx(&rc, lt, own_ci);
                                if (tci < 0) known_ext = 1;
                            } else {
                                uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
                                const char *ft = NULL;
                                if (own_ci >= 0 && lookup_class_field(&rc, own_ci, id, &sidx, &fidx, &ft)) {
                                    ir->add_edge(ir->ctx, EDGE_READ, cm->ir_fn_idx, INDEX_INVALID_IDX, sidx, fidx, ln, id);
                                    if (ft) tci = resolve_class_idx(&rc, ft, own_ci);
                                    if (tci < 0) known_ext = 1;
                                } else {
                                    tci = resolve_class_idx(&rc, id, own_ci);
                                    if (tci < 0 && isupper((unsigned char)id[0])) known_ext = 1;
                                }
                            }
                        }

                        uint32_t to_fn = INDEX_INVALID_IDX;
                        int cmi = -1;
                        if (tci >= 0) {
                            const char *lookup_m = !strcmp(mref, "new") ? classes[tci].short_name : mref;
                            if (lookup_class_method(&rc, tci, lookup_m, -1, &to_fn, &cmi)) {
                                if (to_fn != cm->ir_fn_idx) {
                                    ir->add_edge(ir->ctx, EDGE_CALLBACK, cm->ir_fn_idx, to_fn,
                                                 INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, lookup_m);
                                }
                            } else if (classes[tci].is_record) {
                                uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
                                if (lookup_class_field(&rc, tci, mref, &sidx, &fidx, NULL)) {
                                    ir->add_edge(ir->ctx, EDGE_READ, cm->ir_fn_idx, INDEX_INVALID_IDX,
                                                 sidx, fidx, ln, mref);
                                }
                            }
                        } else if (!known_ext && strcmp(mref, "new") != 0 && !is_common_stdlib_method(mref)) {
                            uint32_t cnt = 0;
                            if (sm_get(&short_method_map, mref, &to_fn, NULL, &cnt) && cnt == 1 &&
                                to_fn != cm->ir_fn_idx) {
                                ir->add_edge(ir->ctx, EDGE_CALLBACK, cm->ir_fn_idx, to_fn,
                                             INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, mref);
                            }
                        }
                        q = r - 1;
                        continue;
                    }
                }

                /* 3. Dot chain: a.b.c(...) or a.b::c or a.b */
                if (*after == '.' && is_id_start(after[1])) {
                    /* Resolve initial receiver 'id' */
                    int cur_ci = -1;
                    int known_ext = 0;
                    if (is_this_super) {
                        cur_ci = resolve_class_idx(&rc, id, own_ci);
                    } else {
                        const char *lt = lt_find(&locals, id);
                        if (lt) {
                            cur_ci = resolve_class_idx(&rc, lt, own_ci);
                            if (cur_ci < 0) known_ext = 1;
                        } else {
                            uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
                            const char *ft = NULL;
                            if (own_ci >= 0 && lookup_class_field(&rc, own_ci, id, &sidx, &fidx, &ft)) {
                                ir->add_edge(ir->ctx, EDGE_READ, cm->ir_fn_idx, INDEX_INVALID_IDX, sidx, fidx, ln, id);
                                if (ft) cur_ci = resolve_class_idx(&rc, ft, own_ci);
                                if (cur_ci < 0) known_ext = 1;
                            } else {
                                cur_ci = resolve_class_idx(&rc, id, own_ci);
                                if (cur_ci < 0 && isupper((unsigned char)id[0])) known_ext = 1;
                            }
                        }
                    }

                    const char *cursor = after;
                    int chain_steps = 0;
                    while (*cursor == '.' && is_id_start(cursor[1]) && chain_steps++ < 12) {
                        const char *seg_tok = cursor + 1;
                        const char *r = seg_tok;
                        char seg[96];
                        size_t rk = 0;
                        while (*r && is_id_char(*r)) {
                            char ch = *r++;
                            if (rk + 1 < sizeof(seg)) seg[rk++] = ch;
                        }
                        seg[rk] = '\0';
                        const char *ra = r;
                        while (*ra == ' ' || *ra == '\t') ra++;

                        /* Check if cur_ci.seg is a nested class (e.g. Order.Type, Plan.Missing) */
                        if (cur_ci >= 0 && *ra != '(') {
                            char nested[224];
                            snprintf(nested, sizeof(nested), "%s.%s", classes[cur_ci].name, seg);
                            uint32_t nci = 0;
                            if (sm_get(&class_name_map, nested, &nci, NULL, NULL) && nci < nclasses) {
                                cur_ci = (int)nci;
                                known_ext = 0;
                                /* Handle nested class method reference: Plan.Missing::item */
                                if (ra[0] == ':' && ra[1] == ':') {
                                    const char *mr = ra + 2;
                                    while (*mr == ' ' || *mr == '\t') mr++;
                                    if (is_id_start(*mr)) {
                                        char mref[96];
                                        size_t mk = 0;
                                        while (*mr && is_id_char(*mr)) {
                                            char ch = *mr++;
                                            if (mk + 1 < sizeof(mref)) mref[mk++] = ch;
                                        }
                                        mref[mk] = '\0';
                                        const char *lookup_m = !strcmp(mref, "new") ? classes[cur_ci].short_name : mref;
                                        uint32_t to_fn = INDEX_INVALID_IDX;
                                        int cmi = -1;
                                        if (lookup_class_method(&rc, cur_ci, lookup_m, -1, &to_fn, &cmi)) {
                                            if (to_fn != cm->ir_fn_idx) {
                                                ir->add_edge(ir->ctx, EDGE_CALLBACK, cm->ir_fn_idx, to_fn,
                                                             INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, lookup_m);
                                            }
                                        } else if (classes[cur_ci].is_record) {
                                            uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
                                            if (lookup_class_field(&rc, cur_ci, mref, &sidx, &fidx, NULL)) {
                                                ir->add_edge(ir->ctx, EDGE_READ, cm->ir_fn_idx, INDEX_INVALID_IDX,
                                                             sidx, fidx, ln, mref);
                                            }
                                        }
                                        cursor = mr;
                                        break;
                                    }
                                }
                                cursor = ra;
                                continue;
                            }
                        }

                        if (*ra == '(') {
                            /* Chained method call: recv.seg(...) */
                            uint32_t to_fn = INDEX_INVALID_IDX;
                            int cmi = -1;
                            int resolved_call = 0;
                            int carity = count_call_arity(ra);
                            if (cur_ci >= 0) {
                                if (lookup_class_method(&rc, cur_ci, seg, carity, &to_fn, &cmi)) {
                                    resolved_call = 1;
                                    if (to_fn != cm->ir_fn_idx) {
                                        ir->add_edge(ir->ctx, EDGE_CALL, cm->ir_fn_idx, to_fn,
                                                     INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, seg);
                                    }
                                    if (cmi >= 0 && (uint32_t)cmi < nmethods && methods[cmi].ret_type[0]) {
                                        cur_ci = resolve_class_idx(&rc, methods[cmi].ret_type, classes[cur_ci].parent_ci);
                                        known_ext = (cur_ci < 0);
                                    } else {
                                        cur_ci = -1;
                                        known_ext = 1;
                                    }
                                } else if (classes[cur_ci].is_record) {
                                    /* Record component accessor: r.sections(), p.missing() */
                                    uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
                                    const char *ft = NULL;
                                    if (lookup_class_field(&rc, cur_ci, seg, &sidx, &fidx, &ft)) {
                                        resolved_call = 1;
                                        ir->add_edge(ir->ctx, EDGE_READ, cm->ir_fn_idx, INDEX_INVALID_IDX,
                                                     sidx, fidx, ln, seg);
                                        cur_ci = ft ? resolve_class_idx(&rc, ft, classes[cur_ci].parent_ci) : -1;
                                        known_ext = (cur_ci < 0);
                                    }
                                }
                                if (!resolved_call) {
                                    cur_ci = -1;
                                    known_ext = 1;
                                }
                            } else if (!known_ext && !is_common_stdlib_method(seg)) {
                                uint32_t cnt = 0, tmp_mi = 0;
                                if (sm_get(&short_method_map, seg, &to_fn, &tmp_mi, &cnt) && cnt == 1) {
                                    if (to_fn != cm->ir_fn_idx) {
                                        ir->add_edge(ir->ctx, EDGE_CALL, cm->ir_fn_idx, to_fn,
                                                     INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, seg);
                                    }
                                    if (tmp_mi < nmethods && methods[tmp_mi].ret_type[0]) {
                                        cur_ci = resolve_class_idx(&rc, methods[tmp_mi].ret_type, -1);
                                        known_ext = (cur_ci < 0);
                                    }
                                }
                            }
                            /* Only continue chaining across simple () with no nested calls inside,
                               otherwise let the outer loop scan the arguments inside (...)! */
                            const char *after_p = skip_parens(ra);
                            int simple_args = (after_p == ra + 2); /* empty () like BotManager.get().hire(...) */
                            if (simple_args && (*after_p == '.' || (after_p[0] == ':' && after_p[1] == ':'))) {
                                if (after_p[0] == ':' && after_p[1] == ':') {
                                    /* e.g. server.join()::receive */
                                    cursor = after_p;
                                    break;
                                }
                                cursor = after_p;
                                continue;
                            }
                            cursor = ra;
                            break;
                        } else {
                            /* Field access: recv.seg */
                            int is_tail = (*ra != '.' && !(ra[0] == ':' && ra[1] == ':'));
                            int is_w = is_tail && is_write_context(clean, id0, ra);
                            uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
                            const char *ft = NULL;
                            if (cur_ci >= 0) {
                                if (lookup_class_field(&rc, cur_ci, seg, &sidx, &fidx, &ft)) {
                                    ir->add_edge(ir->ctx, is_w ? EDGE_MUTATE : EDGE_READ,
                                                 cm->ir_fn_idx, INDEX_INVALID_IDX, sidx, fidx, ln, seg);
                                    cur_ci = ft ? resolve_class_idx(&rc, ft, classes[cur_ci].parent_ci) : -1;
                                    known_ext = (cur_ci < 0);
                                } else {
                                    cur_ci = -1;
                                    known_ext = 1;
                                }
                            } else if (!known_ext) {
                                uint32_t cnt = 0;
                                if (sm_get(&global_field_map, seg, &sidx, &fidx, &cnt) && cnt == 1) {
                                    ir->add_edge(ir->ctx, is_w ? EDGE_MUTATE : EDGE_READ,
                                                 cm->ir_fn_idx, INDEX_INVALID_IDX, sidx, fidx, ln, seg);
                                }
                            }

                            /* Method reference after field chain: a.b::method */
                            if (ra[0] == ':' && ra[1] == ':') {
                                const char *mr = ra + 2;
                                while (*mr == ' ' || *mr == '\t') mr++;
                                if (is_id_start(*mr)) {
                                    char mref[96];
                                    size_t mk = 0;
                                    while (*mr && is_id_char(*mr)) {
                                        char ch = *mr++;
                                        if (mk + 1 < sizeof(mref)) mref[mk++] = ch;
                                    }
                                    mref[mk] = '\0';
                                    if (cur_ci >= 0) {
                                        uint32_t to_fn = INDEX_INVALID_IDX;
                                        int cmi = -1;
                                        if (lookup_class_method(&rc, cur_ci, mref, -1, &to_fn, &cmi) &&
                                            to_fn != cm->ir_fn_idx) {
                                            ir->add_edge(ir->ctx, EDGE_CALLBACK, cm->ir_fn_idx, to_fn,
                                                         INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, mref);
                                        }
                                    }
                                    cursor = mr;
                                    break;
                                }
                            }
                            cursor = ra;
                        }
                    }
                    q = (cursor > id0) ? (cursor - 1) : id0;
                    continue;
                }

                /* 4. Unqualified call: foo(...) */
                if (*after == '(' && !is_this_super) {
                    int carity = count_call_arity(after);
                    uint32_t to_fn = INDEX_INVALID_IDX;
                    int cmi = -1;
                    int resolved = 0;
                    if (own_ci >= 0) {
                        if (lookup_class_method(&rc, own_ci, id, carity, &to_fn, &cmi)) {
                            resolved = 1;
                        } else if (classes[own_ci].parent_ci >= 0 &&
                                   lookup_class_method(&rc, classes[own_ci].parent_ci, id, carity, &to_fn, &cmi)) {
                            resolved = 1;
                        } else if (classes[own_ci].is_record) {
                            uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
                            if (lookup_class_field(&rc, own_ci, id, &sidx, &fidx, NULL)) {
                                ir->add_edge(ir->ctx, EDGE_READ, cm->ir_fn_idx, INDEX_INVALID_IDX,
                                             sidx, fidx, ln, id);
                                resolved = 2;
                            }
                        }
                    }
                    /* Check static imports */
                    if (!resolved) {
                        for (uint32_t ii = 0; ii < jf->nimports; ii++) {
                            if (jf->imports[ii].is_static && !strcmp(jf->imports[ii].key, id)) {
                                const char *dot = strrchr(jf->imports[ii].target, '.');
                                if (dot) {
                                    char cpart[128];
                                    size_t cl = (size_t)(dot - jf->imports[ii].target);
                                    if (cl >= sizeof(cpart)) cl = sizeof(cpart) - 1;
                                    memcpy(cpart, jf->imports[ii].target, cl);
                                    cpart[cl] = '\0';
                                    int ici = resolve_class_idx(&rc, cpart, -1);
                                    if (ici >= 0 && lookup_class_method(&rc, ici, id, carity, &to_fn, &cmi)) {
                                        resolved = 1;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if (resolved == 1 && to_fn != INDEX_INVALID_IDX && to_fn != cm->ir_fn_idx) {
                        ir->add_edge(ir->ctx, EDGE_CALL, cm->ir_fn_idx, to_fn,
                                     INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, id);
                    }
                } else if (own_ci >= 0 && !is_this_super && !lt_find(&locals, id)) {
                    /* 5. Unqualified same-class (or inherited/enclosing) field READ/MUTATE */
                    uint32_t sidx = INDEX_INVALID_IDX, fidx = INDEX_INVALID_IDX;
                    int found = lookup_class_field(&rc, own_ci, id, &sidx, &fidx, NULL);
                    if (!found && classes[own_ci].parent_ci >= 0) {
                        found = lookup_class_field(&rc, classes[own_ci].parent_ci, id, &sidx, &fidx, NULL);
                    }
                    if (found) {
                        int is_w = is_write_context(clean, id0, after);
                        ir->add_edge(ir->ctx, is_w ? EDGE_MUTATE : EDGE_READ,
                                     cm->ir_fn_idx, INDEX_INVALID_IDX, sidx, fidx, ln, id);
                    }
                }
                if (q > id0) q--;
            }
        }
    }

    /* Pass 2b: Scan field initializers (attribute CALL/INIT edges to <clinit> or constructor) */
    for (uint32_t fii = 0; fii < nfinits; fii++) {
        const JavaFieldInitSpan *fs = &finits[fii];
        int own_ci = fs->class_idx;
        if (own_ci < 0 || (uint32_t)own_ci >= nclasses) continue;
        uint32_t owner_fn = INDEX_INVALID_IDX;
        if (fs->is_static) {
            lookup_class_method(&rc, own_ci, "<clinit>", -1, &owner_fn, NULL);
        }
        if (owner_fn == INDEX_INVALID_IDX) {
            lookup_class_method(&rc, own_ci, classes[own_ci].short_name, -1, &owner_fn, NULL);
        }
        if (owner_fn == INDEX_INVALID_IDX) continue;

        JavaFile *jf = &jfs[fs->file_slot];
        int in_blk = 0, in_txt = 0;
        for (uint32_t ln = fs->start_line; ln <= fs->end_line && ln <= jf->ml.nlines; ln++) {
            char clean[2048];
            strip_java_line(jf->ml.lines[ln - 1], clean, sizeof(clean), &in_blk, &in_txt);
            const char *eq = (ln == fs->start_line) ? strchr(clean, '=') : clean;
            if (!eq) continue;
            if (ln == fs->start_line) eq++;
            for (const char *q = eq; *q; q++) {
                if (!is_id_start(*q)) continue;
                const char *id0 = q;
                char id[96];
                size_t k = 0;
                while (*q && is_id_char(*q)) {
                    char ch = *q++;
                    if (k + 1 < sizeof(id)) id[k++] = ch;
                }
                id[k] = '\0';
                if (!id[0]) continue;
                if (!strcmp(id, "new")) {
                    const char *r = q;
                    while (*r && isspace((unsigned char)*r)) r++;
                    if (is_id_start(*r)) {
                        char tbuf[128], bt[96];
                        parse_java_type(&r, tbuf, sizeof(tbuf));
                        strip_type_base(tbuf, bt, sizeof(bt));
                        int tci = resolve_class_idx(&rc, bt, own_ci);
                        if (tci >= 0) {
                            int carity = (*r == '(') ? count_call_arity(r) : -1;
                            uint32_t to_fn = INDEX_INVALID_IDX;
                            if (lookup_class_method(&rc, tci, classes[tci].short_name, carity, &to_fn, NULL)) {
                                if (to_fn != owner_fn) {
                                    ir->add_edge(ir->ctx, EDGE_CALL, owner_fn, to_fn,
                                                 INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, classes[tci].short_name);
                                }
                            } else if (classes[tci].ir_struct_idx != INDEX_INVALID_IDX &&
                                       classes[tci].nfields > 0 &&
                                       classes[tci].fields[0].ir_field_idx != INDEX_INVALID_IDX) {
                                ir->add_edge(ir->ctx, EDGE_INIT, owner_fn, INDEX_INVALID_IDX,
                                             classes[tci].ir_struct_idx, classes[tci].fields[0].ir_field_idx,
                                             ln, classes[tci].fields[0].name);
                            }
                        }
                        q = (r > id0) ? (r - 1) : id0;
                        continue;
                    }
                    if (q > id0) q--;
                    continue;
                }
                if (is_java_keyword(id)) { if (q > id0) q--; continue; }
                const char *after = q;
                while (*after == ' ' || *after == '\t') after++;
                if (*after == '(') {
                    int carity = count_call_arity(after);
                    uint32_t to_fn = INDEX_INVALID_IDX;
                    if (lookup_class_method(&rc, own_ci, id, carity, &to_fn, NULL) && to_fn != owner_fn) {
                        ir->add_edge(ir->ctx, EDGE_CALL, owner_fn, to_fn,
                                     INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, id);
                    }
                } else if (*after == '.' && is_id_start(after[1])) {
                    int tci = resolve_class_idx(&rc, id, own_ci);
                    if (tci >= 0) {
                        const char *r = after + 1;
                        char seg[96];
                        size_t rk = 0;
                        while (*r && is_id_char(*r)) {
                            char ch = *r++;
                            if (rk + 1 < sizeof(seg)) seg[rk++] = ch;
                        }
                        seg[rk] = '\0';
                        while (*r == ' ' || *r == '\t') r++;
                        if (*r == '(') {
                            int carity = count_call_arity(r);
                            uint32_t to_fn = INDEX_INVALID_IDX;
                            if (lookup_class_method(&rc, tci, seg, carity, &to_fn, NULL) && to_fn != owner_fn) {
                                ir->add_edge(ir->ctx, EDGE_CALL, owner_fn, to_fn,
                                             INDEX_INVALID_IDX, INDEX_INVALID_IDX, ln, seg);
                            }
                        }
                    }
                }
                if (q > id0) q--;
            }
        }
    }

    free(finits);
    for (uint32_t i = 0; i < nkeys; i++) free(key_pool[i]);
    free(key_pool);
    sm_free(&class_name_map);
    sm_free(&class_field_map);
    sm_free(&class_field_type_map);
    sm_free(&global_field_map);
    sm_free(&full_method_map);
    sm_free(&short_method_map);
    for (uint32_t i = 0; i < nclasses; i++) free(classes[i].fields);
    free(classes);
    free(methods);
    for (uint32_t i = 0; i < nfiles; i++) free_java_file(&jfs[i]);
    free(jfs);
    return (int)nfiles;
}

const LangFrontend g_fe_java = {
    "java",
    java_matches_path,
    java_index_files
};
