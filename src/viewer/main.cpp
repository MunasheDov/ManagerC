#include "viewer_state.h"
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_opengl3.h"
#include <SDL.h>
#include <SDL_opengl.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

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
    bool active = false;

    bool load(const char *path) {
        std::ifstream f(path);
        if (!f) return false;
        std::string line;
        while (std::getline(f, line)) {
            size_t s = line.find_first_not_of(" \t\r\n");
            if (s == std::string::npos || line[s] == '#') continue;
            lines.push_back(line.substr(s));
        }
        active = true;
        return true;
    }
};

static std::string shell_quote(const std::string &s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

static bool index_directory(const char *argv0, const std::string &dir_str, std::string &out_marshal) {
    fs::path dir = fs::weakly_canonical(fs::path(dir_str));
    fs::path exe_dir = fs::weakly_canonical(fs::path(argv0)).parent_path();
    fs::path introspect_bin = exe_dir / "introspect";
    if (!fs::exists(introspect_bin)) introspect_bin = "introspect";

    out_marshal = (dir / "codebase_index.marshal").string();

    /* Prefer compile_commands.json if present */
    fs::path cc_json = dir / "compile_commands.json";
    if (!fs::exists(cc_json)) cc_json = dir / "build" / "compile_commands.json";

    std::string cmd;
    if (fs::exists(cc_json)) {
        cmd = shell_quote(introspect_bin.string()) + " " + shell_quote(cc_json.string())
            + " " + shell_quote(out_marshal) + " --src-root " + shell_quote(dir.string());
    } else {
        std::vector<std::string> c_files;
        auto skip_dir = [&](const std::string &name) {
            if (name == ".git" || name == "build" || name == "bin" ||
                name == "third_party" || name == "node_modules") return true;
            if (name == "samples" && fs::is_directory(dir / "src")) return true;
            return false;
        };
        for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied);
             it != fs::recursive_directory_iterator(); ++it) {
            if (it->is_directory()) {
                if (skip_dir(it->path().filename().string())) it.disable_recursion_pending();
                continue;
            }
            if (it->is_regular_file()) {
                std::string ext = it->path().extension().string();
                if (ext == ".c" || ext == ".cpp" || ext == ".cc") {
                    c_files.push_back(it->path().string());
                }
            }
        }
        if (c_files.empty()) {
            fprintf(stderr, "viewer: no C/C++ source files found in '%s'\n", dir.c_str());
            return false;
        }
        cmd = shell_quote(introspect_bin.string()) + " --files";
        for (const auto &f : c_files) cmd += " " + shell_quote(f);
        cmd += " --out " + shell_quote(out_marshal);
        cmd += " --src-root " + shell_quote(dir.string());
        /* Auto-discover include directories (top-level subdirs + third_party subdirs) */
        std::vector<std::string> inc_dirs;
        auto add_inc = [&](const fs::path &p) {
            if (fs::is_directory(p)) inc_dirs.push_back(p.string());
        };
        add_inc(dir);
        for (const auto &ent : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied)) {
            if (!ent.is_directory()) continue;
            std::string name = ent.path().filename().string();
            if (name == ".git" || name == "build" || name == "bin" || name == "node_modules") continue;
            add_inc(ent.path());
            if (name == "third_party" || name == "src") {
                for (const auto &sub : fs::directory_iterator(ent.path(), fs::directory_options::skip_permission_denied)) {
                    if (sub.is_directory()) {
                        add_inc(sub.path());
                        if (fs::is_directory(sub.path() / "backends")) add_inc(sub.path() / "backends");
                    }
                }
            }
        }
        for (const auto &id : inc_dirs) cmd += " " + shell_quote("-I" + id);
        if (fs::is_directory("/usr/include/SDL2")) cmd += " -I/usr/include/SDL2";
    }

    printf("viewer: indexing %s ...\n", dir.c_str());
    int rc = std::system(cmd.c_str());
    if (rc != 0) {
        fprintf(stderr, "viewer: introspect failed (exit %d)\n", rc);
        return false;
    }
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
    an.edge_idx = -1;
    an.level = 1;
    snprintf(an.note, sizeof(an.note), "check prompt packing");
    st.annotations.push_back(an);
    viewer_rebuild_prompt(st);
    if (st.packed_prompt.empty()) {
        fprintf(stderr, "viewer --headless-check: FAIL (empty prompt)\n");
        return 1;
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

static bool open_project_or_index(ViewerState &st, const char *argv0, const std::string &target_path,
                                  SDL_Window *window, float canvas_w, float canvas_h,
                                  bool record_recent, std::string &out_err) {
    std::error_code ec;
    std::string index_path = target_path;
    if (fs::is_directory(target_path, ec)) {
        std::string generated;
        if (!index_directory(argv0, target_path, generated)) {
            out_err = "Failed to index directory: " + target_path;
            return false;
        }
        index_path = generated;
    }

    CodebaseIndex next_idx = {};
    char err[256] = {};
    if (!core_load_index(index_path.c_str(), &next_idx, err, sizeof(err))) {
        out_err = std::string("Failed to load '") + index_path + "': " + err;
        return false;
    }

    core_free(&st.idx);
    st.idx = next_idx;
    st.index_path = index_path;

    /* Reset transient per-codebase UI state */
    st.selected_node = -1;
    st.focused_node = -1;
    st.selected_edge = -1;
    st.selected_sid.clear();
    st.breadcrumbs.clear();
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
    st.note_buf[0] = '\0';
    st.note_field_idx = INDEX_INVALID_IDX;

    viewer_build_layout(st);
    viewer_load_pins(st, viewer_pins_path(st));
    if (canvas_w > 10.0f && canvas_h > 10.0f) {
        viewer_fit_view(st, canvas_w, canvas_h);
    }
    update_window_title(window, st);
    if (record_recent) viewer_add_recent(st, target_path);
    return true;
}

int main(int argc, char **argv) {
    const char *path = nullptr;
    const char *script_path = nullptr;
    const char *diff_path = nullptr;
    bool headless_check = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--headless-check")) headless_check = true;
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) script_path = argv[++i];
        else if (!strcmp(argv[i], "--diff") && i + 1 < argc) diff_path = argv[++i];
        else if (argv[i][0] != '-') path = argv[i];
    }

    ScriptPlayer script;
    if (script_path && !script.load(script_path)) {
        fprintf(stderr, "viewer: failed to load script '%s'\n", script_path);
        return 1;
    }

    ViewerState st;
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
        if (!open_project_or_index(st, argv[0], initial_target, nullptr, 0.0f, 0.0f,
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
        core_free(&st.idx);
        return rc;
    }

    if (diff_path && loaded_initial) viewer_load_diff(st, diff_path);

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "viewer: SDL_Init failed: %s\n", SDL_GetError());
        core_free(&st.idx);
        return 1;
    }

    const char *glsl_version = "#version 130";
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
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

    SDL_GLContext gl_ctx = SDL_GL_CreateContext(window);
    SDL_GL_MakeCurrent(window, gl_ctx);
    SDL_GL_SetSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();

    /* Bake 4 discrete crisp UI font sizes (11, 14, 18, 24px) + crisp monospace code font */
    const char *ui_fonts[] = {
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        nullptr
    };
    const char *mono_fonts[] = {
        "/usr/share/fonts/truetype/ubuntu/UbuntuMono-R.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        nullptr
    };
    const char *chosen_ui = nullptr;
    for (int i = 0; ui_fonts[i]; i++) { if (fs::exists(ui_fonts[i])) { chosen_ui = ui_fonts[i]; break; } }
    const char *chosen_mono = nullptr;
    for (int i = 0; mono_fonts[i]; i++) { if (fs::exists(mono_fonts[i])) { chosen_mono = mono_fonts[i]; break; } }

    const float sizes[4] = { 11.0f, 14.0f, 18.0f, 24.0f };
    if (chosen_ui) {
        /* Default UI font = 15px */
        io.Fonts->AddFontFromFileTTF(chosen_ui, 15.0f);
        for (int s = 0; s < 4; s++) st.fonts[s] = io.Fonts->AddFontFromFileTTF(chosen_ui, sizes[s]);
    }
    if (chosen_mono) {
        st.code_font = io.Fonts->AddFontFromFileTTF(chosen_mono, 13.5f);
    }

    ImGui_ImplSDL2_InitForOpenGL(window, gl_ctx);
    ImGui_ImplOpenGL3_Init(glsl_version);
    update_window_title(window, st);
    if (!loaded_initial) {
        viewer_request_open_dialog(st);
    }

    bool first_frame = true;
    bool running = true;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            ImGui_ImplSDL2_ProcessEvent(&ev);
            if (ev.type == SDL_QUIT) running = false;
            if (ev.type == SDL_KEYDOWN) {
                SDL_Keycode k = ev.key.keysym.sym;
                bool ctrl = (ev.key.keysym.mod & KMOD_CTRL) != 0;
                if (k == SDLK_o && ctrl) {
                    viewer_request_open_dialog(st);
                } else if (!io.WantTextInput && !st.open_dialog_shown) {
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
                        st.view_mode = ViewMode::FileTU;
                        viewer_build_layout(st);
                        int w, h; SDL_GetWindowSize(window, &w, &h);
                        viewer_fit_view(st, (float)w - 440.0f, (float)h - 60.0f);
                    } else if (k == SDLK_2) {
                        st.view_mode = ViewMode::StructPrimacy;
                        viewer_build_layout(st);
                        int w, h; SDL_GetWindowSize(window, &w, &h);
                        viewer_fit_view(st, (float)w - 440.0f, (float)h - 60.0f);
                    } else if (k == SDLK_e) st.show_all_edges = !st.show_all_edges;
                    else if (k == SDLK_SLASH) st.focus_search = true;
                    else if (k == SDLK_f) {
                        int w, h;
                        SDL_GetWindowSize(window, &w, &h);
                        viewer_fit_view(st, (float)w - 380.0f, (float)h - 60.0f);
                    } else if (k == SDLK_c && ctrl) {
                        viewer_rebuild_prompt(st);
                        if (!st.packed_prompt.empty()) {
                            int ok = (SDL_SetClipboardText(st.packed_prompt.c_str()) == 0);
                            st.status_msg = ok ? "Copied prompt to clipboard" : "Clipboard copy failed";
                            st.status_time = ImGui::GetTime();
                        }
                    }
                }
            }
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->Pos);
        ImGui::SetNextWindowSize(vp->Size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 6.0f));
        ImGui::Begin("##main", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);

        float inspector_w = 460.0f;
        float canvas_w = vp->Size.x - inspector_w - 24.0f;
        float canvas_h = vp->Size.y - 54.0f;
        if (first_frame) {
            viewer_fit_view(st, canvas_w, canvas_h);
            first_frame = false;
        }

        viewer_draw_toolbar(st, canvas_w, canvas_h);

        ImGui::BeginChild("##canvas_pane", ImVec2(canvas_w, 0), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        viewer_draw_canvas(st);
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::BeginChild("##right_pane", ImVec2(0, 0), true);
        viewer_draw_inspector(st);
        viewer_draw_prompt_tray(st);
        ImGui::EndChild();

        viewer_draw_open_dialog(st);

        ImGui::End();
        ImGui::PopStyleVar(2);

        if (!st.pending_open_path.empty()) {
            std::string req = st.pending_open_path;
            st.pending_open_path.clear();
            std::string load_err;
            if (open_project_or_index(st, argv[0], req, window, canvas_w, canvas_h, !script_path, load_err)) {
                st.status_msg = "Opened " + req;
                st.status_time = ImGui::GetTime();
            } else {
                st.status_msg = load_err;
                st.status_time = ImGui::GetTime();
                viewer_request_open_dialog(st, req);
                st.open_dialog_err = load_err;
            }
        }

        ImGui::Render();
        glViewport(0, 0, (int)io.DisplaySize.x, (int)io.DisplaySize.y);
        glClearColor(0.07f, 0.08f, 0.10f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        /* Execute one script step per frame after rendering (so screenshots capture the rendered frame) */
        if (script.active) {
            if (script.wait_frames > 0) {
                script.wait_frames--;
            } else if (script.pc < script.lines.size()) {
                std::istringstream iss(script.lines[script.pc++]);
                std::string cmd;
                iss >> cmd;
                if (cmd == "wait") {
                    int n = 1; iss >> n;
                    script.wait_frames = std::max(0, n - 1);
                } else if (cmd == "screenshot") {
                    std::string out_png; iss >> out_png;
                    int dw = (int)io.DisplaySize.x, dh = (int)io.DisplaySize.y;
                    if (save_screenshot_png(dw, dh, out_png))
                        printf("viewer: saved screenshot %s (%dx%d)\n", out_png.c_str(), dw, dh);
                    else
                        fprintf(stderr, "viewer: failed to save screenshot %s\n", out_png.c_str());
                } else if (cmd == "mode") {
                    std::string m; iss >> m;
                    st.view_mode = (m == "struct") ? ViewMode::StructPrimacy : ViewMode::FileTU;
                    viewer_build_layout(st);
                    viewer_fit_view(st, canvas_w, canvas_h);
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
                    z = std::max(0.12f, std::min(2.5f, z));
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
                                st.view_mode == ViewMode::FileTU ? "FileTU" : "StructPrimacy", st.cam.zoom);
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
                } else if (cmd == "quit") {
                    running = false;
                }
            } else {
                running = false;
            }
        }

        SDL_GL_SwapWindow(window);
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DeleteContext(gl_ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    core_free(&st.idx);
    return 0;
}
