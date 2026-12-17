/*
 * src/viewer/work_pool.cpp — Detached worker pool + single UI completion mailbox.
 */
#include "work_pool.h"
#include "mc_prof.h"

#include <SDL.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

struct WorkItem {
    int        lane;
    uint64_t   gen;
    WorkFn     run_fn;
    WorkDoneFn done_fn;
    void      *job_data;
    int        cancelled;
    McCancel cancel_flag;
    WorkItem  *next;
};

struct WorkPool {
    pthread_mutex_t mu;
    pthread_cond_t  cv;
    int             stopping;
    int             workers; /* Last detached worker retires a drained pool. */
    uint32_t        sdl_wakeup_event;

    uint64_t        lane_gen[WORK_LANE_COUNT];
    McCancel *active_cancel[WORK_LANE_COUNT]; /* latest cancel flag per lane */

    WorkItem       *q_head;
    WorkItem       *q_tail;

    WorkItem       *done_head;
    WorkItem       *done_tail;
};

struct WorkerArg {
    WorkPool *wp;
    int       worker_idx;
};

static void *worker_thread_main(void *arg) {
    WorkerArg *wa = (WorkerArg *)arg;
    WorkPool *wp = wa->wp;
    int idx = wa->worker_idx;
    free(wa);

    char tname[32];
    snprintf(tname, sizeof(tname), "WorkPool-%d", idx);
    mc_prof_thread_name(tname);

    for (;;) {
        WorkItem *it = nullptr;
        pthread_mutex_lock(&wp->mu);
        while (!wp->stopping && !wp->q_head) {
            pthread_cond_wait(&wp->cv, &wp->mu);
        }
        if (wp->stopping) {
            bool retire = --wp->workers == 0 && !wp->q_head && !wp->done_head;
            pthread_mutex_unlock(&wp->mu);
            if (retire) {
                pthread_cond_destroy(&wp->cv);
                pthread_mutex_destroy(&wp->mu);
                free(wp);
            }
            break;
        }
        it = wp->q_head;
        wp->q_head = it->next;
        if (!wp->q_head) wp->q_tail = nullptr;
        it->next = nullptr;
        int stale = (it->gen != wp->lane_gen[it->lane]) || mc_cancelled(&it->cancel_flag);
        pthread_mutex_unlock(&wp->mu);

        if (!stale && it->run_fn) {
            it->run_fn(it->job_data, &it->cancel_flag);
        }

        pthread_mutex_lock(&wp->mu);
        it->cancelled = (it->gen != wp->lane_gen[it->lane]) || mc_cancelled(&it->cancel_flag) || wp->stopping;
        if (wp->done_tail) wp->done_tail->next = it;
        else               wp->done_head = it;
        wp->done_tail = it;
        uint32_t ev_type = wp->sdl_wakeup_event;
        pthread_mutex_unlock(&wp->mu);

        if (ev_type != 0 && ev_type != (uint32_t)-1) {
            SDL_Event ev;
            memset(&ev, 0, sizeof(ev));
            ev.type = ev_type;
            SDL_PushEvent(&ev);
        }
    }
    mc_prof_flush();
    return nullptr;
}

WorkPool *work_pool_create(int num_threads, uint32_t sdl_wakeup_event) {
    if (num_threads < 1) num_threads = 2;
    if (num_threads > 8) num_threads = 8;
    WorkPool *wp = (WorkPool *)calloc(1, sizeof(WorkPool));
    if (!wp) return nullptr;
    pthread_mutex_init(&wp->mu, nullptr);
    pthread_cond_init(&wp->cv, nullptr);
    wp->sdl_wakeup_event = sdl_wakeup_event;
    for (int i = 0; i < WORK_LANE_COUNT; i++) {
        wp->lane_gen[i] = 1;
        wp->active_cancel[i] = nullptr;
    }

    for (int i = 0; i < num_threads; i++) {
        WorkerArg *wa = (WorkerArg *)malloc(sizeof(WorkerArg));
        wa->wp = wp;
        wa->worker_idx = i;
        pthread_t th;
        if (pthread_create(&th, nullptr, worker_thread_main, wa) == 0) {
            wp->workers++;
            pthread_detach(th);
        } else {
            free(wa);
        }
    }
    return wp;
}

void work_pool_set_wakeup_event(WorkPool *wp, uint32_t sdl_wakeup_event) {
    if (!wp) return;
    pthread_mutex_lock(&wp->mu);
    wp->sdl_wakeup_event = sdl_wakeup_event;
    pthread_mutex_unlock(&wp->mu);
}

void work_pool_shutdown(WorkPool *wp) {
    if (!wp) return;
    pthread_mutex_lock(&wp->mu);
    wp->stopping = 1;
    for (int i = 0; i < WORK_LANE_COUNT; i++) {
        wp->lane_gen[i]++;
        if (wp->active_cancel[i]) mc_cancel_set(wp->active_cancel[i], 1);
    }
    pthread_cond_broadcast(&wp->cv);
    pthread_mutex_unlock(&wp->mu);
    /* Intentionally never join detached workers: process exit reaps OS threads immediately. */
}

uint64_t work_pool_cancel_lane(WorkPool *wp, int lane) {
    if (!wp || lane < 0 || lane >= WORK_LANE_COUNT) return 0;
    pthread_mutex_lock(&wp->mu);
    wp->lane_gen[lane]++;
    if (wp->active_cancel[lane]) {
        mc_cancel_set(wp->active_cancel[lane], 1);
        wp->active_cancel[lane] = nullptr;
    }
    uint64_t g = wp->lane_gen[lane];
    pthread_mutex_unlock(&wp->mu);
    return g;
}

uint64_t work_pool_lane_gen(WorkPool *wp, int lane) {
    if (!wp || lane < 0 || lane >= WORK_LANE_COUNT) return 0;
    pthread_mutex_lock(&wp->mu);
    uint64_t g = wp->lane_gen[lane];
    pthread_mutex_unlock(&wp->mu);
    return g;
}

uint64_t work_pool_submit(WorkPool *wp, int lane, int cancel_prev,
                          WorkFn run_fn, WorkDoneFn done_fn, void *job_data) {
    if (!wp || lane < 0 || lane >= WORK_LANE_COUNT) return 0;
    WorkItem *it = (WorkItem *)calloc(1, sizeof(WorkItem));
    it->lane = lane;
    it->run_fn = run_fn;
    it->done_fn = done_fn;
    it->job_data = job_data;

    pthread_mutex_lock(&wp->mu);
    if (cancel_prev) {
        wp->lane_gen[lane]++;
        if (wp->active_cancel[lane]) {
            mc_cancel_set(wp->active_cancel[lane], 1);
        }
    }
    wp->active_cancel[lane] = &it->cancel_flag;
    it->gen = wp->lane_gen[lane];
    if (wp->q_tail) wp->q_tail->next = it;
    else            wp->q_head = it;
    wp->q_tail = it;
    uint64_t g = it->gen;
    pthread_cond_signal(&wp->cv);
    pthread_mutex_unlock(&wp->mu);
    return g;
}

int work_pool_drain_ui(WorkPool *wp) {
    if (!wp) return 0;
    WorkItem *batch = nullptr;
    pthread_mutex_lock(&wp->mu);
    batch = wp->done_head;
    wp->done_head = nullptr;
    wp->done_tail = nullptr;
    pthread_mutex_unlock(&wp->mu);

    int count = 0;
    while (batch) {
        WorkItem *it = batch;
        batch = it->next;

        /* Clear active_cancel pointer if it still points to this completed item. */
        pthread_mutex_lock(&wp->mu);
        if (wp->active_cancel[it->lane] == &it->cancel_flag) {
            wp->active_cancel[it->lane] = nullptr;
        }
        int stale = it->cancelled || (it->gen != wp->lane_gen[it->lane]);
        pthread_mutex_unlock(&wp->mu);

        if (it->done_fn) it->done_fn(it->job_data, stale);
        free(it);
        count++;
    }
    return count;
}
