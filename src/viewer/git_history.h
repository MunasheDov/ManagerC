#ifndef MANAGERC_GIT_HISTORY_H
#define MANAGERC_GIT_HISTORY_H

#include <cstdint>
#include <string>
#include <vector>

struct ViewerState;

struct GitAuthor {
    std::string name;
    std::string email;
    bool is_agent = false;
    uint32_t color_rgba = 0;         /* packed ImU32 (R,G,B,255) */
    int total_commits = 0;
    int total_lines_touched = 0;
};

struct CommitFileDelta {
    int file_idx = -1;               /* index into idx.files, or -1 if unindexed/deleted */
    std::string rel_path;
    int added = 0;
    int deleted = 0;
    char status = 'M';               /* 'A', 'M', 'D', 'R' */
};

struct CommitMeta {
    std::string hash;
    std::string short_hash;
    std::string subject;
    int64_t timestamp = 0;
    int author_idx = -1;
    int files_changed = 0;
    int lines_added = 0;
    int lines_deleted = 0;
    std::vector<CommitFileDelta> deltas;
};

struct FileHistoryStats {
    int64_t first_touch_ts = 0;
    int64_t last_touch_ts = 0;
    int commit_count = 0;
    int commits_7d = 0;
    int commits_30d = 0;
    int lines_added = 0;
    int lines_deleted = 0;
    float age_days = 9999.0f;
    float recency_score = 0.0f;      /* [0..1] exp(-age_days / tau) */
    float heat_score = 0.0f;         /* [0..1] normalized recency-weighted churn */
    float thrash_score = 0.0f;       /* [0..1] burst edits within 48h windows */
    bool is_fossil = false;          /* old (>180d) + large + high incoming fan-in */
    int dominant_author = -1;
    std::vector<std::pair<int, float>> author_shares; /* (author_idx, fraction [0..1]) */
};

struct BlameLineInfo {
    std::string short_hash;
    int author_idx = -1;
    int64_t timestamp = 0;
    std::string summary;
};

struct FileBlameCache {
    bool loaded = false;
    int64_t file_mtime = 0;
    std::vector<BlameLineInfo> lines; /* 1-based line -> lines[ln - 1] */
};

struct GitHistoryState {
    bool is_git_repo = false;
    bool is_partial_clone = false;
    bool shallow_clone = false;
    bool loading = false;
    bool ready = false;
    int  max_commits = 500;
    float tau_days = 30.0f;          /* exponential decay window: 7, 30, 90, 365 */
    int64_t now_ts = 0;
    double last_load_ms = 0.0;
    std::string git_root;
    std::vector<GitAuthor> authors;
    std::vector<CommitMeta> commits; /* newest first (index 0 = HEAD) */
    std::vector<FileHistoryStats> file_stats; /* indexed by idx.file_count */
    std::vector<FileBlameCache> file_blame;   /* lazily populated per file_idx */
    int fossil_count = 0;
    int thrash_count = 0;
};

/* Async git log --numstat loader */
void viewer_start_git_history(ViewerState &st, int max_commits = 500);
void viewer_poll_git_history(ViewerState &st);
void viewer_stop_git_history();

/* Recompute recency/heat/fossil scores when tau_days changes (O(F + C), <1ms) */
void viewer_recompute_history_metrics(ViewerState &st);

/* Compute time-sliced FileHistoryStats as of commits[cursor] (commits[cursor..N-1]) */
void viewer_compute_timeline_stats(const ViewerState &st, int cursor, std::vector<FileHistoryStats> &out_stats);

/* Per-file lazy git blame --porcelain loader (Phase 4) */
const FileBlameCache *viewer_get_file_blame(ViewerState &st, uint32_t file_idx);

/* Async per-commit / commit-range hunk diff mapped to inner GraphNodes */
void viewer_request_timeline_node_diff(ViewerState &st);
void viewer_stop_timeline_node_diff();

/* Color ramps (return ImU32-compatible ABGR packed uint32_t) */
uint32_t viewer_heat_fill_col(float heat, int alpha);
uint32_t viewer_heat_border_col(float heat, int alpha);
uint32_t viewer_age_fill_col(float recency, int alpha);
uint32_t viewer_age_border_col(float recency, int alpha);
uint32_t viewer_author_fill_col(int author_idx, const GitHistoryState &gh, int alpha);
uint32_t viewer_author_border_col(int author_idx, const GitHistoryState &gh, int alpha);
void viewer_format_age(float age_days, char *out, size_t cap);

#endif /* MANAGERC_GIT_HISTORY_H */
