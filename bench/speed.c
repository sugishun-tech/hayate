#define _POSIX_C_SOURCE 200809L
#include "hayate.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (double)t.tv_sec+t.tv_nsec*1e-9;
}
static void die(const char *s) { fprintf(stderr,"%s\n",s); exit(1); }
static void check(int r) { if (r) die(hy_error(r)); }
static int cmp(const void *a,const void *b) {
    double x=*(const double *)a,y=*(const double *)b;
    return (x>y)-(x<y);
}
static hy_model *m;
static hy_worker *w;
static unsigned long long checksum;
static char *buf;
static size_t cap;
static size_t one(hy_text d) {
    const hy_token *t;
    size_t n;
    check(hy_analyze(w,d.data,d.size,&t,&n));
    for (size_t i=0;i<n;i++) {
        size_t z=t[i].end-t[i].start;
        hy_features f;
        check(hy_get(m,t[i].id,&f));
        if (f.unknown) {
            size_t len;
            check(hy_key_n(d.data+t[i].start,z,buf,cap,&len));
            if (!hy_kana_reading(buf,len,buf,cap)) f.reading=buf;
        }
        checksum+=z+(f.unknown ? z : strlen(f.lemma))+strlen(f.pos)+strlen(f.reading)+
                  strlen(f.ctype)+strlen(f.cform)+f.unknown;
    }
    return n;
}

static unsigned long number(const char *s,unsigned long limit) {
    char *end;
    unsigned long value=strtoul(s,&end,10);
    if (!value || value>limit || *end || *s<'0' || *s>'9') die("invalid arguments");
    return value;
}

int main(int argc,char **argv) {
    if (argc!=5) die("speed MODEL_DIR FILE TARGET_BYTES ROUNDS");
    unsigned long target=number(argv[3],1000000000);
    int rounds=(int)number(argv[4],101);
    FILE *file=fopen(argv[2],"rb");
    if (!file) die("cannot read input");
    size_t nd=0,nc=0,bytes=0,n=0;
    char *line=NULL;
    ssize_t len;
    hy_text *docs=NULL;
    while ((len=getline(&line,&n,file))>=0) {
        if (len && line[len-1]=='\n') len--;
        if (!len) continue;
        if ((size_t)len>=cap) cap=(size_t)len+1;
        if ((nd%1024)==0) {
            docs=realloc(docs,(nd+1024)*sizeof *docs);
            if (!docs) die("oom");
        }
        char *s=malloc((size_t)len+1);
        if (!s) die("oom");
        memcpy(s,line,(size_t)len); s[len]=0;
        docs[nd++]=(hy_text){s,(size_t)len};
        bytes+=len;
        for (ssize_t i=0;i<len;i++) nc+=((unsigned char)s[i]&192)!=128;
    }
    if (!nd || ferror(file)) die("empty or unreadable corpus");
    free(line); fclose(file);
    buf=malloc(cap);
    if (!buf) die("oom");
    double t0=now();
    if (strlen(argv[1])>4070) die("path too long");
    char ref[4096],tag[4096];
    snprintf(ref,sizeof ref,"%s/refine.bin",argv[1]);
    snprintf(tag,sizeof tag,"%s/tags.bin",argv[1]);
    check(hy_open(ref,tag,NULL,&m));
    hy_prefault(m);
    if (!(w=hy_new(m))) die("oom");
    double open_ms=(now()-t0)*1000;
    t0=now();
    size_t nt=0;
    for (size_t i=0;i<nd;i++) nt+=one(docs[i]);
    double first=(now()-t0)*1e3;
    unsigned long long first_sum=checksum;
    size_t loops=(target+bytes-1)/bytes;
    double samples[101];
    for (int r=0;r<rounds;r++) {
        checksum=0;
        double start=now();
        size_t total=0;
        for (size_t j=0;j<loops;j++) for (size_t i=0;i<nd;i++) total+=one(docs[i]);
        double elapsed=now()-start;
        if (total!=nt*loops || checksum!=first_sum*loops) die("inconsistent output");
        samples[r]=bytes*loops/(elapsed*1e6);
    }
    size_t nl=nd>=1000 ? nd : (bytes>20000 ? nd*9 : nd*((1000+nd-1)/nd));
    double *lat=malloc(nl*sizeof *lat);
    if (!lat) die("oom");
    for (size_t i=0;i<nl;i++) {
        hy_text d=docs[i%nd];
        double start=now();
        one(d);
        lat[i]=(now()-start)*1e6;
    }
    qsort(lat,nl,sizeof *lat,cmp);
    struct rusage usage;
    getrusage(RUSAGE_SELF,&usage);
    printf("{\"samples_MB_s\":[");
    for (int i=0;i<rounds;i++) printf("%s%.6f",i?",":"",samples[i]);
    qsort(samples,(size_t)rounds,sizeof *samples,cmp);
    double med=(samples[rounds/2]+samples[(rounds-1)/2])*0.5;
    double rate=med*1e6/bytes;
    printf("],\"MB_s\":%.6f,\"GB_s\":%.8f,\"chars_s\":%.1f,\"tokens_s\":%.1f,\"docs_s\":%.1f,"
           "\"p50_us\":%.4f,\"p95_us\":%.4f,\"p99_us\":%.4f,\"latency_n\":%zu,"
           "\"open_ms\":%.4f,\"first_pass_ms\":%.4f,\"rss_KiB\":%ld,\"bytes\":%zu,"
           "\"docs\":%zu,\"chars\":%zu,\"tokens\":%zu,\"loops\":%zu,\"checksum\":%llu}\n",
           med,med/1000,rate*nc,rate*nt,rate*nd,lat[nl/2],lat[nl*95/100],lat[nl*99/100],
           nl,open_ms,first,usage.ru_maxrss,bytes,nd,nc,nt,loops,first_sum);
    free(lat); free(buf);
    for (size_t i=0;i<nd;i++) free((void *)docs[i].data);
    free(docs);
    hy_free(w); hy_close(m);
    return 0;
}
