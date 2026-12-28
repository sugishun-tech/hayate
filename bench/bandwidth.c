#define _POSIX_C_SOURCE 200809L
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec+t.tv_nsec*1e-9;
}
int main(void) {
    size_t bytes=192u<<20;
    unsigned char *a=malloc(bytes), *b=malloc(bytes);
    if (!a || !b) { free(a); free(b); return 1; }
    memset(a,7,bytes);
    memset(b,3,bytes);
    void *(*volatile copy)(void *,const void *,size_t)=memcpy;
    copy(b,a,bytes);
    puts("seconds,GB_s_payload,GB_s_read_plus_write");
    for (int round=0;round<7;round++) {
        double t=now();
        for (int i=0;i<3;i++) copy(b,a,bytes);
        double s=now()-t;
        printf("%.7f,%.6f,%.6f\n",s,bytes*3/(s*1e9),bytes*6/(s*1e9));
    }
    int r=memcmp(a,b,bytes);
    free(a); free(b);
    return r!=0;
}
