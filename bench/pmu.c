#define _GNU_SOURCE
#include <errno.h>
#include <linux/perf_event.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>
int main(void) {
    struct perf_event_attr e={.type=PERF_TYPE_HARDWARE,.size=sizeof e,
        .config=PERF_COUNT_HW_CPU_CYCLES,.exclude_kernel=1,.exclude_hv=1};
    int fd=(int)syscall(SYS_perf_event_open,&e,0,-1,-1,0);
    if (fd<0) { fprintf(stderr,"perf_event_open(cycles:u): %s (errno %d)\n",strerror(errno),errno); return 1; }
    close(fd); puts("cycles:u available"); return 0;
}
