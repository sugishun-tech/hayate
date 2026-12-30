/* Regression tests independent of training corpora. */
#include "internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static uint32_t seed=3001;
static uint32_t random32(void) {
    seed=seed*1664525u+1013904223u;
    return seed;
}
/* Recompute each margin from the training feature indices. This path
   neither defers trie matches nor uses the packed score tables. */
static void check_scores(const hp_model *m,const uint32_t *cp,size_t n,
                         const int32_t *scores) {
    HpMarks *marks=malloc((n+1)*sizeof *marks);
    assert(marks);
    hp_match(m,cp,n,marks);
    const int8_t *q=m->disk->weights;
    for (size_t i=1;i<n;i++) {
        unsigned tid=0,x[6]={0};
        int z=0;
        for (unsigned j=0;j<6;j++) {
            size_t k=i+j-3;
            tid*=8;
            if (k<n) {
                tid+=hp_kind(cp[k]);
                x[j]=cp[k]+1;
            }
        }
        z+=m->disk->types[tid];
        for (unsigned j=0;j<6;j++) z+=q[hp_uni(x[j])*8+5-j];
        for (unsigned j=0;j<5;j++) z+=q[hp_bi(x[j],x[j+1])*8+5-j];
        for (unsigned j=0;j<4;j++) z+=q[hp_tri(x[j],x[j+1],x[j+2])*8+5-j];
        unsigned lengths=0;
        for (unsigned j=0;j<3;j++) {
            unsigned a=marks[i].s[j],b=marks[i].s[(j+1)%3];
            lengths=lengths*9+(a>>5);
            const int8_t *f=q+HP_WORD+j*(256+32+9);
            const int8_t *g=q+HP_PAIR+j*(65536+1024+81);
            z+=f[a]+f[256+(a&31)]+f[288+(a>>5)];
            z+=g[a*256+b]+g[65536+(a&31)*32+(b&31)]+g[66560+(a>>5)*9+(b>>5)];
            z+=q[HP_CTX+(j*9+(a>>5))*64+((tid>>6)&63)];
            z+=q[HP_EXT+512*j+marks[i-1].s[j]]+q[HP_EXT+512*j+256+marks[i+1].s[j]];
            z+=q[hp_context(2*j,a,x[2])]+q[hp_context(2*j+1,a,x[3])];
        }
        assert(scores[i-1]==z+q[HP_LEN+lengths]);
    }
    assert(scores[n-1]==INT32_MAX);
    free(marks);
}

int main(int argc,char **argv) {
    if (argc!=2) return 1;
    assert(!hp_load(NULL));
    hp_destroy(NULL);
    hp_model *m=hp_load(argv[1]);
    if (!m) return 1;
    assert(!hp_predict(m,NULL,0,NULL));
    assert(hp_predict(NULL,NULL,0,NULL));
    assert(hp_predict(m,NULL,1,NULL));
    static const uint32_t vocab[]={0x4eba,0x3059,0x3082,0x30b9,0x308b,0x304a,0x8a9e,0x6b63,
        0x65e5,0x4f1a,0x6771,0x4eac,0x5343,0x4e00,0x3042,0x304d,0x306e,0x4e2d,0x306b,
        0x3001,0x5f53,0x305f,0x30fc,0,0x10ffff,0xffff,0x10000,0x1f600,65,0xff52,0xff19};
    static const size_t lengths[]={1,2,3,4,7,8,9,127,240,255,256,257,258,511,512,513,1031,65535};
    for (size_t j=0;j<sizeof lengths/sizeof *lengths;j++) {
        size_t n=lengths[j];
        uint32_t *x=malloc(n*sizeof(*x));
        uint8_t *y=malloc(n),*z=malloc(n);
        if (!x || !y || !z) return 1;
        for (size_t i=0;i<n;i++) {
            uint32_t r=random32();
            x[i]=(r&7)?vocab[(r>>4)%(sizeof vocab/sizeof *vocab)]:r%0x110000;
        }
        memset(y,0xaa,n);
        int32_t *scores=malloc(n*sizeof *scores);
        assert(scores && !hp_predict_scored(m,x,n,y,scores));
        check_scores(m,x,n,scores);
        free(scores);
        for (size_t i=0;i<n;i++) assert(y[i]<=1);
        assert(y[n-1]==1);
        /* Every slice with both halos available must give the same cuts. */
        for (size_t k=0;k<n;k+=79) {
            size_t first=k>13?k-13:0;
            size_t last=k+79<n?k+79:n;
            size_t end=last+13<n?last+13:n;
            assert(!hp_predict(m,x+first,end-first,z+first));
            assert(!memcmp(y+k,z+k,last-k));
        }
        assert(fwrite(y,1,n,stdout)==n);
        free(x);free(y);free(z);
    }
    hp_destroy(m);
    return 0;
}
