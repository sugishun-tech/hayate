/* Regression tests independent of training corpora. */
#include "precision.h"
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
        assert(!hp_predict(m,x,n,y));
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
