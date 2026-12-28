#define _POSIX_C_SOURCE 200809L
#include "internal.h"
#include <fcntl.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../src/pages.h"
#if defined(__SSE2__) && !defined(HP_SCALAR)
#include <emmintrin.h>
#define HP_VECTOR
#endif

/* Validate all array accesses, including those originating in a malformed file. */
static bool valid_state(const hp_model *m,uint32_t v) {
    return (v&0xffffffu)<=m->disk->slots-65536 && (v>>24)<32;
}
static bool validate(hp_model *m) {
    const HpDisk *h=m->disk;
    const uint16_t arch=1;
    if (*(const unsigned char *)&arch!=1 || memcmp(h->magic,"HPLEX002",8) ||
        h->mode>7 || h->reserved || h->states || h->slots<65536 ||
        h->slots>UINT32_C(1)<<27 ||
        sizeof(*h)+sizeof(HpEdge)*h->slots!=m->bytes) return false;
    m->edges=(const HpEdge *)(h+1);
    for (unsigned i=0;i<65536;i++) if (!valid_state(m,h->root[i])) return false;
    for (unsigned i=0;i<h->slots;i++) if (!valid_state(m,m->edges[i].next)) return false;
    return true;
}
hp_model *hp_load(const char *path) {
    if (!path) return NULL;
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    if (fd<0) return NULL;
    struct stat st;
    if (fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<(off_t)sizeof(HpDisk)) {
        close(fd);return NULL;
    }
    hp_model *m=calloc(1,sizeof(*m));
    if (!m) {close(fd);return NULL;}
    void *ptr=mmap(NULL,(size_t)st.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    if (ptr==MAP_FAILED) {free(m);return NULL;}
    m->disk=ptr; m->bytes=(size_t)st.st_size;
    if (!validate(m)) {hp_destroy(m);return NULL;}
    const int8_t *q=m->disk->weights;
    for (unsigned i=0;i<3;i++) {
        const int8_t *f=q+HP_WORD+i*(256+32+9);
        const int8_t *g=q+HP_PAIR+i*(65536+1024+81);
        for (unsigned a=0;a<256;a++) {
            int base=f[a]+f[256+(a&31)]+f[288+(a>>5)];
            for (unsigned b=0;b<256;b++)
                m->pair[i][a*256+b]=(int16_t)(base+g[a*256+b]+
                          g[65536+(a&31)*32+(b&31)]+g[66560+(a>>5)*9+(b>>5)]);
        }
    }
    for (unsigned i=0;i<65536;i++) m->kinds[i]=(uint8_t)hp_kind(i);
    return m;
}
void hp_prefault(const hp_model *m) {
    if (m) hy_touch_pages(m->disk, m->bytes);
}
void hp_destroy(hp_model *m) {
    if (m) {munmap((void *)m->disk,m->bytes);free(m);}
}
static inline int dictionary(const hp_model *m,const HpMarks *d,const uint32_t *x,unsigned tid) {
    const int8_t *q=m->disk->weights;
    const unsigned mode=m->disk->mode;
    unsigned a=d->s[0],b=d->s[1],c=d->s[2];
    int z=m->pair[0][a*256+b]+m->pair[1][b*256+c]+m->pair[2][c*256+a]+
          q[HP_LEN+(a>>5)*81+(b>>5)*9+(c>>5)];
    if (mode&1) {
        const int8_t *p=q+HP_CTX+((tid>>6)&63);
        z+=p[(a>>5)*64]+p[9*64+(b>>5)*64]+p[18*64+(c>>5)*64];
    }
    if (mode&2) {
        const int8_t *p=q+HP_EXT;
        z+=p[d[-1].s[0]]+p[256+d[1].s[0]]+p[512+d[-1].s[1]]+
           p[768+d[1].s[1]]+p[1024+d[-1].s[2]]+p[1280+d[1].s[2]];
    }
    if (mode&4) {
        z+=q[hp_context(0,a,x[0])]+q[hp_context(1,a,x[1])]+
           q[hp_context(2,b,x[0])]+q[hp_context(3,b,x[1])]+
           q[hp_context(4,c,x[0])]+q[hp_context(5,c,x[1])];
    }
    return z;
}
#ifdef HP_VECTOR
static inline __m128i gather8(const int8_t *p) {
    __m128i v=_mm_loadl_epi64((const __m128i_u *)(const void *)p);
    return _mm_unpacklo_epi8(v,_mm_cmpgt_epi8(_mm_setzero_si128(),v));
}
#endif
static void block(const hp_model *m,const uint32_t *cp,unsigned n,uint8_t *cut,int32_t *scores) {
    uint32_t x[HP_LIMIT+2*HP_PAD+10];
    uint8_t t[HP_LIMIT+2*HP_PAD+10];
    HpMarks d[HP_LIMIT+2*HP_PAD+1];
    hp_match(m,cp,n,d);
    t[0]=t[1]=0;x[0]=x[1]=0;
    for (unsigned i=0;i<n;i++) {t[i+2]=(uint8_t)(cp[i]<65536?m->kinds[cp[i]]:7);x[i+2]=cp[i]+1;}
    for (unsigned i=2+n;i<8+n;i++) t[i]=0,x[i]=0;
    unsigned tid=0;
    const int8_t *q=m->disk->weights;
#ifdef HP_VECTOR
    __m128i acc=_mm_setzero_si128();
#else
    int16_t sum[HP_LIMIT+2*HP_PAD+12];
    memset(sum,0,(n+12)*sizeof(*sum));
#endif
    for (unsigned j=0;j<n+4;j++) {
        const int8_t *u=q+8*hp_uni(x[j]);
        const int8_t *v=q+8*hp_bi(x[j],x[j+1]);
        const int8_t *w=q+8*hp_tri(x[j],x[j+1],x[j+2]);
#ifdef HP_VECTOR
        acc=_mm_add_epi16(acc,_mm_add_epi16(gather8(u),_mm_add_epi16(gather8(v),gather8(w))));
        int value=(int16_t)_mm_cvtsi128_si32(acc);
        acc=_mm_srli_si128(acc,2);
#else
        for (unsigned k=0;k<6;k++) sum[j+k]+=(int16_t)(u[k]+v[k]+w[k]);
        int value=sum[j];
#endif
        tid=((tid<<3)|t[j])&(HP_TBL-1);
        if (j>=5) {
            value+=m->disk->types[tid];
            value+=dictionary(m,d+j-4,x+j-3,tid);
            cut[j-5]=(uint8_t)(value>0);
            if (scores) scores[j-5]=value;
        }
    }
    cut[n-1]=1;
    if (scores) scores[n-1]=INT32_MAX;
}
int hp_predict_scored(const hp_model *m,const uint32_t *cp,size_t n,uint8_t *cut,int32_t *scores) {
    if (!m || (n && (!cp || !cut)) || n>PTRDIFF_MAX/sizeof(uint32_t)) return -1;
    if (!n) return 0;
    if (n<=HP_LIMIT) { block(m,cp,(unsigned)n,cut,scores); return 0; }
    /* Every score depends on <= 9 surrounding scalars on either side. */
    uint8_t temp[HP_LIMIT+2*HP_PAD];
    int32_t values[HP_LIMIT+2*HP_PAD];
    for (size_t i=0;i<n;i+=HP_LIMIT) {
        size_t a=i?i-HP_PAD:0,b=n-i<HP_LIMIT?n:i+HP_LIMIT;
        size_t end=n-b<HP_PAD?n:b+HP_PAD;
        block(m,cp+a,(unsigned)(end-a),temp,scores?values:NULL);
        if (scores) memcpy(scores+i,values+(i-a),(b-i)*sizeof *scores);
        memcpy(cut+i,temp+(i-a),b-i);
    }
    return 0;
}

int hp_predict(const hp_model *m,const uint32_t *cp,size_t n,uint8_t *cut) {
    return hp_predict_scored(m,cp,n,cut,NULL);
}
