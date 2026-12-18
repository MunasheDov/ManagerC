/*
 * Prospero-style Open File / Project modal (adapted from Prospero's pathpick.cpp
 * and ui.cpp drawpathask/pathbefore/pathafter, itself inspired by raddbg's file
 * pickers) plus persistent Recent Projects history.
 */
#include "viewer_state.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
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
#endif

namespace fs = std::filesystem;

static constexpr int PICK_ROWS = 10;
static constexpr size_t MAX_DIR_ENTRIES = 4096;
static constexpr size_t MAX_RECENTS = 16;

/* ---------- App config dir, Recent projects, and persistent state.ini ---------- */

std::string viewer_config_dir() {
    if (const char *ov = std::getenv("MANAGERC_CONFIG_DIR")) {
        if (ov[0]) return std::string(ov);
    }
#ifdef _WIN32
    const char *appdata = std::getenv("LOCALAPPDATA");
    if (appdata && appdata[0]) return (fs::path(appdata) / "managerc").string();
    const char *profile = std::getenv("USERPROFILE");
    if (profile && profile[0]) return (fs::path(profile) / ".config" / "managerc").string();
#endif
    const char *xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0]) return (fs::path(xdg) / "managerc").string();
    const char *home = std::getenv("HOME");
    if (home && home[0]) return (fs::path(home) / ".config" / "managerc").string();
    return ".managerc_config";
}

static fs::path recents_file_path() {
    return fs::path(viewer_config_dir()) / "recent.txt";
}

static fs::path state_file_path() {
    return fs::path(viewer_config_dir()) / "state.ini";
}

void viewer_load_recents(ViewerState &st) {
    st.recent_paths.clear();
    fs::path p = recents_file_path();
    McMappedFile mf;
    if (!mc_mmap_open(p.string().c_str(), &mf)) return;
    const char *cur = mf.data;
    const char *end = mf.data + mf.size;
    const char *lp = nullptr;
    uint32_t llen = 0;
    while (mc_next_line(&cur, end, &lp, &llen)) {
        if (llen == 0) continue;
        std::string line(lp, llen);
        if (std::find(st.recent_paths.begin(), st.recent_paths.end(), line) == st.recent_paths.end()) {
            st.recent_paths.push_back(std::move(line));
            if (st.recent_paths.size() >= MAX_RECENTS) break;
        }
    }
    mc_mmap_close(&mf);
}

void viewer_save_recents(const ViewerState &st) {
    fs::path p = recents_file_path();
    std::error_code ec;
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::trunc);
    if (!out.is_open()) return;
    for (const auto &item : st.recent_paths) {
        out << item << "\n";
    }
}

void viewer_add_recent(ViewerState &st, const std::string &path) {
    if (path.empty()) return;
    std::error_code ec;
    fs::path cp = fs::weakly_canonical(fs::path(path), ec);
    std::string norm = ec ? path : cp.string();
    /* Remove trailing slash except for root "/" or Windows drive root "C:\" / "C:/" */
    while (norm.size() > 1 && (norm.back() == '/' || norm.back() == '\\')) {
        if (norm.size() == 3 && viewer_is_drive_prefix(norm)) break;
        norm.pop_back();
    }

    st.recent_paths.erase(
        std::remove(st.recent_paths.begin(), st.recent_paths.end(), norm),
        st.recent_paths.end());
    st.recent_paths.insert(st.recent_paths.begin(), norm);
    if (st.recent_paths.size() > MAX_RECENTS) st.recent_paths.resize(MAX_RECENTS);
    st.last_project = norm;
    viewer_save_recents(st);
    viewer_save_app_state(st);
}

void viewer_remove_recent(ViewerState &st, size_t idx) {
    if (idx >= st.recent_paths.size()) return;
    bool was_last = (st.recent_paths[idx] == st.last_project);
    st.recent_paths.erase(st.recent_paths.begin() + (ptrdiff_t)idx);
    if (was_last) {
        st.last_project = st.recent_paths.empty() ? std::string() : st.recent_paths[0];
        viewer_save_app_state(st);
    }
    viewer_save_recents(st);
}

void viewer_load_app_state(ViewerState &st) {
    fs::path p = state_file_path();
    McMappedFile mf;
    if (!mc_mmap_open(p.string().c_str(), &mf)) return;
    const char *cur = mf.data;
    const char *end = mf.data + mf.size;
    const char *lp = nullptr;
    uint32_t llen = 0;
    while (mc_next_line(&cur, end, &lp, &llen)) {
        if (llen == 0) continue;
        std::string line(lp, llen);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);
        if (key == "last_project") {
            st.last_project = val;
        } else if (key == "ui_font_scale") {
            float v = (float)std::atof(val.c_str());
            if (v >= 0.75f && v <= 2.00f) st.ui_font_scale = v;
        } else if (key == "inspector_w_dip") {
            float v = (float)std::atof(val.c_str());
            if (v >= 0.0f && v <= 2400.0f) st.inspector_w_dip = v;
        } else if (key == "use_sdf_rects") {
            st.use_sdf_rects = (std::atoi(val.c_str()) != 0);
        } else if (key == "show_file_edges") {
            st.show_file_edges = (std::atoi(val.c_str()) != 0);
        } else if (key == "show_hover_edges") {
            st.show_hover_edges = (std::atoi(val.c_str()) != 0);
        } else if (key == "buoyancy_by_heat") {
            st.buoyancy_by_heat = (std::atoi(val.c_str()) != 0);
        } else if (key == "view_mode") {
            int vm = std::atoi(val.c_str());
            if (vm >= 0 && vm <= (int)ViewMode::Buoyancy) st.view_mode = (ViewMode)vm;
        }
    }
    mc_mmap_close(&mf);
}

void viewer_save_app_state(const ViewerState &st) {
    fs::path p = state_file_path();
    std::error_code ec;
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    fs::path tmp = p;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        if (!out.is_open()) return;
        out << "last_project=" << st.last_project << "\n";
        out << "ui_font_scale=" << st.ui_font_scale << "\n";
        out << "inspector_w_dip=" << st.inspector_w_dip << "\n";
        out << "use_sdf_rects=" << (st.use_sdf_rects ? 1 : 0) << "\n";
        out << "show_file_edges=" << (st.show_file_edges ? 1 : 0) << "\n";
        out << "show_hover_edges=" << (st.show_hover_edges ? 1 : 0) << "\n";
        out << "buoyancy_by_heat=" << (st.buoyancy_by_heat ? 1 : 0) << "\n";
        out << "view_mode=" << (int)st.view_mode << "\n";
        out.flush();
        if (!out.good()) return;
    }
#ifdef _WIN32
    MoveFileExA(tmp.string().c_str(), p.string().c_str(), MOVEFILE_REPLACE_EXISTING);
#else
    fs::rename(tmp, p, ec);
    if (ec) {
        fs::remove(p, ec);
        fs::rename(tmp, p, ec);
    }
#endif
}

/* ---------- Prospero pathpick.cpp logic ---------- */

struct PathQuery {
    std::string dir;     /* folder, including trailing '/' or '\' */
    std::string filter;  /* remainder after last separator */
};

static char preferred_sep_for(const std::string &s) {
#ifdef _WIN32
    if (s.find('/') != std::string::npos && s.find('\\') == std::string::npos) return '/';
    return '\\';
#else
    (void)s;
    return '/';
#endif
}

static std::string user_home_dir() {
#ifdef _WIN32
    const char *up = std::getenv("USERPROFILE");
    if (up && up[0]) return std::string(up);
    const char *hd = std::getenv("HOMEDRIVE");
    const char *hp = std::getenv("HOMEPATH");
    if (hd && hd[0] && hp && hp[0]) return std::string(hd) + std::string(hp);
#endif
    const char *home = std::getenv("HOME");
    if (home && home[0]) return std::string(home);
    return "";
}

static PathQuery pathquery(const std::string &text) {
    PathQuery q;
    size_t sl = text.find_last_of("/\\");
    if (sl == std::string::npos) {
#ifdef _WIN32
        if (viewer_is_drive_prefix(text) && text.size() == 2) {
            q.dir = text + "\\";
            return q;
        }
#endif
        q.filter = text;
    } else {
        q.dir = text.substr(0, sl + 1);
        q.filter = text.substr(sl + 1);
    }
    return q;
}

static bool pathlistable(const std::string &dir) {
    if (dir.empty()) return false;
    if (viewer_is_abs_path(dir)) return true;
    return dir.size() >= 2 && dir[0] == '~' && (dir[1] == '/' || dir[1] == '\\');
}

static std::string expand_home_path(const std::string &p) {
    if (p.empty() || p[0] != '~') return p;
    if (p.size() > 1 && p[1] != '/' && p[1] != '\\') return p;
    std::string home = user_home_dir();
    if (home.empty()) return p;
    return home + p.substr(1);
}

static std::string trim_spaces(const std::string &s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

static std::vector<std::string> split_filter_parts(const std::string &filter) {
    std::vector<std::string> parts;
    size_t i = 0;
    while (i < filter.size()) {
        while (i < filter.size() && filter[i] == ' ') i++;
        size_t j = i;
        while (j < filter.size() && filter[j] != ' ') j++;
        if (j > i) parts.push_back(filter.substr(i, j - i));
        i = j;
    }
    return parts;
}

static int find_fold(const std::string &hay, const std::string &needle) {
    if (needle.empty()) return 0;
    if (needle.size() > hay.size()) return -1;
    for (size_t i = 0; i + needle.size() <= hay.size(); i++) {
        bool ok = true;
        for (size_t k = 0; k < needle.size(); k++) {
            if (std::tolower((unsigned char)hay[i + k]) != std::tolower((unsigned char)needle[k])) {
                ok = false;
                break;
            }
        }
        if (ok) return (int)i;
    }
    return -1;
}

static bool equal_fold(const std::string &a, const std::string &b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) {
        if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
    }
    return true;
}

enum PathRank : int {
    PRANK_EXACT = 0,
    PRANK_PREFIX = 1,
    PRANK_OTHER = 2
};

static int pathrank(const std::string &name, const std::string &filter) {
    std::vector<std::string> parts = split_filter_parts(filter);
    std::string first = parts.empty() ? "" : parts[0];
    /* Dot entries show only to a filter that begins with a dot */
    if (!name.empty() && name[0] == '.' && (first.empty() || first[0] != '.')) {
        return -1;
    }
    for (const auto &p : parts) {
        if (find_fold(name, p) < 0) return -1;
    }
    std::string whole = trim_spaces(filter);
    if (!whole.empty() && equal_fold(name, whole)) return PRANK_EXACT;
    if (!first.empty() && name.size() >= first.size() && equal_fold(name.substr(0, first.size()), first))
        return PRANK_PREFIX;
    return PRANK_OTHER;
}

struct PathPick {
    std::string name;
    bool is_dir = false;
    int rank = PRANK_OTHER;
};

static bool pickless(const PathPick &a, const PathPick &b) {
    if (a.rank != b.rank) return a.rank < b.rank;
    if (a.is_dir != b.is_dir) return a.is_dir;
    size_t n = std::min(a.name.size(), b.name.size());
    for (size_t i = 0; i < n; i++) {
        unsigned char x = (unsigned char)std::tolower((unsigned char)a.name[i]);
        unsigned char y = (unsigned char)std::tolower((unsigned char)b.name[i]);
        if (x != y) return x < y;
    }
    if (a.name.size() != b.name.size()) return a.name.size() < b.name.size();
    return a.name < b.name;
}

static std::vector<PathPick> pathpicks(const std::vector<ViewerState::PathEntry> &ents,
                                       const std::string &filter) {
    std::vector<PathPick> out;
    out.reserve(ents.size());
    for (const auto &e : ents) {
        int r = pathrank(e.name, filter);
        if (r >= 0) out.push_back({e.name, e.is_dir, r});
    }
    std::sort(out.begin(), out.end(), pickless);
    return out;
}

static std::vector<uint8_t> pathmarks(const std::string &name, const std::string &filter) {
    std::vector<uint8_t> m(name.size(), 0);
    for (const auto &p : split_filter_parts(filter)) {
        int at = find_fold(name, p);
        if (at >= 0) {
            for (size_t i = 0; i < p.size() && (size_t)at + i < m.size(); i++)
                m[(size_t)at + i] = 1;
        }
    }
    return m;
}

static std::string pathaccept(const PathQuery &q, const PathPick &p) {
    std::string r = q.dir + p.name;
    if (p.is_dir && !q.dir.empty()) r.push_back(preferred_sep_for(q.dir));
    return r;
}

/* ---------- Cached directory listing ---------- */

static void refresh_dir_cache(ViewerState &st, const std::string &dir_raw) {
    std::string dir_exp = expand_home_path(dir_raw);
    if (dir_exp == st.open_dialog_cached_dir) return;
    st.open_dialog_cached_dir = dir_exp;
    st.open_dialog_cached_ents.clear();
    st.open_dialog_cached_err.clear();
    st.open_dialog_cached_more = false;

    std::error_code ec;
    if (!fs::exists(dir_exp, ec)) {
        st.open_dialog_cached_err = "Folder does not exist";
        return;
    }
    if (!fs::is_directory(dir_exp, ec)) {
        st.open_dialog_cached_err = "Not a folder";
        return;
    }
    auto it = fs::directory_iterator(dir_exp, fs::directory_options::skip_permission_denied, ec);
    if (ec) {
        st.open_dialog_cached_err = ec.message();
        return;
    }
    for (; it != fs::directory_iterator(); it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        std::string name = it->path().filename().string();
        if (name.empty()) continue;
        std::error_code sec;
        bool is_d = it->is_directory(sec);
        st.open_dialog_cached_ents.push_back({std::move(name), is_d});
        if (st.open_dialog_cached_ents.size() >= MAX_DIR_ENTRIES) {
            st.open_dialog_cached_more = true;
            break;
        }
    }
}

/* ---------- Prospero ui.cpp pathbefore / pathcb / pathafter / drawpathask ---------- */

struct PathCb {
    ViewerState *st = nullptr;
    PathQuery q;
    std::vector<PathPick> picks;
    bool accepted = false;
    bool again = false;
};

struct PathField {
    PathCb cb;
    ImGuiID id = 0;
    ImGuiInputTextFlags flags = 0;
    bool visible = false;
    bool enter = false;
};

static int pathcb(ImGuiInputTextCallbackData *d) {
    PathCb *c = (PathCb *)d->UserData;
    ViewerState *st = c->st;
    int n = (int)c->picks.size();
    if (d->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
        bool up = (d->EventKey == ImGuiKey_UpArrow);
        if (n > 0) {
            if (st->open_dialog_sel < 0 || !st->open_dialog_dropdown)
                st->open_dialog_sel = up ? (n - 1) : 0;
            else
                st->open_dialog_sel = (st->open_dialog_sel + (up ? (n - 1) : 1)) % n;
        }
        st->open_dialog_dropdown = true;
    } else if (d->EventFlag == ImGuiInputTextFlags_CallbackCompletion && n > 0) {
        int idx = (st->open_dialog_sel >= 0 && st->open_dialog_sel < n) ? st->open_dialog_sel : 0;
        std::string t = pathaccept(c->q, c->picks[idx]);
        if ((int)t.size() < d->BufSize) {
            d->DeleteChars(0, d->BufTextLen);
            d->InsertChars(0, t.c_str(), t.c_str() + t.size());
            c->accepted = true;
            c->again = c->picks[idx].is_dir;
        }
    }
    return 0;
}

static void pathput(PathField &f, ViewerState &st, const PathPick &p) {
    std::string t = pathaccept(f.cb.q, p);
    if (t.size() < sizeof(st.open_dialog_buf)) {
        snprintf(st.open_dialog_buf, sizeof(st.open_dialog_buf), "%s", t.c_str());
        ImGuiInputTextState *ist = ImGui::GetInputTextState(f.id);
        if (ist && ImGui::GetActiveID() == f.id) {
            ist->ReloadUserBufAndMoveToEnd();
        }
    }
}

static bool modal_enter_pressed() {
    return ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
}

static fs::path strip_trailing_seps(const fs::path &p) {
    fs::path cur = p;
    while (cur.has_relative_path() && cur.filename().empty()) {
        fs::path up = cur.parent_path();
        if (up == cur) break;
        cur = up;
    }
    return cur;
}

void viewer_request_open_dialog(ViewerState &st, const std::string &initial_path) {
    /* Reentrant guard: pressing Ctrl+O while already open shouldn't queue a ghost reopen. */
    if (st.open_dialog_shown && initial_path.empty()) {
        return;
    }
    st.open_dialog_req = true;
    st.open_dialog_err.clear();
    st.open_dialog_dropdown = false;
    st.open_dialog_refocus = false;
    st.open_dialog_sel = -1;
    st.open_dialog_top = 0;
    st.open_dialog_atend = true;
    st.open_dialog_cached_dir.clear(); /* force fresh directory listing */

    std::string seed = initial_path;
    if (seed.empty()) {
        /* Start at the PARENT folder of the open project so reopening Open...
           shows sibling projects and never digs deeper into the open repo. */
        std::string active_ref = !st.project_dir.empty() ? st.project_dir : st.index_path;
        if (!active_ref.empty()) {
            std::error_code ec;
            fs::path p = fs::weakly_canonical(fs::path(active_ref), ec);
            if (ec) p = fs::path(active_ref);
            fs::path proj_dir = fs::is_directory(p, ec) ? p : p.parent_path();
            proj_dir = strip_trailing_seps(proj_dir);
            fs::path parent = proj_dir.parent_path();
            fs::path chosen = (!parent.empty() && parent != proj_dir) ? parent : proj_dir;
            if (!chosen.empty()) seed = chosen.string();
        }
        if (seed.empty()) {
            std::error_code ec;
            fs::path cwd = fs::current_path(ec);
#ifdef _WIN32
            seed = ec ? "C:\\" : cwd.string();
#else
            seed = ec ? "/" : cwd.string();
#endif
        }
    }
    std::error_code dir_ec;
    if (!seed.empty() && seed.back() != '/' && seed.back() != '\\' &&
        fs::is_directory(expand_home_path(seed), dir_ec)) {
        seed.push_back(preferred_sep_for(seed));
    }
    snprintf(st.open_dialog_buf, sizeof(st.open_dialog_buf), "%s", seed.c_str());
}

static bool validate_and_submit_path(ViewerState &st, const std::string &raw) {
    std::string t = trim_spaces(raw);
    /* Strip surrounding quotes (e.g. Windows Explorer "Copy as path") */
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') {
        t = trim_spaces(t.substr(1, t.size() - 2));
    }
    if (t.empty()) {
        st.open_dialog_err = "Type a project folder or .mcidx index path";
        return false;
    }
    std::string exp = expand_home_path(t);
    std::error_code ec;
    if (!viewer_is_abs_path(exp)) {
        fs::path abs_p = fs::absolute(fs::path(exp), ec);
        if (!ec && fs::exists(abs_p, ec)) {
            exp = abs_p.string();
        } else {
#ifdef _WIN32
            st.open_dialog_err = "Path not found (try C:\\Projects\\repo or ~/repo)";
#else
            st.open_dialog_err = "Type an absolute path (starting with / or ~/)";
#endif
            return false;
        }
    }
#ifdef _WIN32
    if (exp.size() == 2 && viewer_is_drive_prefix(exp)) exp.push_back('\\');
#endif
    if (!fs::exists(exp, ec)) {
        st.open_dialog_err = "No such file or directory";
        return false;
    }
    if (fs::is_directory(exp, ec)) {
        st.pending_open_path = exp;
        st.open_dialog_err.clear();
        return true;
    }
    if (fs::is_regular_file(exp, ec)) {
        std::string ext = fs::path(exp).extension().string();
        if (equal_fold(ext, ".mcidx")) {
            st.pending_open_path = exp;
            st.open_dialog_err.clear();
            return true;
        }
        st.open_dialog_err = "Select a project directory or a .mcidx index file";
        return false;
    }
    st.open_dialog_err = "Path is not a directory or regular file";
    return false;
}

void viewer_draw_open_dialog(ViewerState &st) {
    st.open_dialog_shown = false;
    const char *popup_id = "Open Project or Index###openfile";

    bool other = ImGui::IsPopupOpen((ImGuiID)0, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (st.open_dialog_req && !other) {
        st.open_dialog_req = false;
        ImGui::OpenPopup(popup_id);
    }

    float us = viewer_ui_scale(st);
    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImVec2 center = vp->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.35f));

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 5.0f * us);
    bool modal_open = ImGui::BeginPopupModal(popup_id, nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::PopStyleVar();
    if (!modal_open) {
        return;
    }
    st.open_dialog_shown = true;

    bool enter = modal_enter_pressed();

    ImGui::TextUnformatted("Which project directory or .mcidx index?");

#ifdef _WIN32
    {
        auto jump_to = [&](const std::string &dest) {
            snprintf(st.open_dialog_buf, sizeof(st.open_dialog_buf), "%s", dest.c_str());
            st.open_dialog_dropdown = true;
            st.open_dialog_sel = -1;
            st.open_dialog_top = 0;
            st.open_dialog_refocus = true;
            st.open_dialog_err.clear();
        };
        std::string home = user_home_dir();
        bool any_btn = false;
        if (!home.empty()) {
            if (home.back() != '\\' && home.back() != '/') home.push_back('\\');
            if (ImGui::SmallButton("Home")) jump_to(home);
            any_btn = true;
        }
        DWORD drives = GetLogicalDrives();
        for (int d = 0; d < 26; d++) {
            if (!(drives & (1u << d))) continue;
            char dlbl[4] = { (char)('A' + d), ':', '\\', '\0' };
            if (any_btn) ImGui::SameLine();
            if (ImGui::SmallButton(dlbl)) jump_to(dlbl);
            any_btn = true;
        }
    }
#endif

    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(std::min(560.0f * us, std::max(260.0f, vp->Size.x - 48.0f * us)));

    /* pathbefore: compute query, cached listing, ranked picks, and key interception */
    PathField pf;
    pf.cb.st = &st;
    pf.id = ImGui::GetID("##cwd");
    pf.flags = ImGuiInputTextFlags_CallbackHistory;

    bool active = (ImGui::GetActiveID() == pf.id);
    if (!active && !st.open_dialog_refocus) {
        st.open_dialog_dropdown = false;
        st.open_dialog_sel = -1;
    }
    if (st.open_dialog_refocus && active) {
        if (ImGuiInputTextState *ist = ImGui::GetInputTextState(pf.id)) {
            ist->ReloadUserBufAndMoveToEnd();
        }
        st.open_dialog_refocus = false;
    } else if (st.open_dialog_refocus) {
        ImGui::ActivateItemByID(pf.id);
    }

    std::string text(st.open_dialog_buf);
    pf.cb.q = pathquery(text);
    if (active && pathlistable(pf.cb.q.dir)) {
        refresh_dir_cache(st, pf.cb.q.dir);
        pf.cb.picks = pathpicks(st.open_dialog_cached_ents, pf.cb.q.filter);
        int n = (int)pf.cb.picks.size();
        if (st.open_dialog_sel >= n) st.open_dialog_sel = -1;
        if (st.open_dialog_dropdown && n > 0) {
            pf.flags |= ImGuiInputTextFlags_CallbackCompletion;
        }
        pf.visible = st.open_dialog_dropdown && (n > 0 || !st.open_dialog_cached_err.empty());
        if (pf.visible) {
            /* Esc closes the dropdown first without closing the modal */
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                st.open_dialog_dropdown = false;
                ImGui::SetKeyOwner(ImGuiKey_Escape, ImGui::GetID("##pathkeys"),
                                   ImGuiInputFlags_LockThisFrame);
            }
            /* Enter with a highlighted pick accepts it into the field */
            if (enter && st.open_dialog_sel >= 0 && st.open_dialog_sel < n) {
                enter = false;
                pf.enter = true;
                ImGui::SetKeyOwner(ImGuiKey_Enter, ImGui::GetID("##pathkeys"),
                                   ImGuiInputFlags_LockThisFrame);
                ImGui::SetKeyOwner(ImGuiKey_KeypadEnter, ImGui::GetID("##pathkeys"),
                                   ImGuiInputFlags_LockThisFrame);
            }
        }
    }

    if (st.open_dialog_atend) {
        if (ImGuiInputTextState *ist = ImGui::GetInputTextState(pf.id)) {
            if (ImGui::GetActiveID() == pf.id) {
                st.open_dialog_atend = false;
                ist->ReloadUserBufAndMoveToEnd();
            }
        }
    }

    ImGui::InputTextWithHint("##cwd", "A path on this computer (directory or .mcidx)",
                             st.open_dialog_buf, sizeof(st.open_dialog_buf),
                             pf.flags, pathcb, &pf.cb);

    /* pathafter: apply accepted Tab/Enter pick, then render floating dropdown below field */
    if (pf.cb.accepted) {
        st.open_dialog_dropdown = pf.cb.again;
        st.open_dialog_sel = -1;
        st.open_dialog_top = 0;
        st.open_dialog_err.clear();
    } else if (ImGui::IsItemEdited()) {
        st.open_dialog_dropdown = true;
        st.open_dialog_sel = -1;
        st.open_dialog_top = 0;
        st.open_dialog_err.clear();
    }

    int n = (int)pf.cb.picks.size();
    if (pf.enter && st.open_dialog_sel >= 0 && st.open_dialog_sel < n) {
        bool entered_dir = pf.cb.picks[st.open_dialog_sel].is_dir;
        pathput(pf, st, pf.cb.picks[st.open_dialog_sel]);
        st.open_dialog_dropdown = entered_dir;
        st.open_dialog_sel = -1;
        st.open_dialog_top = 0;
        st.open_dialog_err.clear();
    }

    if (pf.visible && !pf.cb.accepted && !pf.enter) {
        if (st.open_dialog_sel >= 0 && st.open_dialog_sel < st.open_dialog_top)
            st.open_dialog_top = st.open_dialog_sel;
        if (st.open_dialog_sel >= st.open_dialog_top + PICK_ROWS)
            st.open_dialog_top = st.open_dialog_sel - PICK_ROWS + 1;
        if (st.open_dialog_top > n - PICK_ROWS) st.open_dialog_top = n - PICK_ROWS;
        if (st.open_dialog_top < 0) st.open_dialog_top = 0;

        ImVec2 r0 = ImGui::GetItemRectMin();
        ImVec2 r1 = ImGui::GetItemRectMax();
        float w = r1.x - r0.x;
        ImGui::SetNextWindowPos(ImVec2(r0.x, r1.y));
        ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0.0f), ImVec2(w, 1e6f));
        ImGuiWindowFlags fl = ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoTitleBar |
                              ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                              ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                              ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
        if (ImGui::Begin("##pathpick", nullptr, fl)) {
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
            ImDrawList *dl = ImGui::GetWindowDrawList();
            float rw = ImGui::GetContentRegionAvail().x;
            ImU32 dim_col = IM_COL32(140, 152, 172, 255);
            ImU32 mark_col = IM_COL32(105, 190, 255, 255);
            ImU32 text_col = ImGui::GetColorU32(ImGuiCol_Text);
            ImU32 marshal_col = IM_COL32(120, 225, 155, 255);

            int end = std::min(n, st.open_dialog_top + PICK_ROWS);
            for (int i = st.open_dialog_top; i < end; i++) {
                const PathPick &p = pf.cb.picks[i];
                ImVec2 at = ImGui::GetCursorScreenPos();
                ImGui::PushID(i);
                if (ImGui::Selectable("##pick", i == st.open_dialog_sel,
                                      ImGuiSelectableFlags_SelectOnClick, ImVec2(rw, 0.0f))) {
                    pathput(pf, st, p);
                    st.open_dialog_dropdown = p.is_dir;
                    st.open_dialog_sel = -1;
                    st.open_dialog_top = 0;
                    st.open_dialog_refocus = true;
                    st.open_dialog_err.clear();
                }
                ImGui::PopID();

                bool is_index = !p.is_dir && p.name.size() > 6 &&
                                p.name.compare(p.name.size() - 6, 6, ".mcidx") == 0;
                ImU32 base_col = is_index ? marshal_col : text_col;
                std::vector<uint8_t> m = pathmarks(p.name, pf.cb.q.filter);
                float x = at.x;
                for (size_t k = 0; k < p.name.size(); ) {
                    size_t j = k;
                    while (j < p.name.size() && m[j] == m[k]) j++;
                    const char *s0 = p.name.c_str() + k;
                    const char *s1 = p.name.c_str() + j;
                    dl->AddText(ImVec2(x, at.y), m[k] ? mark_col : base_col, s0, s1);
                    x += ImGui::CalcTextSize(s0, s1).x;
                    k = j;
                }
                if (p.is_dir) {
                    char sep_s[2] = { preferred_sep_for(pf.cb.q.dir), '\0' };
                    dl->AddText(ImVec2(x, at.y), dim_col, sep_s);
                }
            }
            if (n == 0 && !st.open_dialog_cached_err.empty()) {
                ImGui::TextDisabled("%s", st.open_dialog_cached_err.c_str());
            } else if (end < n || st.open_dialog_cached_more) {
                if (end < n && st.open_dialog_cached_more)
                    ImGui::TextDisabled("%d more, and more not listed", n - end);
                else if (end < n)
                    ImGui::TextDisabled("%d more", n - end);
                else
                    ImGui::TextDisabled("More not listed");
            }
            if (n > 0) {
                ImGui::TextDisabled("Tab completes; Up and Down pick");
            }
        }
        ImGui::End();
    }

    if (!st.open_dialog_err.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.96f, 0.42f, 0.38f, 1.0f));
        ImGui::TextWrapped("%s", st.open_dialog_err.c_str());
        ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    bool ok = ImGui::Button("Open", ImVec2(120.0f * us, 0.0f)) || enter;
    ImGui::SameLine();
    bool cancel = ImGui::Button("Cancel", ImVec2(120.0f * us, 0.0f)) || ImGui::Shortcut(ImGuiKey_Escape);
    if (ok) {
        if (validate_and_submit_path(st, st.open_dialog_buf)) {
            st.open_dialog_dropdown = false;
            st.open_dialog_refocus = false;
            ImGui::CloseCurrentPopup();
        }
    } else if (cancel) {
        st.open_dialog_dropdown = false;
        st.open_dialog_refocus = false;
        ImGui::CloseCurrentPopup();
    }

    /* Recent Projects / Directories list right inside the modal */
    if (!st.recent_paths.empty()) {
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::TextDisabled("Recent Projects & Indexes:");
        float list_w = std::min(560.0f * us, std::max(260.0f, vp->Size.x - 48.0f * us));
        float row_h = ImGui::GetTextLineHeightWithSpacing() + 4.0f * us;
        float list_h = std::min(180.0f * us, (float)st.recent_paths.size() * row_h + 12.0f * us);
        ImGui::BeginChild("##recent_list", ImVec2(list_w, list_h), true);
        int remove_idx = -1;
        for (size_t i = 0; i < st.recent_paths.size(); i++) {
            const std::string &rp = st.recent_paths[i];
            std::error_code ec;
            bool exists = fs::exists(rp, ec);
            bool is_dir = exists && fs::is_directory(rp, ec);
            fs::path fp(rp);
            std::string base = fp.filename().string();
            if (base.empty()) base = rp;
            std::string parent = fp.parent_path().string();

            ImGui::PushID((int)i);
            float avail_w = ImGui::GetContentRegionAvail().x;
            if (!exists) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.55f, 0.60f, 1.0f));
            char lbl[512];
            snprintf(lbl, sizeof(lbl), "%s  %s  (%s)",
                     is_dir ? "[dir]" : "[idx]", base.c_str(), parent.c_str());
            if (ImGui::Selectable(lbl, false, 0, ImVec2(avail_w - 28.0f * us, 0.0f))) {
                if (validate_and_submit_path(st, rp)) {
                    st.open_dialog_dropdown = false;
                    st.open_dialog_refocus = false;
                    ImGui::CloseCurrentPopup();
                }
            }
            if (!exists) ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", rp.c_str());
            ImGui::SameLine(avail_w - 22.0f * us);
            if (ImGui::SmallButton("x")) remove_idx = (int)i;
            ImGui::PopID();
        }
        if (remove_idx >= 0) viewer_remove_recent(st, (size_t)remove_idx);
        ImGui::EndChild();
    }

    ImGui::EndPopup();
}
