#include "viewer_state.h"
#include "work_pool.h"
#include "os_proc.h"
#include "mc_prof.h"
#include "mc_diag.h"
#include "sdf_renderer.h"
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_opengl3.h"
#ifdef MC_COZ
#include <coz.h>
#endif
#include <ctime>
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_opengl.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace fs = std::filesystem;

static bool save_screenshot_png(int w, int h, const std::string &out_path) {
    if (w <= 0 || h <= 0) return false;
    std::vector<unsigned char> pixels((size_t)w * (size_t)h * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    /* Flip vertically (OpenGL origin is bottom-left) */
    std::vector<unsigned char> flipped((size_t)w * (size_t)h * 4);
    size_t row_bytes = (size_t)w * 4;
    for (int y = 0; y < h; y++) {
        memcpy(flipped.data() + (size_t)y * row_bytes,
               pixels.data() + (size_t)(h - 1 - y) * row_bytes,
               row_bytes);
    }
    return stbi_write_png(out_path.c_str(), w, h, 4, flipped.data(), (int)row_bytes) != 0;
}

struct ScriptPlayer {
    std::vector<std::string> lines;
    size_t pc = 0;
    int wait_frames = 0;
    bool wait_git = false;
    std::string rec_dir;
    int rec_remaining = 0;
    int rec_idx = 0;
    float rec_dt = 0.0f;
    bool active = false;

    bool load(const char *path) {
        McMappedFile mf;
        if (!mc_mmap_open(path, &mf)) return false;
        const char *cur = mf.data;
        const char *end = mf.data + mf.size;
        const char *lp = nullptr;
        uint32_t llen = 0;
        while (mc_next_line(&cur, end, &lp, &llen)) {
            const char *p = lp;
            const char *lend = lp + llen;
            while (p < lend && (*p == ' ' || *p == '\t')) p++;
            if (p >= lend || *p == '#') continue;
            lines.emplace_back(p, (size_t)(lend - p));
        }
        mc_mmap_close(&mf);
        active = true;
        return true;
    }
};


static bool skip_scan_dir(const fs::path &root_dir, const std::string &name) {
    if (name == ".git" || name == ".managerc_tucache" || name == "build" || name == "bin" ||
        name == ".gradle" || name == "gradle" || name == "target" || name == ".idea" ||
        name == "third_party" || name == "node_modules" ||
        name == "Library" || name == "Temp" || name == "Obj" ||
        name == "Logs" || name == "UserSettings" || name == "steamworks-sdk") return true;
    std::error_code ec;
    if (name == "samples" && fs::is_directory(root_dir / "src", ec)) return true;
    /* In Unity projects (has Assets/), skip vendored Asset Store / plugin folders by default */
    if (fs::is_directory(root_dir / "Assets", ec)) {
        if (name == "_Packages" || name == "Plugins" || name == "unity-ui-extensions" ||
            name == "IngameDebugConsole" || name == "ShaderControl" || name == "Packages")
            return true;
    }
    return false;
}

static bool is_index_fresh(const fs::path &dir, const fs::path &marshal_path) {
    std::error_code ec;
    if (!fs::exists(marshal_path, ec) || fs::file_size(marshal_path, ec) < 2048) return false;
    auto idx_time = fs::last_write_time(marshal_path, ec);
    if (ec) return false;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it->is_directory(ec)) {
            if (skip_scan_dir(dir, it->path().filename().string())) it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec)) {
            std::string ext = it->path().extension().string();
            if (ext == ".c" || ext == ".cpp" || ext == ".cc" || ext == ".cxx" ||
                ext == ".h" || ext == ".hpp" ||
                ext == ".asm" || ext == ".inc" || ext == ".s" || ext == ".S" ||
                ext == ".uasm" || ext == ".py" || ext == ".cs" || ext == ".java") {
                auto ft = it->last_write_time(ec);
                if (!ec && ft > idx_time) return false;
            }
        }
    }
    return true;
}

static bool build_introspect_argv(const char *argv0, const std::string &dir_str,
                                  const std::string &out_marshal, const std::string &files_list_path,
                                  std::vector<std::string> &out_argv, int &out_total_tus) {
    out_argv.clear();
    std::error_code ec;
    fs::path dir = fs::weakly_canonical(fs::path(dir_str), ec);
    if (ec) { ec.clear(); dir = fs::path(dir_str); }
    fs::path exe_dir;
#ifdef _WIN32
    char mod_buf[4096];
    DWORD mod_n = GetModuleFileNameA(NULL, mod_buf, sizeof(mod_buf));
    if (mod_n > 0 && mod_n < sizeof(mod_buf)) {
        exe_dir = fs::path(mod_buf).parent_path();
    } else {
        exe_dir = fs::weakly_canonical(fs::path(argv0), ec).parent_path();
        ec.clear();
    }
    fs::path introspect_bin = exe_dir / "introspect.exe";
    if (!fs::exists(introspect_bin, ec)) introspect_bin = "introspect.exe";
#else
    exe_dir = fs::weakly_canonical(fs::path(argv0), ec).parent_path();
    ec.clear();
    fs::path introspect_bin = exe_dir / "introspect";
    if (!fs::exists(introspect_bin, ec)) introspect_bin = "introspect";
#endif
    ec.clear();

    out_total_tus = 0;
    fs::path cc_json = dir / "compile_commands.json";
    if (!fs::exists(cc_json, ec)) cc_json = dir / "build" / "compile_commands.json";

    if (fs::exists(cc_json, ec)) {
        out_argv = { introspect_bin.string(), cc_json.generic_string(), out_marshal, "--src-root", dir.generic_string() };
        return true;
    }

    std::vector<std::string> src_files, h_files;
    ec.clear();
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code eec;
        if (it->is_directory(eec)) {
            if (skip_scan_dir(dir, it->path().filename().string())) it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(eec)) {
            std::string ext = it->path().extension().string();
            if (ext == ".c" || ext == ".cpp" || ext == ".cc" || ext == ".cxx" ||
                ext == ".asm" || ext == ".inc" || ext == ".s" || ext == ".S" ||
                ext == ".uasm" || ext == ".py" || ext == ".cs" || ext == ".java") {
                src_files.push_back(it->path().generic_string());
            } else if (ext == ".h" || ext == ".hpp") {
                h_files.push_back(it->path().generic_string());
            }
        }
    }
    if (src_files.empty()) src_files = std::move(h_files);
    if (src_files.empty()) {
        fprintf(stderr, "viewer: no supported source files found in '%s'\n", dir.string().c_str());
        return false;
    }
    out_total_tus = (int)src_files.size();

    /* Write file list to temporary manifest so we never pass a 110 KB shell cmdline. */
    FILE *lf = fopen(files_list_path.c_str(), "wb");
    if (!lf) return false;
    for (const auto &f : src_files) {
        fwrite(f.data(), 1, f.size(), lf);
        fputc('\n', lf);
    }
    fclose(lf);

    out_argv.push_back(introspect_bin.string());
    out_argv.push_back("--files-from");
    out_argv.push_back(files_list_path);
    out_argv.push_back("--out");
    out_argv.push_back(out_marshal);
    out_argv.push_back("--src-root");
    out_argv.push_back(dir.generic_string());

    std::vector<std::string> inc_dirs;
    auto add_inc = [&](const fs::path &p) {
        std::error_code iec;
        if (fs::is_directory(p, iec)) inc_dirs.push_back(p.generic_string());
    };
    add_inc(dir);
    ec.clear();
    for (auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code eec;
        if (!it->is_directory(eec)) continue;
        std::string name = it->path().filename().string();
        if (name == ".git" || name == "build" || name == "bin" || name == "node_modules") continue;
        add_inc(it->path());
        if (name == "third_party" || name == "src") {
            std::error_code sec;
            for (auto sit = fs::directory_iterator(it->path(), fs::directory_options::skip_permission_denied, sec);
                 !sec && sit != fs::directory_iterator(); sit.increment(sec)) {
                std::error_code seec;
                if (sit->is_directory(seec)) {
                    add_inc(sit->path());
                    if (fs::is_directory(sit->path() / "backends", seec)) add_inc(sit->path() / "backends");
                }
            }
        }
    }
    for (const auto &id : inc_dirs) out_argv.push_back("-I" + id);
    std::error_code sdl_ec;
    if (fs::is_directory("/usr/include/SDL2", sdl_ec)) out_argv.push_back("-I/usr/include/SDL2");
    return true;
}

static bool index_directory_sync(const char *argv0, const std::string &dir_str, std::string &out_marshal) {
    std::error_code ec;
    fs::path dir = fs::weakly_canonical(fs::path(dir_str), ec);
    if (ec) dir = fs::path(dir_str);
    out_marshal = (dir / "codebase_index.marshal").string();
    std::string flist = out_marshal + ".files.tmp";
    std::vector<std::string> args;
    int total_tus = 0;
    if (!build_introspect_argv(argv0, dir_str, out_marshal, flist, args, total_tus)) return false;
    std::vector<const char *> cargv;
    cargv.reserve(args.size() + 1);
    for (const auto &a : args) cargv.push_back(a.c_str());
    cargv.push_back(nullptr);
    printf("viewer: indexing %s ...\n", dir.string().c_str());
    int rc = -1;
    OsProcOpts opts = {};
    opts.timeout_ms = 600000;
    os_proc_run_lines(cargv.data(), &opts, nullptr, nullptr, &rc);
    std::error_code rm_ec;
    fs::remove(flist, rm_ec);
    if (rc != 0) {
        fprintf(stderr, "viewer: introspect failed (exit %d)\n", rc);
        return false;
    }
    return true;
}

struct BgIndexer;

struct IndexJob {
    BgIndexer *self;
    std::string argv0_s, dir_str, tmp_p, final_p, flist_p;
    ViewMode vm;
    DiffScope dscope;
    bool buoyancy_heat;
    GitHistoryState gh_copy;
    bool run_introspect;
    /* results */
    bool job_ok = false;
    std::string job_err;
    std::unique_ptr<ViewerState> job_staged;
};

struct RelayoutJob {
    BgIndexer *self;
    CodebaseIndex idx_copy;
    std::string idx_path, proj_dir;
    std::vector<std::vector<std::string>> incs;
    ViewMode vm;
    DiffScope dscope;
    bool bheat;
    GitHistoryState gh_copy;
    std::unique_ptr<ViewerState> job_staged;
};

struct BgIndexer {
    WorkPool *pool = nullptr;
    std::atomic<bool> running{false};
    std::atomic<bool> finished{false};
    std::atomic<bool> ok{false};
    std::atomic<int> done{0};
    std::atomic<int> total{0};
    std::mutex mu;
    std::string target_dir;
    std::string final_marshal;
    std::string stage;
    std::string err;
    bool is_relayout_only = false;
    std::unique_ptr<ViewerState> staged;
};

static void bg_on_introspect_line(const char *line, size_t, void *ctx) {
    BgIndexer *self = (BgIndexer *)ctx;
    int d = 0, t = 0;
    if (sscanf(line, "introspect: progress %d/%d", &d, &t) == 2) {
        self->done.store(d);
        self->total.store(t);
    }
}

static void bg_index_job_run(void *vp, const McCancel *cancel) {
    IndexJob *j = (IndexJob *)vp;
    BgIndexer *self = j->self;
    MC_PROF_SCOPE_ARGS("bg_indexer_total", j->dir_str.c_str());
    std::error_code f_ec;
    bool do_introspect = false;
    {
        MC_PROF_SCOPE("bg_indexer_check_fresh");
        bool has_cached = fs::exists(j->final_p, f_ec) && fs::file_size(j->final_p, f_ec) >= 64;
        do_introspect = j->run_introspect || !has_cached || !is_index_fresh(fs::path(j->dir_str), fs::path(j->final_p));
    }
    if (mc_cancelled(cancel)) return;
    if (do_introspect) {
        std::vector<std::string> args;
        int total_tus = 0;
        bool built = false;
        {
            MC_PROF_SCOPE("bg_indexer_build_cmd");
            built = build_introspect_argv(j->argv0_s.c_str(), j->dir_str, j->tmp_p, j->flist_p, args, total_tus);
        }
        if (!built) {
            j->job_err = "No supported source files found in " + j->dir_str;
            return;
        }
        if (mc_cancelled(cancel)) { fs::remove(j->flist_p, f_ec); return; }
        self->total.store(total_tus);
        { std::lock_guard<std::mutex> lk(self->mu); self->stage = "Indexing"; }

        std::vector<const char *> cargv;
        cargv.reserve(args.size() + 1);
        for (const auto &a : args) cargv.push_back(a.c_str());
        cargv.push_back(nullptr);

        int rc = -1;
        {
            MC_PROF_SCOPE("bg_indexer_run_introspect");
            OsProcOpts opts = {};
            opts.timeout_ms = 600000;
            opts.cancel_flag = cancel;
            os_proc_run_lines(cargv.data(), &opts, bg_on_introspect_line, self, &rc);
        }
        fs::remove(j->flist_p, f_ec);
        if (mc_cancelled(cancel)) { fs::remove(j->tmp_p, f_ec); return; }
        if (rc != 0) {
            fs::remove(j->tmp_p, f_ec);
            j->job_err = "introspect failed (exit " + std::to_string(rc) + ")";
            return;
        }
        std::error_code rn_ec;
        {
            MC_PROF_SCOPE("bg_indexer_rename");
            fs::rename(j->tmp_p, j->final_p, rn_ec);
        }
        if (rn_ec) {
            j->job_err = "Failed to install index: " + rn_ec.message();
            return;
        }
    }
    if (mc_cancelled(cancel)) return;
    { std::lock_guard<std::mutex> lk(self->mu); self->stage = "Building layout..."; }
    auto stg = std::make_unique<ViewerState>();
    char lerr[256] = {};
    bool loaded_ok = false;
    {
        MC_PROF_SCOPE("bg_indexer_load_marshal");
        loaded_ok = core_load_graph(j->final_p.c_str(), &stg->idx, lerr, sizeof(lerr));
    }
    if (!loaded_ok) {
        j->job_err = std::string("Failed to load index: ") + lerr;
        return;
    }
    if (mc_cancelled(cancel)) { core_free(&stg->idx); return; }
    stg->index_path = j->final_p;
    stg->project_dir = j->dir_str;
    stg->view_mode = j->vm;
    stg->diff_scope = j->dscope;
    stg->buoyancy_by_heat = j->buoyancy_heat;
    stg->git_history = j->gh_copy;
    {
        MC_PROF_SCOPE("bg_indexer_layout");
        viewer_build_layout(*stg);
    }
    if (mc_cancelled(cancel)) { core_free(&stg->idx); return; }
    {
        MC_PROF_SCOPE("bg_indexer_git_diff");
        viewer_refresh_git_diff_cancellable(*stg, cancel);
    }
    {
        MC_PROF_SCOPE("bg_indexer_load_pins");
        viewer_load_pins(*stg, viewer_pins_path(*stg));
    }
    j->job_staged = std::move(stg);
    j->job_ok = true;
}

static void bg_index_job_done(void *vp, int cancelled) {
    IndexJob *j = (IndexJob *)vp;
    BgIndexer *self = j->self;
    if (!cancelled) {
        {
            std::lock_guard<std::mutex> lk(self->mu);
            self->err = std::move(j->job_err);
            self->staged = std::move(j->job_staged);
        }
        self->ok.store(j->job_ok);
        self->running.store(false);
        self->finished.store(true);
    } else if (j->job_staged) {
        core_free(&j->job_staged->idx);
    }
    delete j;
}

static bool bg_indexer_start(BgIndexer *bg, const char *argv0, const std::string &dir_str,
                             ViewMode vm, DiffScope dscope, bool buoyancy_heat,
                             const GitHistoryState &gh_snap, bool run_introspect = true) {
    if (!bg || !bg->pool) return false;
    std::error_code ec;
    fs::path dir = fs::weakly_canonical(fs::path(dir_str), ec);
    if (ec) dir = fs::path(dir_str);
    std::string final_p = (dir / "codebase_index.marshal").string();
    std::string tmp_p   = final_p + ".tmp";
    std::string flist_p = final_p + ".files.tmp";

    {
        std::lock_guard<std::mutex> lk(bg->mu);
        bg->target_dir = dir.string();
        bg->final_marshal = final_p;
        bg->stage = run_introspect ? "Scanning files..." : "Loading index...";
        bg->err.clear();
        bg->staged.reset();
    }
    bg->is_relayout_only = false;
    bg->done.store(0);
    bg->total.store(0);
    bg->ok.store(false);
    bg->finished.store(false);
    bg->running.store(true);

    IndexJob *j = new IndexJob();
    j->self = bg;
    j->argv0_s = argv0 ? argv0 : "viewer";
    j->dir_str = dir.string();
    j->tmp_p = tmp_p;
    j->final_p = final_p;
    j->flist_p = flist_p;
    j->vm = vm;
    j->dscope = dscope;
    j->buoyancy_heat = buoyancy_heat;
    j->gh_copy.is_git_repo = gh_snap.is_git_repo;
    j->gh_copy.is_partial_clone = gh_snap.is_partial_clone;
    j->gh_copy.ready = gh_snap.ready;
    j->gh_copy.file_stats = gh_snap.file_stats;
    j->run_introspect = run_introspect;

    work_pool_submit(bg->pool, WORK_LANE_INDEX, /*cancel_prev=*/1,
                     bg_index_job_run, bg_index_job_done, j);
    return true;
}

static void bg_relayout_job_run(void *vp, const McCancel *cancel) {
    RelayoutJob *j = (RelayoutJob *)vp;
    if (mc_cancelled(cancel)) return;
    MC_PROF_SCOPE("bg_layout_total");
    auto stg = std::make_unique<ViewerState>();
    stg->idx = j->idx_copy;
    stg->index_path = j->idx_path;
    stg->project_dir = j->proj_dir;
    stg->file_includes = j->incs;
    stg->view_mode = j->vm;
    stg->diff_scope = j->dscope;
    stg->buoyancy_by_heat = j->bheat;
    stg->git_history = j->gh_copy;
    viewer_build_layout(*stg);
    memset(&stg->idx, 0, sizeof(stg->idx));
    j->job_staged = std::move(stg);
}

static void bg_relayout_job_done(void *vp, int cancelled) {
    RelayoutJob *j = (RelayoutJob *)vp;
    BgIndexer *self = j->self;
    if (!cancelled) {
        {
            std::lock_guard<std::mutex> lk(self->mu);
            self->staged = std::move(j->job_staged);
        }
        self->ok.store(true);
        self->running.store(false);
        self->finished.store(true);
    }
    delete j;
}

static bool bg_indexer_start_relayout(BgIndexer *bg, const ViewerState &st) {
    if (!bg || !bg->pool || bg->running.load() || st.idx.file_count == 0) return false;
    {
        std::lock_guard<std::mutex> lk(bg->mu);
        bg->stage = "Updating layout...";
        bg->err.clear();
        bg->staged.reset();
    }
    bg->is_relayout_only = true;
    bg->done.store(0);
    bg->total.store(0);
    bg->ok.store(false);
    bg->finished.store(false);
    bg->running.store(true);

    RelayoutJob *j = new RelayoutJob();
    j->self = bg;
    j->idx_copy = st.idx;
    j->idx_path = st.index_path;
    j->proj_dir = st.project_dir;
    j->incs = st.file_includes;
    j->vm = st.view_mode;
    j->dscope = st.diff_scope;
    j->bheat = st.buoyancy_by_heat;
    j->gh_copy.is_git_repo = st.git_history.is_git_repo;
    j->gh_copy.is_partial_clone = st.git_history.is_partial_clone;
    j->gh_copy.ready = st.git_history.ready;
    j->gh_copy.file_stats = st.git_history.file_stats;

    work_pool_submit(bg->pool, WORK_LANE_LAYOUT, /*cancel_prev=*/1,
                     bg_relayout_job_run, bg_relayout_job_done, j);
    return true;
}

static int run_headless_check(ViewerState &st) {
    viewer_build_layout(st);
    viewer_load_pins(st, viewer_pins_path(st));
    viewer_fit_view(st, 1280.0f, 800.0f);
    if (st.nodes.empty()) {
        fprintf(stderr, "viewer --headless-check: FAIL (no nodes laid out)\n");
        return 1;
    }
    Annotation an = {};
    an.fn_idx = st.idx.function_count > 0 ? 0 : INDEX_INVALID_IDX;
    an.struct_idx = INDEX_INVALID_IDX;
    an.field_idx = INDEX_INVALID_IDX;
    an.file_idx = INDEX_INVALID_IDX;
    an.edge_idx = -1;
    an.level = 1;
    snprintf(an.note, sizeof(an.note), "check prompt packing");
    st.annotations.push_back(an);
    viewer_rebuild_prompt(st);
    if (st.packed_prompt.empty()) {
        fprintf(stderr, "viewer --headless-check: FAIL (empty prompt)\n");
        return 1;
    }
    if (getenv("MC_CHECK_FINDINGS")) for (const GraphNode &n : st.nodes) {
        if (!n.mt_hazard && !n.is_unused) continue;
        const char *sid = n.is_struct ? st.idx.structs[n.row_idx].sid : st.idx.funcs[n.row_idx].sid;
        if (n.is_unused) printf("unused %s\n", sid);
        if (n.mt_hazard) printf("MT %s\n", sid);
    }
    printf("viewer --headless-check: PASS (%zu nodes, %zu agg_edges from %u raw, %zu containers, %ld prompt tokens)\n",
           st.nodes.size(), st.agg_edges.size(), st.idx.edge_count, st.containers.size(), st.prompt_tokens);
    return 0;
}

static void update_window_title(SDL_Window *window, const ViewerState &st) {
    if (!window) return;
    if (st.index_path.empty()) {
        SDL_SetWindowTitle(window, "ManagerC — Codebase X-Ray");
        return;
    }
    std::error_code ec;
    fs::path p = fs::weakly_canonical(fs::path(st.index_path), ec);
    if (ec) p = fs::path(st.index_path);
    std::string name = (p.filename() == "codebase_index.marshal" && p.has_parent_path())
                     ? p.parent_path().filename().string()
                     : p.filename().string();
    std::string title = "ManagerC — " + (name.empty() ? p.string() : name);
    SDL_SetWindowTitle(window, title.c_str());
}

static bool load_index_into_state(ViewerState &st, const std::string &index_path,
                                  const std::string &recent_entry,
                                  SDL_Window *window, float canvas_w, float canvas_h,
                                  bool record_recent, std::string &out_err) {
    CodebaseIndex next_idx = {};
    char err[256] = {};
    bool decoded;
    {
        MC_PROF_SCOPE("index_decode");
        decoded = core_load_graph(index_path.c_str(), &next_idx, err, sizeof(err));
    }
    if (!decoded) {
        out_err = std::string("Failed to load '") + index_path + "': " + err;
        return false;
    }

    core_free(&st.idx);
    st.idx = next_idx;
    st.index_path = index_path;
    st.file_includes.clear();

    /* Reset transient per-codebase UI state */
    st.selected_node = -1;
    st.focused_node = -1;
    st.selected_edge = -1;
    st.selected_sid.clear();
    st.recent_sids.clear();
    st.breadcrumbs.clear();
    st.nav_history.clear();
    st.nav_pos = -1;
    st.pinned_nodes.clear();
    st.orphaned_pins = 0;
    st.highlight_path.clear();
    st.has_diff = false;
    st.node_diff_flags.clear();
    st.diff_event_count = 0;
    st.annotations.clear();
    st.packed_prompt.clear();
    st.prompt_tokens = 0;
    st.active_target = -1;
    st.hide_out_of_target = false;
    st.codepath_root_fn = INDEX_INVALID_IDX;
    st.note_buf[0] = '\0';
    st.note_field_idx = INDEX_INVALID_IDX;

    viewer_build_layout(st);
    viewer_refresh_git_diff(st);
    viewer_load_pins(st, viewer_pins_path(st));
    if (canvas_w > 10.0f && canvas_h > 10.0f) {
        viewer_fit_view(st, canvas_w, canvas_h);
    }
    update_window_title(window, st);
    if (record_recent && !recent_entry.empty()) viewer_add_recent(st, recent_entry);
    if (window) {
        viewer_start_git_history(st);
    }
    return true;
}

static bool open_project_or_index(ViewerState &st, const char *argv0, const std::string &target_path,
                                  BgIndexer *bg, bool force_reindex,
                                  SDL_Window *window, float canvas_w, float canvas_h,
                                  bool record_recent, std::string &out_err) {
    std::error_code ec;
    if (fs::is_directory(target_path, ec)) {
        fs::path dir = fs::weakly_canonical(fs::path(target_path), ec);
        if (ec) dir = fs::path(target_path);
        st.project_dir = dir.string();
        fs::path cached_marshal = dir / "codebase_index.marshal";

        /* Interactive async path: NEVER block the UI thread (directory scan, introspect, load, layout all off-thread)! */
        if (bg) {
            bool already_loaded = (st.index_path == cached_marshal.string() && st.idx.file_count > 0);
            if (!already_loaded && record_recent) {
                viewer_add_recent(st, dir.string());
            }
            if (!bg_indexer_start(bg, argv0, dir.string(), st.view_mode, st.diff_scope, st.buoyancy_by_heat,
                                  st.git_history, force_reindex)) {
                out_err = "Background worker busy";
                return already_loaded;
            }
            st.bg_indexing = true;
            st.bg_index_done = 0;
            st.bg_index_total = 0;
            st.bg_index_label = dir.filename().string();
            st.bg_index_stage = force_reindex ? "Scanning files..." : "Loading...";
            return true;
        }

        /* Synchronous fallback (headless/script mode only) */
        if (!force_reindex && is_index_fresh(dir, cached_marshal)) {
            return load_index_into_state(st, cached_marshal.string(), dir.string(),
                                         window, canvas_w, canvas_h, record_recent, out_err);
        }

        /* Synchronous path (--headless-check / --script) */
        std::string generated;
        if (!index_directory_sync(argv0, dir.string(), generated)) {
            out_err = "Failed to index directory: " + dir.string();
            return false;
        }
        return load_index_into_state(st, generated, dir.string(),
                                     window, canvas_w, canvas_h, record_recent, out_err);
    }

    st.project_dir = fs::path(target_path).parent_path().string();
    return load_index_into_state(st, target_path, target_path,
                                 window, canvas_w, canvas_h, record_recent, out_err);
}

static void draw_profiler_hud(const ViewerState &st, float canvas_w) {
    McProfiler &p = McProfiler::get();
    if (!p.show_hud) return;

    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + std::max(16.0f, canvas_w - 390.0f), vp->Pos.y + 58.0f),
                            ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(380.0f, 0.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.90f);
    if (!ImGui::Begin("Profiler (F3)###mc_prof_hud", &p.show_hud,
                      ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return;
    }

    double fps = (p.ema_frame_ms > 0.001) ? (1000.0 / p.ema_frame_ms) : 0.0;
    ImVec4 fps_col = (p.ema_frame_ms <= 8.0) ? ImVec4(0.42f, 0.88f, 0.56f, 1.0f)
                   : (p.ema_frame_ms <= 16.6) ? ImVec4(0.95f, 0.78f, 0.35f, 1.0f)
                                              : ImVec4(0.96f, 0.38f, 0.38f, 1.0f);
    ImGui::TextColored(fps_col, "CPU: %.2f ms  (EMA %.2f ms | %.0f FPS)",
                       p.last_frame_ms, p.ema_frame_ms, fps);
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset Peaks")) p.reset_peaks();

    ImGui::TextDisabled("Max: %.2f ms  |  %zu nodes, %zu containers, %zu edges",
                        p.max_frame_ms, st.nodes.size(), st.containers.size(), st.agg_edges.size());
    if (st.use_sdf_rects && sdf_renderer_available()) {
        ImGui::TextColored(ImVec4(0.50f, 0.85f, 1.0f, 1.0f), "Renderer: GPU SDF (%d rects / %d batches)",
                           sdf_last_frame_rects(), sdf_last_frame_batches());
    } else {
        ImGui::TextDisabled("Renderer: ImGui LOD");
    }

    /* Ordered ring buffer for sparkline */
    float ordered[McProfiler::HIST_LEN];
    for (int i = 0; i < McProfiler::HIST_LEN; i++) {
        ordered[i] = p.frame_hist[(p.hist_pos + i) % McProfiler::HIST_LEN];
    }
    ImGui::PlotLines("##prof_plot", ordered, McProfiler::HIST_LEN, 0,
                     "CPU ms / frame (0..33ms)", 0.0f, 33.3f, ImVec2(360.0f, 48.0f));

    if (ImGui::BeginTable("##prof_zones", 5,
                          ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg |
                          ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("Zone",  ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Last",  ImGuiTableColumnFlags_WidthFixed, 54.0f);
        ImGui::TableSetupColumn("EMA",   ImGuiTableColumnFlags_WidthFixed, 54.0f);
        ImGui::TableSetupColumn("Max",   ImGuiTableColumnFlags_WidthFixed, 54.0f);
        ImGui::TableSetupColumn("Calls", ImGuiTableColumnFlags_WidthFixed, 40.0f);
        ImGui::TableHeadersRow();

        int order[McProfiler::MAX_ZONES];
        for (int i = 0; i < p.n_zones; i++) order[i] = i;
        std::sort(order, order + p.n_zones, [&](int a, int b) {
            return p.zones[a].ema_ms > p.zones[b].ema_ms;
        });
        for (int k = 0; k < p.n_zones; k++) {
            const McProfZone &z = p.zones[order[k]];
            if (z.last_calls == 0 && z.ema_ms < 0.01 && z.max_ms < 0.05) continue;
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(z.name);
            ImGui::TableSetColumnIndex(1);
            ImGui::Text("%.2f", z.last_ms);
            ImGui::TableSetColumnIndex(2);
            if (z.ema_ms >= 5.0) ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.42f, 1.0f), "%.2f", z.ema_ms);
            else if (z.ema_ms >= 1.5) ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.35f, 1.0f), "%.2f", z.ema_ms);
            else ImGui::Text("%.2f", z.ema_ms);
            ImGui::TableSetColumnIndex(3);
            ImGui::TextDisabled("%.2f", z.max_ms);
            ImGui::TableSetColumnIndex(4);
            ImGui::TextDisabled("%d", z.last_calls);
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

/** Identify the longest inclusive UI scope. Nested times are not additive. */
static void log_spike(FILE *out, const ViewerState &st, const McProfiler &p) {
    if (!out || p.last_frame_ms <= 50) return;
    const McProfZone *top = nullptr;
    for (int i = 0; i < p.n_zones; ++i) {
        const auto &zone = p.zones[i];
        if (zone.last_calls && (!top || zone.last_ms > top->last_ms)) top = &zone;
    }
    fprintf(out, "%lld frame=%d ms=%.3f scope=%s scope_ms=%.3f view=%s lens=%d zoom=%.4f cards=%d edges=%d\n",
            (long long)time(nullptr), p.frame_count, p.last_frame_ms, top ? top->name : "unscoped",
            top ? top->last_ms : 0, viewer_mode_name(st.view_mode), (int)st.color_lens, st.cam.zoom,
            st.drawn_cards, st.drawn_edges);
    fflush(out);
}

/** Replay real view hotkeys. Measure submission to the first swap, not monitor scanout. */
struct ViewBench {
    using Clock = std::chrono::steady_clock;
    Clock::time_point start = Clock::now(), input;
    FILE *csv = nullptr;
    int frame = -1;
    double startup_ms = 0;
    static constexpr int frames_per_view = 12;

    bool advance(const ViewerState &st, const McProfiler &prof) {
        static const ViewMode modes[] = {ViewMode::FileTU, ViewMode::StructPrimacy, ViewMode::Classes,
                                         ViewMode::Codepath, ViewMode::Buoyancy};
        auto now = Clock::now();
        if (frame < 0) {
            startup_ms = std::chrono::duration<double, std::milli>(now - start).count();
        } else {
            int view = frame / frames_per_view;
            if (st.view_mode != modes[view]) return false;
            fprintf(csv, "%s,", viewer_mode_name(st.view_mode));
            if (frame % frames_per_view == 0) {
                double layout = -1;
                for (int i = 0; i < prof.n_zones; i++)
                    if (!strcmp(prof.zones[i].name, "layout_build_total")) layout = prof.zones[i].last_ms;
                if (layout <= 0) return false;
                fprintf(csv, "%.4f,", layout);
                if (!frame) fprintf(csv, "%.4f", startup_ms);
                fprintf(csv, ",%.4f,", std::chrono::duration<double, std::milli>(now - input).count());
            } else fprintf(csv, ",,,");
            fprintf(csv, "%.4f\n", prof.last_frame_ms);
        }
        if (++frame == 5 * frames_per_view) {
            int status = fclose(csv);
            csv = nullptr;
            return status == 0;
        }
        if (frame % frames_per_view == 0) {
            SDL_Event key = {};
            key.type = SDL_KEYDOWN;
            key.key.keysym.sym = SDLK_1 + frame / frames_per_view;
            key.key.keysym.scancode = SDL_GetScancodeFromKey(key.key.keysym.sym);
            input = Clock::now();
            if (SDL_PushEvent(&key) != 1) return false;
        }
        return true;
    }
};

int main(int argc, char **argv) {
    ViewBench bench;
    const char *path = nullptr;
    const char *script_path = nullptr;
    const char *diff_path = nullptr;
    const char *prof_out = nullptr;
    bool headless_check = false, check_spike = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--headless-check")) headless_check = true;
        else if (!strcmp(argv[i], "--check-spike")) check_spike = true;
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) script_path = argv[++i];
        else if (!strcmp(argv[i], "--diff") && i + 1 < argc) diff_path = argv[++i];
        else if (!strcmp(argv[i], "--prof-out") && i + 1 < argc) prof_out = argv[++i];
        else if (argv[i][0] != '-') path = argv[i];
    }

    mc_prof_init(prof_out);
    mc_diag_install("managerc_viewer");

    ScriptPlayer script;
    if (script_path && !script.load(script_path)) {
        fprintf(stderr, "viewer: failed to load script '%s'\n", script_path);
        return 1;
    }

    ViewerState st;
    WorkPool *work_pool = headless_check ? nullptr : work_pool_create(3, 0);
    BgIndexer bg_indexer;
    bg_indexer.pool = work_pool;
    viewer_load_recents(st);

    bool loaded_initial = false;
    std::string initial_target;
    if (path) {
        initial_target = path;
    } else {
        std::error_code ec;
        if (fs::exists("codebase_index.marshal", ec)) {
            initial_target = "codebase_index.marshal";
        }
    }

    if (!initial_target.empty()) {
        std::string load_err;
        BgIndexer *use_bg = (!headless_check && !script_path) ? &bg_indexer : nullptr;
        if (!open_project_or_index(st, argv[0], initial_target, use_bg, false, nullptr, 0.0f, 0.0f,
                                   !headless_check && !script_path, load_err)) {
            fprintf(stderr, "viewer: %s\n", load_err.c_str());
            return 1;
        }
        loaded_initial = true;
    }

    if (headless_check) {
        if (!loaded_initial) {
            fprintf(stderr, "viewer --headless-check: FAIL (no index specified)\n");
            return 1;
        }
        int rc = run_headless_check(st);
        if (check_spike) {
            McProfiler &prof = McProfiler::get();
            prof.begin_frame();
            { MC_PROF_SCOPE("injected_hitch"); SDL_Delay(60); }
            prof.end_frame();
            log_spike(stdout, st, prof);
        }
        work_pool_shutdown(work_pool);
        viewer_stop_git_history();
        core_free(&st.idx);
        mc_prof_shutdown();
        return rc;
    }

    if (diff_path && loaded_initial) viewer_load_diff(st, diff_path);

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "viewer: SDL_Init failed: %s\n", SDL_GetError());
        core_free(&st.idx);
        return 1;
    }
    uint32_t sdl_wakeup_ev = SDL_RegisterEvents(1);
    work_pool_set_wakeup_event(work_pool, sdl_wakeup_ev);

    const char *glsl_version = "#version 330 core";
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    SDL_Window *window = SDL_CreateWindow(
        "ManagerC — Codebase X-Ray",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        1360, 840,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window) {
        fprintf(stderr, "viewer: SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        core_free(&st.idx);
        return 1;
    }
    SDL_SetWindowMinimumSize(window, 640, 420);

    SDL_GLContext gl_ctx = SDL_GL_CreateContext(window);
    SDL_GL_MakeCurrent(window, gl_ctx);
    SDL_GL_SetSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    viewer_apply_prospero_theme();

    /* Bake 4 discrete crisp UI font sizes (11, 14, 18, 24px) + crisp monospace code font */
    const char *ui_fonts[] = {
#ifdef _WIN32
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "C:/Windows/Fonts/tahoma.ttf",
        "C:/Windows/Fonts/LiberationSans-Regular.ttf",
#endif
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        nullptr
    };
    const char *mono_fonts[] = {
#ifdef _WIN32
        "C:/Windows/Fonts/consola.ttf",
        "C:/Windows/Fonts/lucon.ttf",
        "C:/Windows/Fonts/cour.ttf",
        "C:/Windows/Fonts/LiberationMono-Regular.ttf",
#endif
        "/usr/share/fonts/truetype/ubuntu/UbuntuMono-R.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        nullptr
    };
    const char *chosen_ui = nullptr;
    std::error_code f_ec;
    for (int i = 0; ui_fonts[i]; i++) { if (fs::exists(ui_fonts[i], f_ec)) { chosen_ui = ui_fonts[i]; break; } }
    const char *chosen_mono = nullptr;
    for (int i = 0; mono_fonts[i]; i++) { if (fs::exists(mono_fonts[i], f_ec)) { chosen_mono = mono_fonts[i]; break; } }

    const float sizes[4] = { 12.0f, 16.0f, 22.0f, 32.0f };
    if (chosen_ui) {
        /* Default UI chrome font = 17px (fixed crisp chrome; st.ui_font_scale scales canvas card text) */
        io.Fonts->AddFontFromFileTTF(chosen_ui, 17.0f);
        for (int s = 0; s < 4; s++) st.fonts[s] = io.Fonts->AddFontFromFileTTF(chosen_ui, sizes[s]);
    }
    if (chosen_mono) {
        st.code_font = io.Fonts->AddFontFromFileTTF(chosen_mono, 15.5f);
    }

    ImGui_ImplSDL2_InitForOpenGL(window, gl_ctx);
    ImGui_ImplOpenGL3_Init(glsl_version);
    sdf_renderer_init();
    update_window_title(window, st);
    if (!loaded_initial) {
        viewer_request_open_dialog(st);
    } else if (!st.bg_indexing && st.idx.file_count > 0 && !st.git_history.loading && !st.git_history.ready) {
        viewer_start_git_history(st);
    }

    FILE *spikes = nullptr;
    if (*mc_prof_path()) {
        fs::path log = fs::path(mc_prof_path()).parent_path() / "last_spikes.txt";
        spikes = fopen(log.string().c_str(), "w");
        if (!spikes) perror("last_spikes.txt");
    }
    int exit_code = 0;
    bool first_frame = true;
    bool running = true;
    int idle_frames = 0;
    while (running) {
        /* Passive event-driven sleep (Prospero gui_sdl.cpp style): 0% CPU/GPU when idle. */
        bool need_active = first_frame || script_path != nullptr ||
                           st.cam.easing || st.bg_indexing || st.git_history.loading ||
                           st.async_relayout_needed || st.reindex_requested ||
                           !st.pending_open_path.empty() ||
                           (st.timeline.open && (st.timeline.playing || st.timeline.animating || st.timeline.node_deltas_loading)) ||
                           (st.status_time > 0.0 && ImGui::GetTime() - st.status_time < 4.5) ||
                           idle_frames < 4;

        SDL_Event ev;
        bool has_first_ev = false;
        if (!need_active) {
            if (SDL_WaitEventTimeout(&ev, 250)) {
                has_first_ev = true;
                idle_frames = 0;
            } else {
                /* Periodic wakeup (4 Hz) to drain any non-WorkPool async completions (e.g. git_history). */
                work_pool_drain_ui(work_pool);
                if (!st.bg_indexing && !st.async_relayout_needed && !st.git_history.loading) {
                    continue;
                }
            }
        }

        McProfiler::get().begin_frame();
        st.drawn_cards = st.drawn_edges = 0;
        work_pool_drain_ui(work_pool);
        int ev_count = 0;
        while (has_first_ev || SDL_PollEvent(&ev)) {
            has_first_ev = false;
            ev_count++;
            ImGui_ImplSDL2_ProcessEvent(&ev);
            if (ev.type == SDL_QUIT) running = false;
            if (ev.type == SDL_MOUSEBUTTONDOWN) {
                if (ev.button.button == SDL_BUTTON_X1) {
                    viewer_nav_back(st);
                } else if (ev.button.button == SDL_BUTTON_X2) {
                    viewer_nav_forward(st);
                }
            }
            if (ev.type == SDL_KEYDOWN) {
                SDL_Keycode k = ev.key.keysym.sym;
                bool ctrl = (ev.key.keysym.mod & KMOD_CTRL) != 0;
                bool shift = (ev.key.keysym.mod & KMOD_SHIFT) != 0;
                bool alt = (ev.key.keysym.mod & KMOD_ALT) != 0;
                if (k == SDLK_LEFT && alt) {
                    viewer_nav_back(st);
                } else if (k == SDLK_RIGHT && alt) {
                    viewer_nav_forward(st);
                } else if (k == SDLK_F3) {
                    McProfiler::get().show_hud = !McProfiler::get().show_hud;
                } else if ((k == SDLK_k && ctrl) || (k == SDLK_p && ctrl && shift)) {
                    viewer_request_command_palette(st);
                } else if (k == SDLK_o && ctrl) {
                    viewer_request_open_dialog(st);
                } else if (k == SDLK_r && ctrl) {
                    st.reindex_requested = true;
                } else if (!io.WantTextInput && !st.open_dialog_shown && !st.cmd_palette_shown &&
                           !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
                    if (k == SDLK_ESCAPE) {
                        if (st.focused_node >= 0 || st.selected_node >= 0) {
                            st.focused_node = -1;
                            st.selected_node = -1;
                            st.selected_edge = -1;
                            st.selected_sid.clear();
                        } else {
                            running = false;
                        }
                    } else if (k == SDLK_1) {
                        viewer_nav_record_before_move(st);
                        st.view_mode = ViewMode::FileTU;
                        viewer_build_layout(st);
                        int w, h; SDL_GetWindowSize(window, &w, &h);
                        viewer_fit_view(st, (float)w - 440.0f, (float)h - 60.0f);
                        viewer_nav_record_after_move(st);
                    } else if (k == SDLK_2) {
                        viewer_nav_record_before_move(st);
                        st.view_mode = ViewMode::StructPrimacy;
                        viewer_build_layout(st);
                        int w, h; SDL_GetWindowSize(window, &w, &h);
                        viewer_fit_view(st, (float)w - 440.0f, (float)h - 60.0f);
                        viewer_nav_record_after_move(st);
                    } else if (k == SDLK_3) {
                        viewer_nav_record_before_move(st);
                        st.view_mode = ViewMode::Classes;
                        viewer_build_layout(st);
                        int w, h; SDL_GetWindowSize(window, &w, &h);
                        viewer_fit_view(st, (float)w - 440.0f, (float)h - 60.0f);
                        viewer_nav_record_after_move(st);
                    } else if (k == SDLK_4) {
                        viewer_nav_record_before_move(st);
                        st.view_mode = ViewMode::Codepath;
                        viewer_build_layout(st);
                        int w, h; SDL_GetWindowSize(window, &w, &h);
                        viewer_fit_view(st, (float)w - 440.0f, (float)h - 60.0f);
                        viewer_nav_record_after_move(st);
                    } else if (k == SDLK_5) {
                        viewer_nav_record_before_move(st);
                        st.view_mode = ViewMode::Buoyancy;
                        viewer_build_layout(st);
                        int w, h; SDL_GetWindowSize(window, &w, &h);
                        viewer_fit_view(st, (float)w - 440.0f, (float)h - 60.0f);
                        viewer_nav_record_after_move(st);
                    } else if (k == SDLK_e) st.show_all_edges = !st.show_all_edges;
                    else if (k == SDLK_t) st.timeline.open = !st.timeline.open;
                    else if (k == SDLK_SPACE && st.timeline.open && !st.git_history.commits.empty()) {
                        if (st.timeline.cursor == 0 && !st.timeline.playing)
                            st.timeline.cursor = (int)st.git_history.commits.size() - 1;
                        st.timeline.playing = !st.timeline.playing;
                    } else if ((k == SDLK_LEFTBRACKET || k == SDLK_COMMA || (k == SDLK_LEFT && !alt)) &&
                               st.timeline.open && !st.git_history.commits.empty()) {
                        st.timeline.playing = false;
                        st.timeline.cursor = std::min((int)st.git_history.commits.size() - 1, st.timeline.cursor + 1);
                    } else if ((k == SDLK_RIGHTBRACKET || k == SDLK_PERIOD || (k == SDLK_RIGHT && !alt)) &&
                               st.timeline.open && !st.git_history.commits.empty()) {
                        st.timeline.playing = false;
                        st.timeline.cursor = std::max(0, st.timeline.cursor - 1);
                    }
                    else if (k == SDLK_SLASH) st.focus_search = true;
                    else if (k == SDLK_f) {
                        viewer_nav_record_before_move(st);
                        int w, h;
                        SDL_GetWindowSize(window, &w, &h);
                        viewer_fit_view(st, (float)w - 380.0f, (float)h - 60.0f);
                        viewer_nav_record_after_move(st);
                    } else if (k == SDLK_c && ctrl) {
                        viewer_rebuild_prompt(st);
                        if (!st.packed_prompt.empty()) {
                            int ok = (SDL_SetClipboardText(st.packed_prompt.c_str()) == 0);
                            st.status_msg = ok ? "Copied prompt to clipboard" : "Clipboard copy failed";
                            st.status_time = ImGui::GetTime();
                        }
                    } else if ((k == SDLK_EQUALS || k == SDLK_PLUS || k == SDLK_KP_PLUS) && ctrl) {
                        st.ui_font_scale = std::min(1.80f, st.ui_font_scale + 0.10f);
                    } else if ((k == SDLK_MINUS || k == SDLK_KP_MINUS) && ctrl) {
                        st.ui_font_scale = std::max(0.75f, st.ui_font_scale - 0.10f);
                    } else if ((k == SDLK_0 || k == SDLK_KP_0) && ctrl) {
                        st.ui_font_scale = 1.0f;
                    }
                }
            }
        }

        viewer_poll_git_history(st);
        if (script.active && script.rec_remaining > 0 && st.timeline.open && st.timeline.node_deltas_loading) {
            for (int wi = 0; wi < 80 && st.timeline.node_deltas_loading; wi++) {
                SDL_Delay(2);
                viewer_poll_git_history(st);
            }
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        if (script.active && script.rec_remaining > 0 && script.rec_dt > 0.0f) {
            io.DeltaTime = script.rec_dt;
        }
        ImGui::NewFrame();
        sdf_begin_frame(io.DisplaySize.x, io.DisplaySize.y);

        ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->Pos);
        ImGui::SetNextWindowSize(vp->Size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 6.0f));
        ImGui::Begin("##main", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);

        float min_canvas_w = std::min(320.0f, vp->Size.x * 0.55f);
        float inspector_w = std::max(240.0f, std::min(460.0f, vp->Size.x * 0.30f));
        if (vp->Size.x - inspector_w - 20.0f < min_canvas_w)
            inspector_w = std::max(180.0f, vp->Size.x - min_canvas_w - 20.0f);
        float canvas_w = std::max(120.0f, vp->Size.x - inspector_w - 20.0f);
        static float last_canvas_h = 0.0f;
        float est_canvas_h = (last_canvas_h > 0.0f) ? last_canvas_h : std::max(120.0f, vp->Size.y - 96.0f);

        viewer_draw_toolbar(st, canvas_w, est_canvas_h);

        float canvas_h = std::max(120.0f, ImGui::GetContentRegionAvail().y);
        last_canvas_h = canvas_h;
        if (first_frame) {
            viewer_fit_view(st, canvas_w, canvas_h);
            first_frame = false;
        }

        ImGui::BeginChild("##canvas_pane", ImVec2(canvas_w, 0), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        viewer_draw_canvas(st);
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::BeginChild("##right_pane", ImVec2(0, 0), true);
        viewer_draw_inspector(st);
        viewer_draw_prompt_tray(st);
        ImGui::EndChild();

        viewer_draw_open_dialog(st);
        viewer_draw_command_palette(st, canvas_w, canvas_h);
        viewer_draw_note_popup(st);

        /* Non-blocking background indexing & layout progress overlay */
        if (st.bg_indexing) {
            st.bg_index_done = bg_indexer.done.load();
            st.bg_index_total = bg_indexer.total.load();
            {
                std::lock_guard<std::mutex> lk(bg_indexer.mu);
                st.bg_index_stage = bg_indexer.stage;
            }
            ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + canvas_w * 0.5f, vp->Pos.y + 62.0f),
                                    ImGuiCond_Always, ImVec2(0.5f, 0.0f));
            ImGui::Begin("##bg_idx_banner", nullptr,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoSavedSettings);
            float frac = (st.bg_index_total > 0)
                       ? std::min(1.0f, (float)st.bg_index_done / (float)st.bg_index_total)
                       : -1.0f * (float)ImGui::GetTime();
            char pbuf[192];
            if (st.bg_index_stage == "Indexing" && st.bg_index_total > 0)
                snprintf(pbuf, sizeof(pbuf), "Indexing %s... (%d / %d TUs)", st.bg_index_label.c_str(), st.bg_index_done, st.bg_index_total);
            else
                snprintf(pbuf, sizeof(pbuf), "%s %s", st.bg_index_stage.c_str(), st.bg_index_label.c_str());
            ImGui::TextUnformatted(pbuf);
            ImGui::ProgressBar(frac, ImVec2(260.0f, 8.0f), "");
            ImGui::End();
        }

        ImGui::End();
        ImGui::PopStyleVar(2);

        draw_profiler_hud(st, canvas_w);

        /* Check if background indexer/relayout finished and hot-swap in O(1) on UI thread! */
        if (st.bg_indexing && bg_indexer.finished.load()) {
            st.bg_indexing = false;
            if (bg_indexer.ok.load()) {
                std::unique_ptr<ViewerState> stg;
                bool relayout_only = bg_indexer.is_relayout_only;
                {
                    std::lock_guard<std::mutex> lk(bg_indexer.mu);
                    stg = std::move(bg_indexer.staged);
                }
                if (stg) {
                    if (!relayout_only) {
                        CodebaseIndex old_idx = st.idx;
                        st.idx = stg->idx;
                        memset(&stg->idx, 0, sizeof(stg->idx));
                        core_free(&old_idx);
                        st.index_path = std::move(stg->index_path);
                        st.project_dir = std::move(stg->project_dir);
                        st.selected_node = -1;
                        st.focused_node = -1;
                        st.selected_edge = -1;
                        st.selected_sid.clear();
                        st.breadcrumbs.clear();
                        st.nav_history.clear();
                        st.nav_pos = -1;
                        st.pinned_nodes = std::move(stg->pinned_nodes);
                        st.orphaned_pins = stg->orphaned_pins;
                        st.annotations.clear();
                        st.packed_prompt.clear();
                        st.prompt_tokens = 0;
                        st.active_target = -1;
                    }
                    /* Instant O(1) swap of prebuilt layout & diff vectors */
                    st.nodes              = std::move(stg->nodes);
                    st.struct_to_node     = std::move(stg->struct_to_node);
                    st.func_to_node       = std::move(stg->func_to_node);
                    st.agg_edges          = std::move(stg->agg_edges);
                    st.node_adj_edges     = std::move(stg->node_adj_edges);
                    st.containers         = std::move(stg->containers);
                    st.orphan_nodes       = std::move(stg->orphan_nodes);
                    st.file_agg_edges     = std::move(stg->file_agg_edges);
                    st.cluster_hulls      = std::move(stg->cluster_hulls);
                    st.cluster_edges      = std::move(stg->cluster_edges);
                    st.tier_bands         = std::move(stg->tier_bands);
                    st.file_includes      = std::move(stg->file_includes);
                    st.max_fn_loc         = stg->max_fn_loc;
                    st.cached_unused_count = stg->cached_unused_count;
                    st.cached_entry_points = std::move(stg->cached_entry_points);
                    st.cached_top_structs  = std::move(stg->cached_top_structs);
                    st.targets            = std::move(stg->targets);
                    for (int l = 0; l < LANG_KIND_COUNT; l++) st.lang_counts[l] = stg->lang_counts[l];
                    st.file_changed       = std::move(stg->file_changed);
                    st.node_changed       = std::move(stg->node_changed);
                    st.node_blast_radius  = std::move(stg->node_blast_radius);
                    st.edge_wall_crossing = std::move(stg->edge_wall_crossing);
                    st.file_line_diffs    = std::move(stg->file_line_diffs);
                    st.watchdog           = std::move(stg->watchdog);
                    st.changed_file_count = stg->changed_file_count;
                    st.changed_node_count = stg->changed_node_count;
                    st.git_diff_summary   = std::move(stg->git_diff_summary);

                    if (canvas_w > 10.0f && canvas_h > 10.0f) {
                        viewer_fit_view(st, canvas_w, canvas_h);
                    }
                    if (!relayout_only) {
                        update_window_title(window, st);
                        viewer_start_git_history(st);
                        st.status_msg = "Indexed " + st.bg_index_label;
                        st.status_time = ImGui::GetTime();
                    }
                }
            } else {
                std::lock_guard<std::mutex> lk(bg_indexer.mu);
                st.status_msg = bg_indexer.err.empty() ? "Indexing failed" : bg_indexer.err;
                st.status_time = ImGui::GetTime();
            }
        }

        /* Non-blocking async relayout (e.g. when git history finishes while in Activity view) */
        if (st.async_relayout_needed && !st.bg_indexing && st.idx.file_count > 0) {
            st.async_relayout_needed = false;
            if (bg_indexer_start_relayout(&bg_indexer, st)) {
                st.bg_indexing = true;
                st.bg_index_label = "";
                st.bg_index_stage = "Updating layout...";
            }
        }

        if (st.reindex_requested && !st.project_dir.empty()) {
            st.reindex_requested = false;
            std::string load_err;
            open_project_or_index(st, argv[0], st.project_dir, script_path ? nullptr : &bg_indexer, true,
                                  window, canvas_w, canvas_h, false, load_err);
        }

        if (!st.pending_open_path.empty()) {
            std::string req = st.pending_open_path;
            st.pending_open_path.clear();
            std::string load_err;
            if (open_project_or_index(st, argv[0], req, script_path ? nullptr : &bg_indexer, false,
                                      window, canvas_w, canvas_h, !script_path, load_err)) {
                st.status_msg = st.bg_indexing ? ("Indexing " + st.bg_index_label + "...") : ("Opened " + req);
                st.status_time = ImGui::GetTime();
            } else {
                st.status_msg = load_err;
                st.status_time = ImGui::GetTime();
                viewer_request_open_dialog(st, req);
                st.open_dialog_err = load_err;
            }
        }

        {
            MC_PROF_SCOPE("imgui_render_gl");
            ImGui::Render();
            glViewport(0, 0, (int)io.DisplaySize.x, (int)io.DisplaySize.y);
            glClearColor(0.07f, 0.08f, 0.10f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        }
        McProfiler::get().end_frame();
        log_spike(spikes, st, McProfiler::get());
#ifdef MC_COZ
        COZ_PROGRESS_NAMED("frame");
#endif

        /* Execute one script step per frame after rendering (so screenshots capture the rendered frame) */
        if (script.active && !bench.csv) {
            if (script.rec_remaining > 0) {
                char fpath[1024];
                snprintf(fpath, sizeof(fpath), "%s/frame_%05d.png", script.rec_dir.c_str(), script.rec_idx++);
                int dw = (int)io.DisplaySize.x, dh = (int)io.DisplaySize.y;
                if (!save_screenshot_png(dw, dh, fpath)) {
                    fprintf(stderr, "viewer: failed to save record frame %s\n", fpath);
                    script.rec_remaining = 0;
                } else {
                    script.rec_remaining--;
                }
            } else if (script.wait_git) {
                if (st.git_history.ready || !st.git_history.loading) {
                    script.wait_git = false;
                } else {
                    SDL_Delay(10);
                }
            } else if (script.wait_frames > 0) {
                script.wait_frames--;
            } else if (script.pc < script.lines.size()) {
                std::istringstream iss(script.lines[script.pc++]);
                std::string cmd;
                iss >> cmd;
                if (cmd == "bench_views") {
                    std::string csv; iss >> csv;
                    bench.csv = fopen(csv.c_str(), "w");
                    if (!bench.csv) { perror("bench_views"); running = false; exit_code = 1; }
                    else fprintf(bench.csv, "view,layout_ms,first_frame_ms,input_ms,frame_ms\n");
                } else if (cmd == "wait") {
                    int n = 1; iss >> n;
                    script.wait_frames = std::max(0, n - 1);
                } else if (cmd == "wait_git") {
                    if (!st.git_history.ready && st.git_history.loading) script.wait_git = true;
                } else if (cmd == "screenshot") {
                    std::string out_png; iss >> out_png;
                    int dw = (int)io.DisplaySize.x, dh = (int)io.DisplaySize.y;
                    if (save_screenshot_png(dw, dh, out_png))
                        printf("viewer: saved screenshot %s (%dx%d)\n", out_png.c_str(), dw, dh);
                    else
                        fprintf(stderr, "viewer: failed to save screenshot %s\n", out_png.c_str());
                } else if (cmd == "record") {
                    std::string rdir; int frames = 0; float fps = 30.0f;
                    iss >> rdir >> frames;
                    if (!(iss >> fps) || fps < 1.0f) fps = 30.0f;
                    if (!rdir.empty() && frames > 0) {
                        std::error_code rec_ec;
                        fs::create_directories(rdir, rec_ec);
                        script.rec_dir = rdir;
                        script.rec_remaining = frames;
                        script.rec_idx = 0;
                        script.rec_dt = 1.0f / fps;
                    }
                } else if (cmd == "mode") {
                    std::string m; iss >> m;
                    if (m == "struct") st.view_mode = ViewMode::StructPrimacy;
                    else if (m == "classes" || m == "class") st.view_mode = ViewMode::Classes;
                    else if (m == "codepath") st.view_mode = ViewMode::Codepath;
                    else if (m == "activity" || m == "buoyancy") st.view_mode = ViewMode::Buoyancy;
                    else st.view_mode = ViewMode::FileTU;
                    McProfiler::get().begin_frame();
                    viewer_build_layout(st);
                    viewer_fit_view(st, canvas_w, canvas_h);
                    McProfiler::get().end_frame();
                    McProfiler::get().dump(stdout, ("switch_to_" + m).c_str());
                } else if (cmd == "sort_heat") {
                    int v = 1; iss >> v;
                    st.buoyancy_by_heat = (v != 0);
                    if (st.view_mode == ViewMode::Buoyancy) {
                        viewer_build_layout(st);
                        viewer_fit_view(st, canvas_w, canvas_h);
                    }
                } else if (cmd == "lens") {
                    std::string l; iss >> l;
                    if (l == "diff") st.color_lens = ColorLens::DiffStatus;
                    else if (l == "heat") st.color_lens = ColorLens::ActivityHeat;
                    else if (l == "age") st.color_lens = ColorLens::AgeSediment;
                    else if (l == "author") st.color_lens = ColorLens::BlameAuthor;
                    else if (l == "lang") st.color_lens = ColorLens::Language;
                    else st.color_lens = ColorLens::Role;
                } else if (cmd == "timeline") {
                    std::string sub; iss >> sub;
                    if (sub == "open") {
                        st.timeline.open = true;
                    } else if (sub == "close") {
                        st.timeline.open = false;
                        st.timeline.playing = false;
                    } else if (sub == "play") {
                        float sp = 0.0f;
                        if (iss >> sp && sp > 0.0f) st.timeline.play_speed = sp;
                        st.timeline.open = true;
                        if (st.timeline.cursor == 0 && !st.git_history.commits.empty())
                            st.timeline.cursor = (int)st.git_history.commits.size() - 1;
                        st.timeline.playing = true;
                    } else if (sub == "pause") {
                        st.timeline.playing = false;
                    } else if (sub == "speed") {
                        float sp = 2.0f;
                        if (iss >> sp && sp > 0.0f) st.timeline.play_speed = sp;
                    } else if (sub == "cursor") {
                        int c = 0; iss >> c;
                        if (!st.git_history.commits.empty()) {
                            int nc = (int)st.git_history.commits.size();
                            st.timeline.cursor = std::max(0, std::min(nc - 1, c));
                        }
                    } else if (sub == "dim") {
                        int v = 1; iss >> v;
                        st.timeline.dim_unaffected = (v != 0);
                    }
                } else if (cmd == "target") {
                    std::string tname; iss >> tname;
                    st.active_target = -1;
                    for (size_t ti = 0; ti < st.targets.size(); ti++) {
                        if (st.targets[ti].name == tname) { st.active_target = (int)ti; break; }
                    }
                } else if (cmd == "hide_static") {
                    int v = 1; iss >> v; st.hide_static = (v != 0);
                } else if (cmd == "hide_unused") {
                    int v = 1; iss >> v; st.hide_unused = (v != 0);
                } else if (cmd == "all_edges") {
                    int v = 1; iss >> v; st.show_all_edges = (v != 0);
                } else if (cmd == "fit") {
                    viewer_fit_view(st, canvas_w, canvas_h);
                } else if (cmd == "zoom") {
                    float z = 1.0f; iss >> z;
                    z = std::max(0.015f, std::min(3.0f, z));
                    st.cam.zoom = st.cam.target_zoom = z;
                    st.cam.easing = false;
                    if (st.selected_node >= 0 && st.selected_node < (int)st.nodes.size()) {
                        const GraphNode &n = st.nodes[st.selected_node];
                        st.cam.pan_x = st.last_canvas_w * 0.5f - n.x * z;
                        st.cam.pan_y = st.last_canvas_h * 0.5f - n.y * z;
                    }
                } else if (cmd == "select") {
                    std::string sym; iss >> sym;
                    for (size_t ni = 0; ni < st.nodes.size(); ni++) {
                        if (sym == viewer_node_name(st, (int)ni)) {
                            viewer_select_node(st, (int)ni, true);
                            break;
                        }
                    }
                } else if (cmd == "cmd_palette") {
                    std::string rest;
                    std::getline(iss, rest);
                    size_t s = rest.find_first_not_of(" \t");
                    viewer_request_command_palette(st, (s == std::string::npos) ? "" : rest.substr(s).c_str());
                } else if (cmd == "add_note") {
                    std::string sym, rest;
                    iss >> sym;
                    std::getline(iss, rest);
                    size_t s = rest.find_first_not_of(" \t");
                    std::string txt = (s == std::string::npos) ? "Explain" : rest.substr(s);
                    for (size_t ni = 0; ni < st.nodes.size(); ni++) {
                        if (sym == viewer_node_name(st, (int)ni)) {
                            viewer_add_note(st, (int)ni, -1, INDEX_INVALID_IDX, txt.c_str());
                            break;
                        }
                    }
                } else if (cmd == "hover") {
                    float cx = 0, cy = 0; iss >> cx >> cy;
                    io.AddMousePosEvent(cx, cy);
                } else if (cmd == "click") {
                    float cx = 0, cy = 0; iss >> cx >> cy;
                    io.AddMousePosEvent(cx, cy);
                    io.AddMouseButtonEvent(0, true);
                    io.AddMouseButtonEvent(0, false);
                } else if (cmd == "wheel") {
                    float cx = 0, cy = 0, d = 0; iss >> cx >> cy >> d;
                    io.AddMousePosEvent(cx, cy);
                    io.AddMouseWheelEvent(0.0f, d);
                } else if (cmd == "dump_state") {
                    std::string out_txt; iss >> out_txt;
                    FILE *df = fopen(out_txt.c_str(), "w");
                    if (df) {
                        int io_cnt = 0, unused_cnt = 0;
                        for (const auto &n : st.nodes) {
                            if (n.is_io_gateway) io_cnt++;
                            if (n.is_unused) unused_cnt++;
                        }
                        fprintf(df, "index: %s\n", st.index_path.c_str());
                        fprintf(df, "view_mode: %s  cam_zoom: %.3f\n",
                                viewer_mode_name(st.view_mode), st.cam.zoom);
                        fprintf(df, "nodes: %zu  agg_edges: %zu (raw %u)  containers: %zu\n",
                                st.nodes.size(), st.agg_edges.size(), st.idx.edge_count, st.containers.size());
                        fprintf(df, "io_gateways: %d  unused_funcs: %d  max_fn_loc: %d\n",
                                io_cnt, unused_cnt, st.max_fn_loc);
                        fprintf(df, "selected: %s\n", viewer_node_name(st, st.selected_node));
                        fprintf(df, "active_target: %d (%s)  total_targets: %zu\n",
                                st.active_target,
                                (st.active_target >= 0 && st.active_target < (int)st.targets.size())
                                    ? st.targets[st.active_target].name.c_str() : "All",
                                st.targets.size());
                        for (size_t ti = 0; ti < st.targets.size(); ti++) {
                            int fn_in = 0, st_in = 0, files_in = 0;
                            for (bool b : st.targets[ti].file_included) if (b) files_in++;
                            for (size_t ni = 0; ni < st.targets[ti].node_included.size() && ni < st.nodes.size(); ni++) {
                                if (st.targets[ti].node_included[ni]) {
                                    if (st.nodes[ni].is_struct) st_in++;
                                    else fn_in++;
                                }
                            }
                            fprintf(df, "  target[%zu] '%s': %d src files, %d total files, %d structs, %d funcs\n",
                                    ti, st.targets[ti].name.c_str(),
                                    st.targets[ti].source_file_count, files_in, st_in, fn_in);
                        }
                        fclose(df);
                        printf("viewer: dumped state to %s\n", out_txt.c_str());
                    }
                } else if (cmd == "open_dialog") {
                    std::string init_p; iss >> init_p;
                    viewer_request_open_dialog(st, init_p);
                } else if (cmd == "open_dialog_type") {
                    std::string txt;
                    std::getline(iss, txt);
                    if (!txt.empty() && txt[0] == ' ') txt.erase(0, 1);
                    snprintf(st.open_dialog_buf, sizeof(st.open_dialog_buf), "%s", txt.c_str());
                    st.open_dialog_dropdown = true;
                    st.open_dialog_refocus = true;
                } else if (cmd == "dump_prof") {
                    std::string tag; iss >> tag;
                    McProfiler::get().dump(stdout, tag.empty() ? "script" : tag.c_str());
                } else if (cmd == "prof_hud") {
                    int v = 1; iss >> v;
                    McProfiler::get().show_hud = (v != 0);
                } else if (cmd == "resize") {
                    int rw = 1280, rh = 720; iss >> rw >> rh;
                    if (rw >= 640 && rh >= 420) SDL_SetWindowSize(window, rw, rh);
                } else if (cmd == "sdf") {
                    int v = 1; iss >> v;
                    st.use_sdf_rects = (v != 0);
                } else if (cmd == "quit") {
                    running = false;
                }
            } else {
                running = false;
            }
        }

        if (ev_count > 0 || st.cam.easing || st.bg_indexing || st.git_history.loading ||
            (st.timeline.open && (st.timeline.playing || st.timeline.animating || st.timeline.node_deltas_loading))) {
            idle_frames = 0;
        } else {
            idle_frames++;
        }
        { MC_PROF_SCOPE("sdl_gl_swap"); SDL_GL_SwapWindow(window); }
        if (bench.csv && !bench.advance(st, McProfiler::get())) {
            fprintf(stderr, "bench_views failed at frame %d\n", bench.frame);
            exit_code = 1;
            running = false;
        }
    }
    if (spikes) fclose(spikes);
    if (bench.csv) { fclose(bench.csv); exit_code = 1; }

    work_pool_shutdown(work_pool);
    viewer_stop_git_history();
    sdf_renderer_shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DeleteContext(gl_ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    core_free(&st.idx);
    mc_prof_shutdown();
    return exit_code;
}
