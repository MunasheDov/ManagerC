/* Check that the instrumented binary fails for the right reasons. */
#include "os_proc.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc != 2) {
        fputs("usage: check_sanitizers STRESS_TEST\n", stderr);
        return 2;
    }
    const char *checks[][2] = {
        {"--asan", "AddressSanitizer: heap-buffer-overflow"},
        {"--ubsan", "runtime error: signed integer overflow"},
    };
    OsProcOpts opts = {.timeout_ms = 10000, .merge_stderr = 1};
    for (size_t i = 0; i < sizeof checks / sizeof *checks; i++) {
        const char *args[] = {argv[1], checks[i][0], NULL};
        OsProcResult r = {0};
        int ok = os_proc_run(args, &opts, &r) && !r.timed_out && !r.truncated &&
                 r.exit_code > 0 && r.out && strstr(r.out, checks[i][1]);
        if (!ok) fprintf(stderr, "%s: expected fatal %s, got exit %d\n%s\n",
                         args[1], checks[i][1], r.exit_code, r.out ? r.out : "");
        else printf("negative control: exit %d, %s\n", r.exit_code, checks[i][1]);
        os_proc_free(&r);
        if (!ok) return 1;
    }
    return 0;
}
