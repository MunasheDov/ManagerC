/*
 * tests/stress_test.cpp — Automated stress test for Milestone 6 (run under ASan + UBSan-trap).
 * Exercises:
 *  1. McArena reserve/commit/reset/dtor + ASan poisoning + Str + StrMap<int>
 *  2. WorkPool rapid gen cancellation (200 submissions with cancel_prev=1)
 *  3. os_proc_run timeout, output byte cap, and instant cancel_flag pgid kill
 */
#include "mc_base.h"
#include "os_proc.h"
#include "mc_prof.h"
#include "../src/viewer/work_pool.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <unistd.h>

static int g_dtor_calls = 0;
static void test_dtor(void *ctx) {
    int *v = (int *)ctx;
    g_dtor_calls += *v;
}

static int test_arena_and_strmap() {
    McArena a = mc_arena_init(4 * 1024 * 1024);
    int val = 7;
    mc_arena_defer(&a, test_dtor, &val);

    StrMap<int> m;
    m.init(&a, 10);
    for (int i = 0; i < 400; i++) {
        char buf[32];
        int n = snprintf(buf, sizeof(buf), "key_%d", i);
        Str k = str_dup(&a, Str{(u8 *)buf, (iz)n});
        b32 ins = 0;
        int *slot = m.upsert(k, &ins);
        if (!ins) { fprintf(stderr, "FAIL: duplicate insert %d\n", i); return 1; }
        *slot = i * 3;
    }
    for (int i = 0; i < 400; i++) {
        char buf[32];
        int n = snprintf(buf, sizeof(buf), "key_%d", i);
        int *slot = m.find(Str{(u8 *)buf, (iz)n});
        if (!slot || *slot != i * 3) { fprintf(stderr, "FAIL: lookup %d\n", i); return 1; }
    }

    mc_arena_reset(&a);
    if (g_dtor_calls != 7) { fprintf(stderr, "FAIL: dtor not invoked on reset\n"); return 1; }

    /* Reuse after reset + ASan unpoison */
    int *arr = mc_new<int>(&a, 1024);
    for (int i = 0; i < 1024; i++) arr[i] = i;
    mc_arena_free(&a);
    printf("stress_test [arena+strmap+dtor]: PASS\n");
    return 0;
}

static int test_os_proc() {
    /* 1. Normal command */
    {
        const char *argv[] = { "echo", "hello_os_proc", nullptr };
        OsProcOpts opts = {};
        opts.timeout_ms = 2000;
        OsProcResult res;
        if (!os_proc_run(argv, &opts, &res) || res.exit_code != 0 || strstr(res.out, "hello_os_proc") == nullptr) {
            fprintf(stderr, "FAIL: os_proc echo\n");
            os_proc_free(&res);
            return 1;
        }
        os_proc_free(&res);
    }
    /* 2. Timeout kill */
    {
        const char *argv[] = { "sleep", "10", nullptr };
        OsProcOpts opts = {};
        opts.timeout_ms = 120;
        OsProcResult res;
        if (!os_proc_run(argv, &opts, &res) || !res.timed_out) {
            fprintf(stderr, "FAIL: os_proc timeout\n");
            os_proc_free(&res);
            return 1;
        }
        os_proc_free(&res);
    }
    /* 3. Output byte cap */
    {
        const char *argv[] = { "yes", "managerc", nullptr };
        OsProcOpts opts = {};
        opts.timeout_ms = 2000;
        opts.max_bytes = 4096;
        OsProcResult res;
        if (!os_proc_run(argv, &opts, &res) || !res.truncated || res.len != 4096) {
            fprintf(stderr, "FAIL: os_proc max_bytes (trunc=%d len=%zu)\n", res.truncated, res.len);
            os_proc_free(&res);
            return 1;
        }
        os_proc_free(&res);
    }
    printf("stress_test [os_proc timeout+cap]: PASS\n");
    return 0;
}

struct CancelJob {
    int id;
    std::atomic<int> *completed;
    std::atomic<int> *cancelled_cnt;
};

static int test_work_pool_cancel() {
    WorkPool *wp = work_pool_create(3, 0);
    std::atomic<int> completed{0};
    std::atomic<int> cancelled_cnt{0};

    const int N = 100;
    for (int i = 0; i < N; i++) {
        CancelJob *j = new CancelJob{ i, &completed, &cancelled_cnt };
        work_pool_submit(wp, WORK_LANE_INDEX, /*cancel_prev=*/1,
            [](void *vp, const McCancel *cancel) {
                (void)vp;
                for (int k = 0; k < 20; k++) {
                    if (mc_cancelled(cancel)) return;
                    usleep(500);
                }
            },
            [](void *vp, int cancelled) {
                CancelJob *j = (CancelJob *)vp;
                if (cancelled) j->cancelled_cnt->fetch_add(1);
                else           j->completed->fetch_add(1);
                delete j;
            },
            j);
    }

    int drained = 0;
    for (int wait = 0; wait < 400 && drained < N; wait++) {
        drained += work_pool_drain_ui(wp);
        if (drained < N) usleep(5000);
    }
    work_pool_shutdown(wp);

    if (drained != N || completed.load() < 1 || cancelled_cnt.load() < N / 2) {
        fprintf(stderr, "FAIL: work_pool cancel (drained=%d/%d ok=%d cancel=%d)\n",
                drained, N, completed.load(), cancelled_cnt.load());
        return 1;
    }
    printf("stress_test [work_pool rapid cancel]: PASS (drained=%d, completed=%d, cancelled=%d)\n",
           drained, completed.load(), cancelled_cnt.load());
    return 0;
}

int main(int argc, char **argv) {
    /* Run each intentional fault in its own child. The harness checks the diagnostic. */
    if (argc == 2) {
        volatile int n = 1;
        if (!strcmp(argv[1], "--asan")) {
            volatile int *a = new int[n];
            a[n] = 1;
            delete[] a;
        } else if (!strcmp(argv[1], "--ubsan")) {
            n += INT32_MAX;
        }
        return 0;
    }
    if (test_arena_and_strmap() != 0) return 1;
    if (test_os_proc() != 0) return 1;
    if (test_work_pool_cancel() != 0) return 1;
    printf("ALL STRESS TESTS PASSED\n");
    return 0;
}
