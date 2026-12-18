/*
 * src/viewer/updater.cpp — Prospero-style self-updater against GitHub Releases.
 *
 * Design (adapted from InvalidArgument3's Prospero fork):
 *  - Zero HTTP/TLS library dependencies: shells out to system `curl -fsSL`
 *    (ships on Linux and Windows 10/11 System32\curl.exe) via WorkPool + os_proc.
 *  - Queries GitHub Releases API once silently on startup, or manually on demand.
 *  - Downloads the raw platform binary (ManagerC.exe / ManagerC-linux-x86_64)
 *    plus SHA256SUMS.txt, tracking progress via stat() + Content-Length header.
 *  - Verifies executable magic (MZ / ELF) AND SHA-256 digest before renaming
 *    the running binary aside (<exe>.old), installing the new binary, and
 *    scheduling a detached post-teardown relaunch.
 *  - Cleans up any leftover <exe>.old on the next startup.
 */
#include "viewer_state.h"
#include "work_pool.h"
#include "os_proc.h"
#include "imgui.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifndef MC_VERSION
#define MC_VERSION "dev"
#endif

namespace fs = std::filesystem;

#if defined(_WIN32)
#  define UPD_ASSET "ManagerC.exe"
#  define UPD_NEW   "ManagerC.new.exe"
#elif defined(__linux__) && defined(__x86_64__)
#  define UPD_ASSET "ManagerC-linux-x86_64"
#  define UPD_NEW   "ManagerC.new"
#endif

static constexpr const char *kDefaultReleasesApi =
    "https://api.github.com/repos/MunasheDov/ManagerC/releases?per_page=10";

/* ---------- Minimal pure-C SHA-256 (FIPS 180-4) ---------- */

struct Sha256Ctx {
    uint32_t state[8];
    uint64_t bits;
    uint8_t  buf[64];
    size_t   len;
};

static inline uint32_t sha_rotr(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

static void sha256_init(Sha256Ctx *c) {
    c->state[0] = 0x6a09e667u; c->state[1] = 0xbb67ae85u;
    c->state[2] = 0x3c6ef372u; c->state[3] = 0xa54ff53au;
    c->state[4] = 0x510e527fu; c->state[5] = 0x9b05688cu;
    c->state[6] = 0x1f83d9abu; c->state[7] = 0x5be0cd19u;
    c->bits = 0;
    c->len  = 0;
}

static void sha256_transform(Sha256Ctx *c, const uint8_t blk[64]) {
    static const uint32_t K[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
    };
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)blk[i * 4 + 0] << 24) |
               ((uint32_t)blk[i * 4 + 1] << 16) |
               ((uint32_t)blk[i * 4 + 2] <<  8) |
               ((uint32_t)blk[i * 4 + 3]);
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = sha_rotr(w[i - 15], 7) ^ sha_rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = sha_rotr(w[i - 2], 17) ^ sha_rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = c->state[0], b = c->state[1], cv = c->state[2], d = c->state[3];
    uint32_t e = c->state[4], f = c->state[5], g = c->state[6], h = c->state[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = sha_rotr(e, 6) ^ sha_rotr(e, 11) ^ sha_rotr(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + K[i] + w[i];
        uint32_t S0 = sha_rotr(a, 2) ^ sha_rotr(a, 13) ^ sha_rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & cv) ^ (b & cv);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = cv; cv = b; b = a; a = t1 + t2;
    }
    c->state[0] += a; c->state[1] += b; c->state[2] += cv; c->state[3] += d;
    c->state[4] += e; c->state[5] += f; c->state[6] += g;  c->state[7] += h;
}

static void sha256_update(Sha256Ctx *c, const uint8_t *data, size_t n) {
    c->bits += (uint64_t)n * 8u;
    size_t i = 0;
    if (c->len > 0) {
        while (i < n && c->len < 64) c->buf[c->len++] = data[i++];
        if (c->len == 64) {
            sha256_transform(c, c->buf);
            c->len = 0;
        }
    }
    while (i + 64 <= n) {
        sha256_transform(c, data + i);
        i += 64;
    }
    while (i < n) c->buf[c->len++] = data[i++];
}

static void sha256_final_hex(Sha256Ctx *c, char out_hex[65]) {
    uint64_t total_bits = c->bits;
    c->buf[c->len++] = 0x80u;
    if (c->len > 56) {
        while (c->len < 64) c->buf[c->len++] = 0;
        sha256_transform(c, c->buf);
        c->len = 0;
    }
    while (c->len < 56) c->buf[c->len++] = 0;
    for (int i = 0; i < 8; i++) {
        c->buf[56 + i] = (uint8_t)(total_bits >> (56 - i * 8));
    }
    sha256_transform(c, c->buf);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 8; i++) {
        uint32_t v = c->state[i];
        for (int j = 0; j < 8; j++) {
            out_hex[i * 8 + j] = hex[(v >> (28 - j * 4)) & 0xfu];
        }
    }
    out_hex[64] = '\0';
}

static bool sha256_file_hex(const std::string &path, char out_hex[65]) {
    FILE *fp = fopen(path.c_str(), "rb");
    if (!fp) return false;
    Sha256Ctx ctx;
    sha256_init(&ctx);
    uint8_t buf[65536];
    for (;;) {
        size_t n = fread(buf, 1, sizeof(buf), fp);
        if (n > 0) sha256_update(&ctx, buf, n);
        if (n < sizeof(buf)) {
            bool ok = !ferror(fp);
            fclose(fp);
            if (!ok) return false;
            sha256_final_hex(&ctx, out_hex);
            return true;
        }
    }
}

/* ---------- Minimal JSON parser for GitHub Releases API ---------- */

struct JsonVal {
    enum Type { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } type = J_NULL;
    bool b = false;
    int64_t num = 0;
    std::string str;
    std::vector<JsonVal> arr;
    std::vector<std::pair<std::string, JsonVal>> obj;

    const JsonVal *get(const char *key) const {
        if (type != J_OBJ) return nullptr;
        for (const auto &kv : obj) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }
    std::string str_or(const char *key) const {
        const JsonVal *v = get(key);
        return (v && v->type == J_STR) ? v->str : std::string();
    }
    bool bool_or(const char *key, bool def) const {
        const JsonVal *v = get(key);
        return (v && v->type == J_BOOL) ? v->b : def;
    }
    int64_t num_or(const char *key, int64_t def) const {
        const JsonVal *v = get(key);
        return (v && v->type == J_NUM) ? v->num : def;
    }
};

struct JsonParser {
    const char *p = nullptr;
    const char *end = nullptr;
    int depth = 0;

    void skip_ws() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    }

    static void append_utf8(std::string &out, uint32_t cp) {
        if (cp < 0x80u) {
            out.push_back((char)cp);
        } else if (cp < 0x800u) {
            out.push_back((char)(0xC0u | (cp >> 6)));
            out.push_back((char)(0x80u | (cp & 0x3Fu)));
        } else if (cp < 0x10000u) {
            out.push_back((char)(0xE0u | (cp >> 12)));
            out.push_back((char)(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back((char)(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0x10FFFFu) {
            out.push_back((char)(0xF0u | (cp >> 18)));
            out.push_back((char)(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back((char)(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back((char)(0x80u | (cp & 0x3Fu)));
        }
    }

    bool parse_hex4(uint32_t &val) {
        if (p + 4 > end) return false;
        val = 0;
        for (int i = 0; i < 4; i++) {
            char c = p[i];
            uint32_t d = 0;
            if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
            else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
            else return false;
            val = (val << 4) | d;
        }
        p += 4;
        return true;
    }

    bool parse_string(std::string &out) {
        skip_ws();
        if (p >= end || *p != '"') return false;
        p++;
        out.clear();
        while (p < end) {
            char c = *p++;
            if (c == '"') return true;
            if (c == '\\') {
                if (p >= end) return false;
                char e = *p++;
                switch (e) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parse_hex4(cp)) return false;
                        if (cp >= 0xD800u && cp <= 0xDBFFu && p + 2 <= end && p[0] == '\\' && p[1] == 'u') {
                            p += 2;
                            uint32_t lo = 0;
                            if (parse_hex4(lo) && lo >= 0xDC00u && lo <= 0xDFFFu) {
                                cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_value(JsonVal &out) {
        if (++depth > 64) return false;
        skip_ws();
        if (p >= end) { depth--; return false; }
        char c = *p;
        bool ok = false;
        if (c == '"') {
            out.type = JsonVal::J_STR;
            ok = parse_string(out.str);
        } else if (c == '{') {
            out.type = JsonVal::J_OBJ;
            p++;
            skip_ws();
            if (p < end && *p == '}') { p++; ok = true; }
            else {
                ok = true;
                while (p < end) {
                    std::string k;
                    if (!parse_string(k)) { ok = false; break; }
                    skip_ws();
                    if (p >= end || *p != ':') { ok = false; break; }
                    p++;
                    JsonVal v;
                    if (!parse_value(v)) { ok = false; break; }
                    out.obj.emplace_back(std::move(k), std::move(v));
                    skip_ws();
                    if (p < end && *p == ',') { p++; continue; }
                    if (p < end && *p == '}') { p++; break; }
                    ok = false;
                    break;
                }
            }
        } else if (c == '[') {
            out.type = JsonVal::J_ARR;
            p++;
            skip_ws();
            if (p < end && *p == ']') { p++; ok = true; }
            else {
                ok = true;
                while (p < end) {
                    JsonVal v;
                    if (!parse_value(v)) { ok = false; break; }
                    out.arr.push_back(std::move(v));
                    skip_ws();
                    if (p < end && *p == ',') { p++; continue; }
                    if (p < end && *p == ']') { p++; break; }
                    ok = false;
                    break;
                }
            }
        } else if (c == 't' && p + 4 <= end && memcmp(p, "true", 4) == 0) {
            out.type = JsonVal::J_BOOL; out.b = true; p += 4; ok = true;
        } else if (c == 'f' && p + 5 <= end && memcmp(p, "false", 5) == 0) {
            out.type = JsonVal::J_BOOL; out.b = false; p += 5; ok = true;
        } else if (c == 'n' && p + 4 <= end && memcmp(p, "null", 4) == 0) {
            out.type = JsonVal::J_NULL; p += 4; ok = true;
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            out.type = JsonVal::J_NUM;
            bool neg = false;
            if (*p == '-') { neg = true; p++; }
            int64_t v = 0;
            bool any = false;
            while (p < end && *p >= '0' && *p <= '9') {
                v = v * 10 + (*p - '0');
                p++;
                any = true;
            }
            if (p < end && *p == '.') {
                p++;
                while (p < end && *p >= '0' && *p <= '9') p++;
            }
            if (p < end && (*p == 'e' || *p == 'E')) {
                p++;
                if (p < end && (*p == '+' || *p == '-')) p++;
                while (p < end && *p >= '0' && *p <= '9') p++;
            }
            out.num = neg ? -v : v;
            ok = any;
        }
        depth--;
        return ok;
    }
};

/* ---------- Semver parsing (vMAJOR.MINOR.PATCH) ---------- */

struct SemVer {
    int major = 0;
    int minor = 0;
    int patch = 0;
    bool valid = false;
};

static SemVer parse_semver(const std::string &s) {
    SemVer v;
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
    if (i < s.size() && (s[i] == 'v' || s[i] == 'V')) i++;
    auto read_num = [&](int &out) -> bool {
        if (i >= s.size() || !std::isdigit((unsigned char)s[i])) return false;
        int n = 0;
        while (i < s.size() && std::isdigit((unsigned char)s[i])) {
            if (n < 1000000) n = n * 10 + (s[i] - '0');
            i++;
        }
        out = n;
        return true;
    };
    if (!read_num(v.major)) return v;
    if (i < s.size() && s[i] == '.') {
        i++;
        if (!read_num(v.minor)) return v;
    }
    if (i < s.size() && s[i] == '.') {
        i++;
        if (!read_num(v.patch)) return v;
    }
    v.valid = true;
    return v;
}

static int compare_semver(const SemVer &a, const SemVer &b) {
    if (a.major != b.major) return (a.major < b.major) ? -1 : 1;
    if (a.minor != b.minor) return (a.minor < b.minor) ? -1 : 1;
    if (a.patch != b.patch) return (a.patch < b.patch) ? -1 : 1;
    return 0;
}

/* ---------- Helper utilities ---------- */

static std::string resolve_self_exe(const char *argv0) {
#ifdef _WIN32
    char buf[4096];
    DWORD n = GetModuleFileNameA(NULL, buf, sizeof(buf));
    if (n > 0 && n < sizeof(buf)) return std::string(buf, n);
#else
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        return std::string(buf, (size_t)n);
    }
#endif
    std::error_code ec;
    fs::path p = fs::weakly_canonical(fs::path(argv0 ? argv0 : "ManagerC"), ec);
    return ec ? std::string(argv0 ? argv0 : "ManagerC") : p.string();
}

static std::string update_work_dir() {
    fs::path d = fs::path(viewer_config_dir()) / "update";
    std::error_code ec;
    fs::create_directories(d, ec);
    return d.string();
}

static std::string trim_str(const std::string &s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
    return s.substr(a, b - a);
}

static std::string last_nonempty_line(const std::string &s) {
    std::string last;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t nl = s.find('\n', pos);
        if (nl == std::string::npos) nl = s.size();
        std::string line = trim_str(s.substr(pos, nl - pos));
        if (!line.empty()) last = line;
        pos = nl + 1;
    }
    return last;
}

static int64_t parse_content_length_hdr(const std::string &hdr_path) {
    std::ifstream in(hdr_path, std::ios::binary);
    if (!in.is_open()) return 0;
    int64_t len = 0;
    std::string line;
    while (std::getline(in, line)) {
        std::string t = trim_str(line);
        if (t.size() > 15) {
            bool match = true;
            const char *prefix = "content-length:";
            for (int i = 0; i < 15; i++) {
                if (std::tolower((unsigned char)t[(size_t)i]) != prefix[i]) {
                    match = false;
                    break;
                }
            }
            if (match) {
                std::string val = trim_str(t.substr(15));
                int64_t n = std::atoll(val.c_str());
                if (n > 0) len = n;
            }
        }
    }
    return len;
}

static bool extract_expected_sha256(const std::string &sums_path, const char *asset_name, std::string &out_hex) {
    std::ifstream in(sums_path, std::ios::binary);
    if (!in.is_open()) return false;
    std::string line;
    while (std::getline(in, line)) {
        std::string t = trim_str(line);
        if (t.size() < 66) continue;
        bool hex_ok = true;
        for (int i = 0; i < 64; i++) {
            if (!std::isxdigit((unsigned char)t[(size_t)i])) { hex_ok = false; break; }
        }
        if (!hex_ok) continue;
        size_t p = 64;
        while (p < t.size() && (t[p] == ' ' || t[p] == '\t' || t[p] == '*')) p++;
        std::string fname = t.substr(p);
        /* Match exact filename or basename */
        size_t sl = fname.find_last_of("/\\");
        if (sl != std::string::npos) fname = fname.substr(sl + 1);
        if (fname == asset_name) {
            out_hex = t.substr(0, 64);
            for (char &ch : out_hex) ch = (char)std::tolower((unsigned char)ch);
            return true;
        }
    }
    return false;
}

static bool copy_file_bytes(const std::string &src, const std::string &dst) {
    FILE *in = fopen(src.c_str(), "rb");
    if (!in) return false;
    FILE *out = fopen(dst.c_str(), "wb");
    if (!out) { fclose(in); return false; }
    uint8_t buf[65536];
    bool ok = true;
    for (;;) {
        size_t n = fread(buf, 1, sizeof(buf), in);
        if (n > 0) {
            if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
        }
        if (n < sizeof(buf)) {
            if (ferror(in)) ok = false;
            break;
        }
    }
    if (fflush(out) != 0) ok = false;
    if (fclose(out) != 0) ok = false;
    fclose(in);
    return ok;
}

/* ---------- Updater state machine ---------- */

enum UpdState {
    UPD_IDLE = 0,
    UPD_CHECKING,
    UPD_OFFERED,
    UPD_DOWNLOADING,
    UPD_UPTODATE,
    UPD_DONE,
    UPD_FAILED
};

struct Updater {
    WorkPool   *pool = nullptr;
    std::string self_exe;
    std::string work_dir;
    bool        allow_auto = false;
    bool        auto_started = false;

    UpdState    st = UPD_IDLE;
    bool        manual = false;
    bool        open_modal_req = false;
    bool        has_offer = false;

    std::string tag;
    std::string asset_url;
    std::string sha_url;
    int64_t     asset_size = 0;
    std::string notes;
    std::string msg;
    std::string relaunch_exe;

    int64_t     got_bytes = 0;
    int64_t     total_bytes = 0;
    double      last_stat_t = 0.0;
};

static Updater g_upd;

const char *viewer_app_version() {
    if (const char *ov = std::getenv("MANAGERC_FAKE_VERSION")) {
        if (ov[0]) return ov;
    }
    return MC_VERSION;
}

static std::string update_api_url() {
    if (const char *ov = std::getenv("MANAGERC_UPDATE_URL")) {
        if (ov[0]) return std::string(ov);
    }
    return std::string(kDefaultReleasesApi);
}

/* ---------- Async WorkPool jobs ---------- */

struct CheckJob {
    std::string api_url;
    std::string out_json;
    bool        manual = false;
    /* results */
    bool        launched = false;
    int         exit_code = -1;
    std::string err_log;
    std::string json_body;
};

static void check_job_run(void *vp, const McCancel *cancel) {
    CheckJob *j = (CheckJob *)vp;
    std::error_code ec;
    fs::remove(j->out_json, ec);

    const char *argv[] = {
        "curl", "-fsSL",
        "--connect-timeout", "10",
        "--max-time", "25",
        "-H", "Accept: application/vnd.github+json",
        "-H", "User-Agent: ManagerC",
        "-o", j->out_json.c_str(),
        j->api_url.c_str(),
        nullptr
    };
    OsProcOpts opts = {};
    opts.timeout_ms = 30000;
    opts.max_bytes = 65536;
    opts.merge_stderr = 1;
    opts.cancel_flag = cancel;

    OsProcResult res = {};
    j->launched = (os_proc_run(argv, &opts, &res) != 0);
    j->exit_code = res.exit_code;
    if (res.out && res.len > 0) j->err_log.assign(res.out, res.len);
    os_proc_free(&res);

    if (j->launched && j->exit_code == 0 && !mc_cancelled(cancel)) {
        std::ifstream in(j->out_json, std::ios::binary);
        if (in.is_open()) {
            std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (body.size() <= 2u * 1024u * 1024u) {
                j->json_body = std::move(body);
            }
        }
    }
}

static void handle_check_result(const CheckJob *j) {
#ifndef UPD_ASSET
    (void)j;
    return;
#else
    if (!j->launched) {
        if (j->manual) {
            g_upd.st = UPD_FAILED;
            g_upd.open_modal_req = true;
            g_upd.msg = "Could not launch curl (is curl installed and in PATH?)";
        } else {
            g_upd.st = UPD_IDLE;
        }
        return;
    }
    if (j->exit_code != 0) {
        if (j->manual) {
            std::string detail = last_nonempty_line(j->err_log);
            g_upd.msg = detail.empty()
                ? ("Could not reach GitHub Releases (curl exit " + std::to_string(j->exit_code) + ")")
                : detail;
            g_upd.st = UPD_FAILED;
            g_upd.open_modal_req = true;
        } else {
            g_upd.st = UPD_IDLE;
        }
        return;
    }
    if (j->json_body.empty()) {
        if (j->manual) {
            g_upd.msg = "No release data received";
            g_upd.st = UPD_FAILED;
            g_upd.open_modal_req = true;
        } else {
            g_upd.st = UPD_IDLE;
        }
        return;
    }

    JsonParser jp;
    jp.p = j->json_body.data();
    jp.end = j->json_body.data() + j->json_body.size();
    JsonVal root;
    if (!jp.parse_value(root)) {
        if (j->manual) {
            g_upd.msg = "Invalid JSON received from GitHub Releases";
            g_upd.st = UPD_FAILED;
            g_upd.open_modal_req = true;
        } else {
            g_upd.st = UPD_IDLE;
        }
        return;
    }

    std::vector<const JsonVal *> rels;
    if (root.type == JsonVal::J_ARR) {
        for (const auto &it : root.arr) {
            if (it.type != JsonVal::J_OBJ) continue;
            if (it.bool_or("draft", false) || it.bool_or("prerelease", false)) continue;
            rels.push_back(&it);
        }
    } else if (root.type == JsonVal::J_OBJ) {
        if (!root.bool_or("draft", false) && !root.bool_or("prerelease", false)) {
            rels.push_back(&root);
        }
    }

    const JsonVal *best = nullptr;
    SemVer best_sv;
    for (const JsonVal *it : rels) {
        SemVer sv = parse_semver(it->str_or("tag_name"));
        if (!sv.valid) continue;
        if (!best || compare_semver(sv, best_sv) > 0) {
            best = it;
            best_sv = sv;
        }
    }
    if (!best) {
        if (j->manual) {
            g_upd.msg = "No published releases found";
            g_upd.st = UPD_FAILED;
            g_upd.open_modal_req = true;
        } else {
            g_upd.st = UPD_IDLE;
        }
        return;
    }

    SemVer cur_sv = parse_semver(viewer_app_version());
    bool is_newer = cur_sv.valid ? (compare_semver(best_sv, cur_sv) > 0) : j->manual;

    g_upd.tag = best->str_or("tag_name");
    g_upd.notes.clear();
    for (const JsonVal *it : rels) {
        std::string t = it->str_or("tag_name");
        std::string d = trim_str(it->str_or("body"));
        if (d.empty()) continue;
        SemVer sv = parse_semver(t);
        if (is_newer && cur_sv.valid) {
            if (!sv.valid || compare_semver(sv, cur_sv) <= 0) continue;
        } else {
            if (it != best) continue;
        }
        if (!g_upd.notes.empty()) g_upd.notes += "\n\n";
        g_upd.notes += t + "\n" + d;
        if (g_upd.notes.size() > 16000) {
            g_upd.notes.resize(16000);
            g_upd.notes += "\n...";
            break;
        }
    }

    if (!is_newer) {
        g_upd.has_offer = false;
        g_upd.st = j->manual ? UPD_UPTODATE : UPD_IDLE;
        g_upd.open_modal_req = j->manual;
        return;
    }

    std::string url, sha_url;
    int64_t asset_size = 0;
    const JsonVal *assets = best->get("assets");
    if (assets && assets->type == JsonVal::J_ARR) {
        for (const auto &a : assets->arr) {
            if (a.type != JsonVal::J_OBJ) continue;
            std::string name = a.str_or("name");
            if (name == UPD_ASSET) {
                url = a.str_or("browser_download_url");
                asset_size = a.num_or("size", 0);
            } else if (name == "SHA256SUMS.txt") {
                sha_url = a.str_or("browser_download_url");
            }
        }
    }
    if (url.empty()) {
        if (j->manual) {
            g_upd.msg = std::string("Release ") + g_upd.tag + " does not include " UPD_ASSET;
            g_upd.st = UPD_FAILED;
            g_upd.open_modal_req = true;
        } else {
            g_upd.st = UPD_IDLE;
        }
        return;
    }

    g_upd.asset_url = url;
    g_upd.sha_url = sha_url;
    g_upd.asset_size = asset_size;
    g_upd.has_offer = true;
    g_upd.st = UPD_OFFERED;
    g_upd.open_modal_req = true;
#endif
}

static void check_job_done(void *vp, int cancelled) {
    CheckJob *j = (CheckJob *)vp;
    if (!cancelled && g_upd.st == UPD_CHECKING) {
        handle_check_result(j);
    }
    delete j;
}

struct DownloadJob {
    std::string asset_url;
    std::string sha_url;
    std::string out_bin;
    std::string hdr_path;
    std::string sha_path;
    std::string self_exe;
    /* results */
    bool        ok = false;
    std::string err;
};

static void download_job_run(void *vp, const McCancel *cancel) {
#ifndef UPD_ASSET
    DownloadJob *j = (DownloadJob *)vp;
    j->err = "Auto-update is not supported on this platform";
    return;
#else
    DownloadJob *j = (DownloadJob *)vp;
    std::error_code ec;
    fs::remove(j->out_bin, ec);
    fs::remove(j->hdr_path, ec);
    fs::remove(j->sha_path, ec);

    /* 1. Fetch SHA256SUMS.txt if published with the release */
    bool have_sums = false;
    if (!j->sha_url.empty()) {
        const char *sargv[] = {
            "curl", "-fsSL",
            "--connect-timeout", "10",
            "--max-time", "30",
            "-H", "User-Agent: ManagerC",
            "-o", j->sha_path.c_str(),
            j->sha_url.c_str(),
            nullptr
        };
        OsProcOpts sopts = {};
        sopts.timeout_ms = 35000;
        sopts.max_bytes = 32768;
        sopts.merge_stderr = 1;
        sopts.cancel_flag = cancel;
        OsProcResult sres = {};
        int launched = os_proc_run(sargv, &sopts, &sres);
        have_sums = (launched && sres.exit_code == 0 && fs::exists(j->sha_path, ec));
        os_proc_free(&sres);
        if (mc_cancelled(cancel)) return;
    }

    /* 2. Download the raw executable with response headers for Content-Length */
    const char *argv[] = {
        "curl", "-fsSL",
        "--connect-timeout", "15",
        "-H", "User-Agent: ManagerC",
        "-D", j->hdr_path.c_str(),
        "-o", j->out_bin.c_str(),
        j->asset_url.c_str(),
        nullptr
    };
    OsProcOpts opts = {};
    opts.timeout_ms = 600000;
    opts.max_bytes = 65536;
    opts.merge_stderr = 1;
    opts.cancel_flag = cancel;

    OsProcResult res = {};
    int launched = os_proc_run(argv, &opts, &res);
    std::string err_log = (res.out && res.len > 0) ? std::string(res.out, res.len) : std::string();
    int code = res.exit_code;
    os_proc_free(&res);

    if (mc_cancelled(cancel)) {
        fs::remove(j->out_bin, ec);
        return;
    }
    if (!launched) {
        j->err = "Could not launch curl to download update";
        return;
    }
    if (code != 0) {
        std::string detail = last_nonempty_line(err_log);
        j->err = detail.empty() ? ("Download failed (curl exit " + std::to_string(code) + ")") : detail;
        fs::remove(j->out_bin, ec);
        return;
    }

    /* 3. Verify executable magic bytes (MZ on Windows, ELF on Linux) */
    uint8_t magic[4] = {};
    size_t got_magic = 0;
    if (FILE *fp = fopen(j->out_bin.c_str(), "rb")) {
        got_magic = fread(magic, 1, sizeof(magic), fp);
        fclose(fp);
    }
#if defined(_WIN32)
    bool ok_magic = (got_magic >= 2 && magic[0] == 'M' && magic[1] == 'Z');
#else
    bool ok_magic = (got_magic >= 4 && magic[0] == 0x7fu && magic[1] == 'E' &&
                     magic[2] == 'L' && magic[3] == 'F');
#endif
    if (!ok_magic) {
        j->err = "Downloaded file is not a valid executable";
        fs::remove(j->out_bin, ec);
        return;
    }

    /* 4. Verify SHA-256 against SHA256SUMS.txt if present */
    if (have_sums) {
        std::string expected;
        if (extract_expected_sha256(j->sha_path, UPD_ASSET, expected)) {
            char actual[65] = {};
            if (!sha256_file_hex(j->out_bin, actual)) {
                j->err = "Could not compute SHA-256 of downloaded executable";
                fs::remove(j->out_bin, ec);
                return;
            }
            if (expected != actual) {
                j->err = "SHA-256 checksum mismatch (refusing to install)";
                fs::remove(j->out_bin, ec);
                return;
            }
        }
    }

    /* 5. Atomic-style in-place swap: rename running exe -> .old, copy new -> exe */
    std::string exe = j->self_exe;
    std::string old = exe + ".old";
    fs::remove(old, ec);

    bool renamed = false;
#ifdef _WIN32
    renamed = (MoveFileExA(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING) != 0);
#else
    ec.clear();
    fs::rename(exe, old, ec);
    renamed = !ec;
#endif
    if (!renamed) {
        j->err = "Cannot rename running executable aside (check folder write permissions)";
        fs::remove(j->out_bin, ec);
        return;
    }

    if (!copy_file_bytes(j->out_bin, exe)) {
        /* Roll back */
#ifdef _WIN32
        MoveFileExA(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);
#else
        ec.clear();
        fs::rename(old, exe, ec);
#endif
        j->err = "Cannot write updated executable";
        fs::remove(j->out_bin, ec);
        return;
    }

#ifndef _WIN32
    chmod(exe.c_str(), 0755);
#endif
    fs::remove(j->out_bin, ec);
    fs::remove(j->hdr_path, ec);
    fs::remove(j->sha_path, ec);
    j->ok = true;
#endif
}

static void download_job_done(void *vp, int cancelled) {
    DownloadJob *j = (DownloadJob *)vp;
    if (!cancelled && g_upd.st == UPD_DOWNLOADING) {
        if (j->ok) {
            g_upd.relaunch_exe = j->self_exe;
            g_upd.st = UPD_DONE;
            g_upd.has_offer = false;
        } else {
            g_upd.msg = j->err.empty() ? "Update failed" : j->err;
            g_upd.st = UPD_FAILED;
            g_upd.open_modal_req = true;
        }
    }
    delete j;
}

static void start_download() {
#ifndef UPD_ASSET
    g_upd.st = UPD_FAILED;
    g_upd.open_modal_req = true;
    g_upd.msg = "Auto-update is not supported on this platform";
    return;
#else
    if (!g_upd.pool || g_upd.asset_url.empty()) return;
    g_upd.work_dir = update_work_dir();
    g_upd.got_bytes = 0;
    g_upd.total_bytes = g_upd.asset_size;
    g_upd.last_stat_t = 0.0;
    g_upd.st = UPD_DOWNLOADING;

    DownloadJob *j = new DownloadJob();
    j->asset_url = g_upd.asset_url;
    j->sha_url   = g_upd.sha_url;
    j->out_bin   = (fs::path(g_upd.work_dir) / UPD_NEW).string();
    j->hdr_path  = (fs::path(g_upd.work_dir) / "download.hdr").string();
    j->sha_path  = (fs::path(g_upd.work_dir) / "SHA256SUMS.txt").string();
    j->self_exe  = g_upd.self_exe;

    work_pool_submit(g_upd.pool, WORK_LANE_UPDATE, /*cancel_prev=*/1,
                     download_job_run, download_job_done, j);
#endif
}

/* ---------- Public API ---------- */

void viewer_updater_init(WorkPool *pool, const char *argv0, bool allow_auto_check) {
    g_upd = Updater();
    g_upd.pool = pool;
    g_upd.self_exe = resolve_self_exe(argv0);
    g_upd.allow_auto = allow_auto_check;
    if (const char *no = std::getenv("MC_NO_UPDATE_CHECK")) {
        if (no[0] && no[0] != '0') g_upd.allow_auto = false;
    }

    /* Clean up leftover <exe>.old from a previous successful self-update. */
    if (!g_upd.self_exe.empty()) {
        std::error_code ec;
        fs::remove(g_upd.self_exe + ".old", ec);
    }
}

void viewer_updater_check(bool manual) {
#ifndef UPD_ASSET
    if (manual) {
        g_upd.st = UPD_FAILED;
        g_upd.open_modal_req = true;
        g_upd.msg = "Auto-update is not supported on this platform";
    }
    return;
#else
    if (!g_upd.pool) return;
    if (manual && g_upd.has_offer && g_upd.st == UPD_IDLE && !g_upd.asset_url.empty()) {
        g_upd.st = UPD_OFFERED;
        g_upd.open_modal_req = true;
        return;
    }
    if (g_upd.st == UPD_CHECKING || g_upd.st == UPD_DOWNLOADING) {
        if (manual) {
            g_upd.manual = true;
            g_upd.open_modal_req = true;
        }
        return;
    }
    g_upd.work_dir = update_work_dir();
    g_upd.st = UPD_CHECKING;
    g_upd.manual = manual;
    g_upd.open_modal_req = manual;
    g_upd.msg.clear();

    CheckJob *j = new CheckJob();
    j->api_url  = update_api_url();
    j->out_json = (fs::path(g_upd.work_dir) / "releases.json").string();
    j->manual   = manual;

    work_pool_submit(g_upd.pool, WORK_LANE_UPDATE, /*cancel_prev=*/1,
                     check_job_run, check_job_done, j);
#endif
}

bool viewer_updater_is_active() {
    return g_upd.st == UPD_CHECKING || g_upd.st == UPD_DOWNLOADING ||
           g_upd.st == UPD_DONE || g_upd.open_modal_req;
}

bool viewer_updater_has_offer() {
    return g_upd.has_offer;
}

const char *viewer_updater_offer_tag() {
    return g_upd.tag.c_str();
}

void viewer_updater_tick(ViewerState &st) {
#ifndef UPD_ASSET
    (void)st;
    return;
#else
    if (!g_upd.auto_started && g_upd.allow_auto && g_upd.pool) {
        g_upd.auto_started = true;
        viewer_updater_check(false);
    }
    if (g_upd.st == UPD_DOWNLOADING) {
        double now = ImGui::GetTime();
        if (now - g_upd.last_stat_t >= 0.08) {
            g_upd.last_stat_t = now;
            std::error_code ec;
            fs::path newp = fs::path(g_upd.work_dir) / UPD_NEW;
            uintmax_t sz = fs::file_size(newp, ec);
            g_upd.got_bytes = ec ? 0 : (int64_t)sz;
            if (g_upd.total_bytes <= 0) {
                g_upd.total_bytes = parse_content_length_hdr(
                    (fs::path(g_upd.work_dir) / "download.hdr").string());
            }
        }
    } else if (g_upd.st == UPD_DONE) {
        st.quit_requested = true;
    }
#endif
}

void viewer_updater_draw_modal(ViewerState &st) {
    const char *popup_id = "Update###managerc_update";
    bool other = ImGui::IsPopupOpen((ImGuiID)0, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (g_upd.open_modal_req && !other) {
        g_upd.open_modal_req = false;
        ImGui::OpenPopup(popup_id);
    }

    float us = viewer_ui_scale(st);
    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.45f));

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 5.0f * us);
    bool modal_open = ImGui::BeginPopupModal(popup_id, nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::PopStyleVar();
    if (!modal_open) {
        return;
    }

    float notes_w = std::min(480.0f * us, std::max(260.0f, vp->Size.x - 48.0f * us));
    float notes_h = std::min(220.0f * us, std::max(100.0f, vp->Size.y * 0.35f));

    if (g_upd.st == UPD_CHECKING) {
        ImGui::TextUnformatted("Checking for updates...");
        ImGui::Spacing();
        if (ImGui::Button("Cancel", ImVec2(100.0f * us, 0.0f)) || ImGui::Shortcut(ImGuiKey_Escape)) {
            if (g_upd.pool) work_pool_cancel_lane(g_upd.pool, WORK_LANE_UPDATE);
            g_upd.st = UPD_IDLE;
            ImGui::CloseCurrentPopup();
        }
    } else if (g_upd.st == UPD_UPTODATE) {
        ImGui::TextUnformatted("ManagerC is up to date.");
        ImGui::TextDisabled("Installed: %s", viewer_app_version());
        if (!g_upd.tag.empty()) {
            ImGui::TextDisabled("Latest: %s", g_upd.tag.c_str());
        }
        if (!g_upd.notes.empty()) {
            ImGui::Spacing();
            ImGui::TextDisabled("Release notes");
            if (ImGui::BeginChild("##upd_notes", ImVec2(notes_w, notes_h), true)) {
                ImGui::TextWrapped("%s", g_upd.notes.c_str());
            }
            ImGui::EndChild();
        }
        ImGui::Spacing();
        if (ImGui::Button("Close", ImVec2(100.0f * us, 0.0f)) || ImGui::Shortcut(ImGuiKey_Escape)) {
            g_upd.st = UPD_IDLE;
            ImGui::CloseCurrentPopup();
        }
    } else if (g_upd.st == UPD_OFFERED) {
        ImGui::Text("ManagerC %s is available.", g_upd.tag.c_str());
        ImGui::TextDisabled("Installed: %s", viewer_app_version());
        if (!g_upd.notes.empty()) {
            ImGui::Spacing();
            ImGui::TextDisabled("Patch notes");
            if (ImGui::BeginChild("##upd_notes", ImVec2(notes_w, notes_h), true)) {
                ImGui::TextWrapped("%s", g_upd.notes.c_str());
            }
            ImGui::EndChild();
        }
        ImGui::Spacing();
        if (ImGui::Button("Download and restart", ImVec2(190.0f * us, 0.0f))) {
            start_download();
        }
        ImGui::SameLine();
        if (ImGui::Button("Not now", ImVec2(100.0f * us, 0.0f)) || ImGui::Shortcut(ImGuiKey_Escape)) {
            g_upd.st = UPD_IDLE;
            ImGui::CloseCurrentPopup();
        }
    } else if (g_upd.st == UPD_DOWNLOADING) {
        ImGui::Text("Downloading %s...", g_upd.tag.c_str());
        float frac = (g_upd.total_bytes > 0)
                   ? std::min(1.0f, (float)((double)g_upd.got_bytes / (double)g_upd.total_bytes))
                   : -1.0f * (float)ImGui::GetTime();
        char label[64];
        if (g_upd.total_bytes > 0) {
            snprintf(label, sizeof(label), "%.1f / %.1f MB",
                     (double)g_upd.got_bytes / 1048576.0,
                     (double)g_upd.total_bytes / 1048576.0);
        } else {
            snprintf(label, sizeof(label), "%.1f MB", (double)g_upd.got_bytes / 1048576.0);
        }
        ImGui::ProgressBar(frac, ImVec2(std::min(300.0f * us, notes_w), 0.0f), label);
        ImGui::TextDisabled("ManagerC will verify SHA-256 and restart when finished.");
        ImGui::Spacing();
        if (ImGui::Button("Cancel", ImVec2(100.0f * us, 0.0f)) || ImGui::Shortcut(ImGuiKey_Escape)) {
            if (g_upd.pool) work_pool_cancel_lane(g_upd.pool, WORK_LANE_UPDATE);
            g_upd.st = UPD_IDLE;
            ImGui::CloseCurrentPopup();
        }
    } else if (g_upd.st == UPD_FAILED) {
        ImGui::TextUnformatted("Update failed.");
        ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + notes_w);
        ImGui::TextUnformatted(g_upd.msg.c_str());
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        if (ImGui::Button("Close", ImVec2(100.0f * us, 0.0f)) || ImGui::Shortcut(ImGuiKey_Escape)) {
            g_upd.st = UPD_IDLE;
            ImGui::CloseCurrentPopup();
        }
    } else {
        ImGui::CloseCurrentPopup();
    }

    ImGui::EndPopup();
}

void viewer_updater_relaunch_if_ready() {
    if (g_upd.relaunch_exe.empty()) return;
    std::string exe = g_upd.relaunch_exe;
    g_upd.relaunch_exe.clear();

    std::string cwd;
    std::error_code ec;
    fs::path parent = fs::path(exe).parent_path();
    if (!parent.empty() && fs::is_directory(parent, ec)) cwd = parent.string();

#ifdef _WIN32
    std::string cmd = "cmd.exe /c ping -n 2 127.0.0.1 >nul & start \"\" \"" + exe + "\"";
    os_proc_launch_detached(nullptr, cmd.c_str(), cwd.empty() ? nullptr : cwd.c_str());
#else
    const char *argv[] = {
        "/bin/sh", "-c", "sleep 1; exec \"$1\"", "_", exe.c_str(), nullptr
    };
    os_proc_launch_detached(argv, nullptr, cwd.empty() ? nullptr : cwd.c_str());
#endif
}
