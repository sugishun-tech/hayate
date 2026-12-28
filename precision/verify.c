/* Development diagnostics, no reading test.JAG. Excludes UTF-8 decode, tags and I/O. */
#define _POSIX_C_SOURCE 200809L
#include "precision.h"
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef struct {uint32_t n,*x; uint8_t *gold;} Document;
static double now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) exit(1);
    return t.tv_sec+1e-9*t.tv_nsec;
}
int main(int argc,char **argv) {
    if (argc<3 || argc>4) return 1;
    hp_model *m=hp_load(argv[1]); if (!m) return 1;
    FILE *f=fopen(argv[2],"rb"); if (!f) return 1;
    FILE *dump=argc==4?fopen(argv[3],"wb"):NULL;
    Document *docs=calloc(65536,sizeof(*docs)); if (!docs) return 1;
    uint8_t y[65536]; unsigned count=0;
    uint64_t tp=0,p=0,g=0,wtp=0,exact=0,chars=0;
    while (count<65536 && fread(&docs[count].n,4,1,f)==1) {
        Document *d=docs+count++;
        if (d->n>65535 || !d->n) return 1;
        chars+=d->n;
        d->x=malloc(4*d->n);d->gold=malloc(d->n);
        if (!d->x || !d->gold || fread(d->x,4,d->n,f)!=d->n || fread(d->gold,1,d->n,f)!=d->n) return 1;
        if (hp_predict(m,d->x,d->n,y)) return 1;
        if (dump && fwrite(y,1,d->n,dump)!=d->n) return 1;
        exact+=!memcmp(y,d->gold,d->n);
        unsigned gl=0,pl=0;
        for (unsigned i=0;i<d->n;i++) {
            if (i+1<d->n) {tp+=y[i]&&d->gold[i];p+=y[i];g+=d->gold[i];}
            wtp+=y[i]&&d->gold[i]&&gl==pl;
            if (y[i]) pl=i+1;
            if (d->gold[i]) gl=i+1;
        }
    }
    fclose(f);
    if (dump) fclose(dump);
    if (!chars) return 1;
    printf("docs=%u chars=%llu boundary_f1=%.7f word_f1=%.7f exact=%.7f\n",count,
           (unsigned long long)chars,2.0*tp/(p+g),2.0*wtp/(p+g+2*count),(double)exact/count);
    for (int r=0;r<7;r++) {
        uint64_t sum=0;
        double t=now();
        for (int loop=0;loop<16;loop++) for (unsigned i=0;i<count;i++) {
            Document *d=docs+i;
            if (hp_predict(m,d->x,d->n,y)) return 1;
            for (unsigned j=0;j<d->n;j++) sum+=y[j];
        }
        if (sum!=(p+count)*16) return 1;
        printf(" %.3f",(now()-t)*1e9/(16*chars));
    }
    puts(" ns/scalar");
    for (unsigned i=0;i<count;i++) {free(docs[i].x);free(docs[i].gold);}
    free(docs); hp_destroy(m);
    return 0;
}
