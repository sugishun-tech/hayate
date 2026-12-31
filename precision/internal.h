#ifndef HAYATE_HP_INTERNAL_H
#define HAYATE_HP_INTERNAL_H
#include "precision.h"
#include <string.h>
#include <stdbool.h>
#include <limits.h>
enum {
    HP_UNI=0, HP_BI=1<<14, HP_TRI=HP_BI+(1<<17), HP_CHAR=HP_TRI+(1<<17),
    HP_WORD=HP_CHAR*8, /* 3x length, tag+length, tag */
    HP_PAIR=HP_WORD+3*(256+32+9), /* pairs of tags/lengths */
    HP_CTX=HP_PAIR+3*(65536+1024+81),
    HP_LEN=HP_CTX+64*9*3,
    HP_EXT=HP_LEN+729,
    HP_CTX2=HP_EXT+3*256*2,
    HP_FEAT=HP_CTX2+(1<<17),
    HP_TYPE=HP_FEAT, HP_TMAX=HP_TYPE+(8+64+512+4096)*8,
    HP_BIAS=HP_TMAX, HP_TOTAL=HP_TMAX+1, HP_TBL=(1<<18),
    HP_LIMIT=256, HP_PAD=12, HP_FEATURES=7
};
typedef struct { uint32_t cp,next; } HpEdge;
typedef struct { uint8_t s[3]; } HpMarks;
/* Serialized fields are all little-endian; backend targets 64-bit Linux. */
typedef struct {
    char magic[8];
    uint32_t features,short_units;
    int16_t types[HP_TBL];
    int8_t weights[HP_FEAT];
    uint8_t padding[(4-HP_FEAT%4)];
    uint32_t states,slots;
    uint32_t root[65536];
} HpDisk;
_Static_assert(sizeof(HpEdge)==8 && sizeof(int)==4 && sizeof(size_t)>=8,"ABI");
struct hp_model {
    const HpDisk *disk;
    const HpEdge *edges;
    size_t bytes;
    uint8_t kinds[65536];
    int16_t lengths[512][64];
    uint64_t pair[3][65536];
};
static inline uint32_t hp_next(const hp_model *m,uint32_t state,uint32_t c) {
    if (c>=65536) return 0;
    HpEdge e=m->edges[state+c];
    return e.cp==c?e.next:0;
}
/* Tag+length encoding reserves 5 bits for tag; lengths 7/8 share one bucket. */
static inline unsigned hp_max(unsigned a,unsigned b) {return a>b?a:b;}
static inline void hp_match(const hp_model *m,const uint32_t *x,size_t n,HpMarks *d) {
    memset(d,0,(n+1)*sizeof(*d));
    for (size_t i=0;i<n;i++) {
        /* At lengths 1 and 2, max preserves the longest existing mark.
           Unconditional edge lookup is safe even for the reserved base 0. */
        unsigned v=x[i]<65536?m->disk->root[x[i]]:0;
        unsigned a=(v>>24)?(v>>24)+32:0;
        d[i].s[0]=(uint8_t)a;
        d[i+1].s[1]=(uint8_t)hp_max(a,d[i+1].s[1]);
        if (i+1==n) break;
        unsigned base=v&0xffffff;
        v=hp_next(m,base,x[i+1]);
        v=base?v:0;
        unsigned b=(v>>24)?(v>>24)+64:0;
        d[i].s[0]=(uint8_t)hp_max(a,b);
        d[i+2].s[1]=(uint8_t)hp_max(b,d[i+2].s[1]);
        d[i+1].s[2]=(uint8_t)hp_max(b,d[i+1].s[2]);
        base=v&0xffffff;
        if (!base || i+2==n) continue;
        for (size_t j=i+2;j<n && j<i+8;j++) {
            v=hp_next(m,base,x[j]);
            unsigned len=(unsigned)(j+1-i);
            if (v>>24) {
                unsigned c=(v>>24)+(len<7?len:7)*32;
                d[i].s[0]=(uint8_t)c;
                if (!d[j+1].s[1]) d[j+1].s[1]=(uint8_t)c;
                for (size_t k=i+1;k<=j;k++)
                    d[k].s[2]=(uint8_t)hp_max(c,d[k].s[2]);
            }
            base=v&0xffffff;
            if (!base) break;
        }
    }
}
static inline uint32_t hp_kind(uint32_t c) {
    if ((c>=0x4e00 && c<=0x9fff) || c==0x3005) return 1;
    if (c>=0x3041 && c<=0x309f) return 2;
    if ((c>=0x30a1 && c<=0x30ff && c!=0x30fb) || (c>=0xff66 && c<=0xff9f)) return 3;
    if (c>=0xff01 && c<=0xff5e) c-=0xfee0;
    if (c>='0' && c<='9') return 4;
    if ((c|32)>='a' && (c|32)<='z') return 5;
    if (c<128 || (c>=0x3000 && c<=0x3040) || c==0x30fb) return 6;
    return 7;
}
static inline uint32_t hp_mix(uint32_t h,uint32_t x) {
    return (h^x)*UINT32_C(2654435761);
}
static inline unsigned hp_uni(uint32_t c) {return hp_mix(0,c)>>18;}
static inline unsigned hp_bi(uint32_t c,uint32_t b) {return HP_BI+(hp_mix(hp_mix(0,c),b)>>15);}
static inline unsigned hp_tri(uint32_t c,uint32_t b,uint32_t a) {
    return HP_TRI+(hp_mix(hp_mix(hp_mix(0,c),b),a)>>15);
}
static inline unsigned hp_context(unsigned k,unsigned q,uint32_t cp) {
    return HP_CTX2+(hp_mix(hp_mix(0,257*k+q),cp)>>15);
}
static inline unsigned hp_type_row(unsigned len,unsigned index) {
    const unsigned off[4]={0,8,72,584};
    return HP_TYPE+8*(off[len-1]+index);
}
#endif
