/* Exercise the actual trace reader and addr2line, not just the writer. */
#define _POSIX_C_SOURCE 200809L
#include "mc_diag.h"
#include "mc_prof.h"

#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #expr); \
    exit(1); \
} } while (0)

enum { WORKERS = 100 };

static void *worker(void *name) {
    mc_prof_thread_name(name);
    mc_prof_begin_args("worker_scope", name);
    mc_prof_end();
    return NULL; /* No explicit flush: the slot must retire on thread exit. */
}

static __attribute__((noinline)) void known_signal_frame(void) {
    mc_prof_begin("live_dump");
    CHECK(raise(SIGUSR1) == 0);
    mc_prof_end();
}

static void check_stack(const char *path) {
    FILE *f = fopen(path, "r");
    CHECK(f);
    char text[32768];
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    CHECK(feof(f));
    fclose(f);
    text[n] = '\0';
    CHECK(strstr(text, "SIGUSR1 (live stack dump)"));
    CHECK(strstr(text, "Active zone: live_dump\n"));
    char *resolved = strstr(text, "--- Resolved (addr2line) ---");
    CHECK(resolved);
    char *frame = strstr(resolved, "known_signal_frame");
    CHECK(frame);
    frame[strcspn(frame, "\n")] = '\0';
    CHECK(strstr(frame, "prof_test.c:"));
}

static void check_trace(const char *dump) {
    int output[2];
    CHECK(pipe(output) == 0);
    pid_t pid = fork();
    CHECK(pid >= 0);
    if (pid == 0) {
        close(output[0]);
        if (dup2(output[1], STDOUT_FILENO) < 0) _exit(126);
        close(output[1]);
        execl(dump, dump, "--prof-dump", mc_prof_path(), "--spikes", "0", (char *)NULL);
        _exit(127);
    }
    close(output[1]);
    FILE *f = fdopen(output[0], "r");
    CHECK(f);
    int scopes = 0, threads = 0, live = 0;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "Thread [", 8) == 0) {
            CHECK(strstr(line, ", 2 events)"));
            threads++;
        }
        if (strncmp(line, "  t=", 4) != 0) continue;
        if (strstr(line, "live_dump")) {
            live++;
        } else {
            char name[32];
            snprintf(name, sizeof(name), "worker-%03d", scopes++);
            CHECK(strstr(line, "worker_scope"));
            CHECK(strchr(line, '[') && strncmp(strchr(line, '[') + 1, name, strlen(name)) == 0);
            char *args = strstr(line, "args=");
            CHECK(args && strncmp(args + 5, name, strlen(name)) == 0);
        }
    }
    CHECK(feof(f));
    fclose(f);
    int status;
    CHECK(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    CHECK(threads == WORKERS + 1 && scopes == WORKERS && live == 1);
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    const char *tmp = getenv("TMPDIR");
    char home[384], path[512];
    int len = snprintf(home, sizeof(home), "%s/mc-prof-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    CHECK(len > 0 && (size_t)len < sizeof(home));
    CHECK(mkdtemp(home) && setenv("HOME", home, 1) == 0);
    CHECK(mc_prof_init(NULL));
    struct stat st;
    CHECK(stat(mc_prof_path(), &st) == 0);
    for (int i = 0; i < WORKERS; i++) {
        char name[32];
        snprintf(name, sizeof(name), "worker-%03d", i);
        pthread_t thread;
        off_t before = st.st_size;
        CHECK(pthread_create(&thread, NULL, worker, name) == 0);
        CHECK(pthread_join(thread, NULL) == 0);
        CHECK(stat(mc_prof_path(), &st) == 0 && st.st_size > before);
    }
    mc_diag_install("prof_test");
    known_signal_frame();
    mc_prof_shutdown();
    snprintf(path, sizeof(path), "%s/.local/state/managerc/last_crash.txt", home);
    check_stack(path);
    check_trace(argv[1]);
    CHECK(unlink(mc_prof_path()) == 0 && unlink(path) == 0);
    while (strcmp(path, home) != 0) {
        *strrchr(path, '/') = '\0';
        CHECK(rmdir(path) == 0);
    }
    puts("prof_test: 100 worker traces and SIGUSR1 stack OK");
    return 0;
}
