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
        h->features!=HP_FEATURES || h->short_units>1 || h->states || h->slots<65536 ||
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
            /* Three biased lanes per entry: local score and the two
               neighbouring contributions. Max after summing three entries
               is 4608, 765, 765 respectively, so carries never cross lanes. */
            const int8_t *ext=q+HP_EXT+i*512;
            uint64_t sides=((uint64_t)(128+ext[a])<<16) |
                           ((uint64_t)(128+ext[256+a])<<32);
            for (unsigned b=0;b<256;b++) {
                int local=base+g[a*256+b]+g[65536+(a&31)*32+(b&31)]+
                          g[66560+(a>>5)*9+(b>>5)];
                m->pair[i][a*256+b]=sides | (unsigned)(768+local);
            }
        }
    }
    for (unsigned i=0;i<512;i++) {
        unsigned a=i>>6,b=(i>>3)&7,c=i&7;
        const int8_t *ctx=q+HP_CTX;
        for (unsigned k=0;k<64;k++)
            m->lengths[i][k]=(int16_t)(q[HP_LEN+a*81+b*9+c]+ctx[a*64+k]+
                    ctx[(9+b)*64+k]+ctx[(18+c)*64+k]);
    }
    for (unsigned i=0;i<65536;i++) m->kinds[i]=(uint8_t)hp_kind(i);
    return m;
}
int hp_short_units(const hp_model *m) { return m && m->disk->short_units; }
void hp_prefault(const hp_model *m) {
    if (m) hy_touch_pages(m->disk, m->bytes);
}
void hp_destroy(hp_model *m) {
    if (m) {munmap((void *)m->disk,m->bytes);free(m);}
}
static inline uint64_t packed(const hp_model *m,const HpMarks *d) {
    unsigned a=d->s[0],b=d->s[1],c=d->s[2];
    return m->pair[0][a*256+b]+m->pair[1][b*256+c]+m->pair[2][c*256+a];
}
static inline int dictionary(const hp_model *m,const HpMarks *d,const uint32_t *x,
                             unsigned tid,uint64_t left,uint64_t here,uint64_t right) {
    const int8_t *q=m->disk->weights;
    unsigned a=d->s[0],b=d->s[1],c=d->s[2];
    unsigned lens=((a>>5)<<6)|((b>>5)<<3)|(c>>5);
    int z=(int)((here&65535)+((left>>16)&65535)+(right>>32))-3*(768+128+128);
    z+=m->lengths[lens][(tid>>6)&63];
    z+=q[hp_context(0,a,x[0])]+q[hp_context(1,a,x[1])]+
       q[hp_context(2,b,x[0])]+q[hp_context(3,b,x[1])]+
       q[hp_context(4,c,x[0])]+q[hp_context(5,c,x[1])];
    return z;
}
#ifdef HP_VECTOR
static inline __m128i gather8(const int8_t *p) {
    __m128i v=_mm_loadl_epi64((const __m128i_u *)(const void *)p);
    return _mm_unpacklo_epi8(v,_mm_cmpgt_epi8(_mm_setzero_si128(),v));
}
#endif
/* First populate all length-1 and length-2 matches in a single forward
   pass. Defer the (sparse) longer prefixes until these writes are final.
   This keeps the first two trie probes at adjacent positions independent. */
static void match_block(const hp_model *m,const uint32_t *cp,unsigned n,
                        HpMarks *d,uint8_t *kinds,uint32_t *x) {
    struct Prefix { unsigned start,base; } pending[HP_LIMIT+2*HP_PAD];
    unsigned count=0,previous=0;
    d[0]=(HpMarks){{0,0,0}};
    for (unsigned i=0;i<n;i++) {
        unsigned ch=cp[i],v=ch<65536 ? m->disk->root[ch] : 0;
        kinds[i]=ch<65536 ? m->kinds[ch] : 7;
        x[i]=ch+1;
        unsigned a=v>>24;
        if (a) a+=32;
        unsigned base=v&0xffffff;
        v=i+1<n ? hp_next(m,base,cp[i+1]) : 0;
        if (!base) v=0;
        unsigned b=v>>24;
        if (b) b+=64;
        d[i].s[0]=(uint8_t)(b ? b : a);
        d[i+1].s[1]=(uint8_t)(previous ? previous : a);
        d[i+1].s[2]=(uint8_t)b;
        previous=b;
        if (v&0xffffff) pending[count++]=(struct Prefix){i,v&0xffffff};
    }
    d[n].s[0]=0;
    for (unsigned r=0;r<count;r++) {
        unsigned i=pending[r].start, base=pending[r].base;
        for (unsigned j=i+2;j<n && j<i+8;j++) {
            unsigned v=hp_next(m,base,cp[j]);
            if (v>>24) {
                unsigned len=j+1-i;
                unsigned c=(v>>24)+(len<7?len:7)*32;
                d[i].s[0]=(uint8_t)c;
                /* Earlier starts win, including ties in bucket 7. */
                if (d[j+1].s[1]<96) d[j+1].s[1]=(uint8_t)c;
                for (unsigned k=i+1;k<=j;k++)
                    d[k].s[2]=(uint8_t)hp_max(c,d[k].s[2]);
            }
            base=v&0xffffff;
            if (!base) break;
        }
    }
}
static void block(const hp_model *m,const uint32_t *cp,unsigned n,uint8_t *cut,int32_t *scores) {
    uint32_t x[HP_LIMIT+2*HP_PAD+10];
    uint8_t t[HP_LIMIT+2*HP_PAD+10];
    HpMarks d[HP_LIMIT+2*HP_PAD+1];
    match_block(m,cp,n,d,t+2,x+2);
    t[0]=t[1]=0;x[0]=x[1]=0;
    for (unsigned i=2+n;i<8+n;i++) t[i]=0,x[i]=0;
    uint64_t left=packed(m,d),here=packed(m,d+1);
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
            uint64_t right=packed(m,d+j-3);
            value+=dictionary(m,d+j-4,x+j-3,tid,left,here,right);
            left=here; here=right;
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
