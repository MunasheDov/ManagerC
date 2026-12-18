#ifndef MANAGERC_WORK_POOL_H
#define MANAGERC_WORK_POOL_H

/*
 * src/viewer/work_pool.h — Prospero-style detached worker pool + single UI mailbox.
 *
 * Invariants:
 *  - Workers are detached pthreads (pthread_detach). The UI thread NEVER calls
 *    pthread_join() / std::thread::join() — not on Re-index, Open, view switch, or exit.
 *  - Every job carries a monotonic generation ID (gen) and a shared cancel flag
 *    that is passed directly to os_proc so stale subprocesses die immediately.
 *  - Completed jobs are pushed into a single completion queue and wake the UI via
 *    SDL_PushEvent(wakeup_event_type).
 */

#include "os_proc.h"
#include <stdint.h>

typedef void (*WorkFn)(void *job, const McCancel *cancel_flag);
typedef void (*WorkDoneFn)(void *job, int cancelled);

struct WorkPool;

WorkPool *work_pool_create(int num_threads, uint32_t sdl_wakeup_event);
void      work_pool_set_wakeup_event(WorkPool *wp, uint32_t sdl_wakeup_event);
/** Relinquish the pool. Drain completed jobs first; never use wp after this call. */
void      work_pool_shutdown(WorkPool *wp);

/* Cancel all currently queued/running jobs in a lane (e.g. lane 0 = index/layout, lane 1 = git_history, lane 2 = git_diff, lane 3 = blame). */
uint64_t  work_pool_cancel_lane(WorkPool *wp, int lane);
uint64_t  work_pool_lane_gen(WorkPool *wp, int lane);

/* Submit a job on a lane. Returns the lane's current generation ID.
   If cancel_prev != 0, cancels any earlier in-flight jobs on that lane first. */
uint64_t  work_pool_submit(WorkPool *wp, int lane, int cancel_prev,
                           WorkFn run_fn, WorkDoneFn done_fn, void *job_data);

/* Drain all completed jobs on the UI thread (calls done_fn(job_data, cancelled)). */
int       work_pool_drain_ui(WorkPool *wp);

enum WorkLane {
    WORK_LANE_INDEX   = 0, /* introspect + core_load_index + initial layout */
    WORK_LANE_LAYOUT  = 1, /* view switch / activity relayout */
    WORK_LANE_GITHIST = 2, /* git log history */
    WORK_LANE_GITDIFF = 3, /* git diff / status */
    WORK_LANE_BLAME   = 4, /* per-file git blame */
    WORK_LANE_UPDATE  = 5, /* GitHub Releases auto-updater (curl check/download) */
    WORK_LANE_COUNT   = 6
};

#endif /* MANAGERC_WORK_POOL_H */
