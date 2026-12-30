/* Linux: run one native CLI; exclude Python's memory footprint from wait4. */
#define _GNU_SOURCE
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int64_t ns(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) abort();
    return t.tv_sec * INT64_C(1000000000) + t.tv_nsec;
}
int main(int argc, char **argv) {
    if (argc < 2) return 1;
    struct rusage stats;
    int status;
    int64_t start = ns();
    pid_t pid = fork();
    if (pid == 0) {
        if (!freopen("/dev/null", "w", stdout)) _exit(126);
        execv(argv[1], argv + 1);
        _exit(127);
    }
    if (pid < 0 || wait4(pid, &status, 0, &stats) != pid || !WIFEXITED(status) || WEXITSTATUS(status)) return 2;
    printf("%" PRId64 " %ld\n", ns() - start, stats.ru_maxrss);
    return 0;
}
