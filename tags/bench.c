#define _POSIX_C_SOURCE 200809L
#include "tags.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (double)t.tv_sec+t.tv_nsec*1e-9;
}
typedef struct { char *text; hy_token *words; size_t n,len; } Doc;
int main(int argc, char **argv) {
    if (argc!=3) return 2;
    ht_model *m=ht_load(argv[1]);
    FILE *f=fopen(argv[2],"r");
    if (!m || !f) return 2;
    Doc *d=NULL, line={0};
    size_t n=0, cap=0, bytes=0, words=0;
    char *buf=NULL;
    while (getline(&buf,&cap,f)>0) {
        if (!strcmp(buf,"EOS\n")) {
            d=realloc(d,(n+1)*sizeof(*d));
            if (!d) return 1;
            d[n++]=line; bytes+=line.len; words+=line.n;
            line=(Doc){0}; continue;
        }
        char *tab=strchr(buf,'\t');
        if (!tab || tab==buf) return 2;
        size_t len=(size_t)(tab-buf);
        if (len>UINT32_MAX-line.len) return 2;
        line.text=realloc(line.text,line.len+len);
        line.words=realloc(line.words,(line.n+1)*sizeof(hy_token));
        if (!line.text || !line.words) return 1;
        memcpy(line.text+line.len,buf,len);
        line.words[line.n++]=(hy_token){(uint32_t)line.len,(uint32_t)(line.len+len),0};
        line.len+=len;
    }
    free(buf); fclose(f);
    if (!n || !bytes || line.n) return 2;
    uint64_t check=0;
    printf("{\"docs\":%zu,\"tokens\":%zu,\"bytes\":%zu,\"MB_s\":[",n,words,bytes);
    for (int r=0;r<10;r++) {
        double t=now();
        uint64_t sum=0;
        for (unsigned k=0;k<32;k++) for (size_t j=0;j<n;j++) {
            if (ht_tag(m,d[j].text,d[j].words,d[j].n)) return 3;
            for (size_t i=0;i<d[j].n;i++) sum+=d[j].words[i].id;
        }
        t=now()-t;
        if (r && sum!=check) return 4;
        if (r) printf("%s%.3f",r==1?"":",",bytes*32e-6/t);
        check=sum;
    }
    printf("],\"checksum\":%llu}\n",(unsigned long long)check);
    for (size_t i=0;i<n;i++) {free(d[i].text);free(d[i].words);}
    free(d); ht_destroy(m);
    return 0;
}
