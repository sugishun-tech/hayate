#define _POSIX_C_SOURCE 200809L
#include "hayate.h"
#include "pages.h"
#include "utf8.h"
#include "practical.h"
#include "spans.h"
#include "../tags/tags.h"
#include "../precision/precision.h"
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__x86_64__) && !defined(HY_SCALAR)
#include <immintrin.h>
#endif

enum { NCAT=11 }; /* reserved template records in HAYATE02 user dictionaries */
#define HASHED UINT32_C(0x80000000)
#define USER_ID UINT32_C(0x80000000)
#define NONE UINT32_MAX
#define HY_MAX_INPUT (INT32_MAX-1)

typedef struct { char magic[8]; uint32_t n, nodes, edges, words, pool, ipa; } Header;
typedef struct { uint32_t start, count, offset, width; } Node;
typedef struct { uint32_t cp, next; } Edge;
typedef struct { uint16_t left, right; int32_t cost; } Word;
typedef struct { uint32_t off[5]; } Meta;
_Static_assert(sizeof(Header)==32 && sizeof(Node)==16 && sizeof(Edge)==8 &&
               sizeof(Word)==8 && sizeof(Meta)==20 && sizeof(size_t)>=8,"requires 64-bit ABI");

enum { MIXED, TRIPLES_SPECIAL, TRIPLES_PLAIN };
typedef int (*triple_decoder)(const unsigned char *,size_t,uint32_t *,uint32_t *);
static triple_decoder select_decoder(void);
typedef struct {
    const Header *h;
    size_t size;
    const uint32_t *root;
    const Node *nodes;
    const Edge *edges;
    const Word *words;
    const Meta *meta;
    const char *pool;
} UserDict;
struct hy_model {
    triple_decoder decode3;
    hp_model *refine;
    ht_model *tags;
    UserDict user;
    bool short_units;
};

unsigned hy_abi_version(void) { return HY_ABI_VERSION; }
const char *hy_error(int code) {
    static const char *const err[]={"OK","invalid argument","invalid UTF-8","out of memory",
        "invalid model","size limit exceeded","I/O failure","thread failure"};
    return (unsigned)code<sizeof err/sizeof *err ? err[code] : "callback failed";
}
void hy_close(hy_model *m) {
    if (m) {
        if (m->user.h) munmap((void *)m->user.h,m->user.size);
        hp_destroy(m->refine);
        ht_destroy(m->tags);
        free(m);
    }
}
static int load_user(const char *path,UserDict *dict);
int hy_open(const char *refine_path,const char *tag_path,const char *user_path,hy_model **out) {
    if (!out) return HY_INVALID;
    *out=NULL;
    if (!refine_path || !tag_path) return HY_INVALID;
    hy_model *m=calloc(1,sizeof *m);
    if (!m) return HY_NOMEM;
    if (!(m->refine=hp_load(refine_path)) || !(m->tags=ht_load(tag_path))) {
        hy_close(m);
        return HY_MODEL;
    }
    if (user_path) {
        int r=load_user(user_path,&m->user);
        if (r) { hy_close(m); return r; }
    }
    m->short_units=hp_short_units(m->refine)!=0;
    m->decode3=select_decoder();
    *out=m;
    return HY_OK;
}
int hy_open_model(const char *directory,const char *name,const char *user_path,hy_model **out) {
    if (!out) return HY_INVALID;
    *out=NULL;
    if (!directory || !*directory) return HY_INVALID;
    const char *subdir="";
    if (name && strcmp(name,"juman")) {
        if (!strcmp(name,"ipadic")) subdir="/ipadic";
        else if (!strcmp(name,"unidic")) subdir="/unidic";
        else return HY_INVALID;
    }
    char ref[PATH_MAX],tag[PATH_MAX];
    int r=snprintf(ref,sizeof ref,"%s%s/refine.bin",directory,subdir);
    int t=snprintf(tag,sizeof tag,"%s%s/tags.bin",directory,subdir);
    if (r<0 || (size_t)r>=sizeof ref || t<0 || (size_t)t>=sizeof tag) return HY_SIZE;
    return hy_open(ref,tag,user_path,out);
}

void hy_prefault(const hy_model *m) {
    if (!m) return;
    if (m->user.h) hy_touch_pages(m->user.h,m->user.size);
    hp_prefault(m->refine);
    ht_prefault(m->tags);
}
const char *hy_suffix(const hy_model *m,uint32_t id,size_t *bytes) {
    return m && m->tags && bytes ? ht_line(m->tags,id,bytes) : NULL;
}
static bool validate(UserDict *m) {
    const Header *h=m->h;
    const uint16_t endian=1;
    if (*(const unsigned char *)&endian!=1 || memcmp(h->magic,"HAYATE02",8) ||
        h->nodes<=NCAT || !h->pool || !h->n || h->n>65535 || h->ipa ||
        (h->pool&3) || h->words>=USER_ID) return false;
    const size_t size=sizeof(Header)+65536*sizeof(uint32_t)+h->nodes*sizeof(Node)+
        h->edges*sizeof(Edge)+h->words*(sizeof(Word)+sizeof(Meta))+
        h->pool+sizeof(int16_t)*h->n*h->n;
    if (size!=m->size) return false;
    m->root=(const uint32_t *)(h+1);
    m->nodes=(const Node *)(m->root+65536);
    m->edges=(const Edge *)(m->nodes+h->nodes);
    m->words=(const Word *)(m->edges+h->edges);
    m->meta=(const Meta *)(m->words+h->words);
    m->pool=(const char *)(m->meta+h->words);
    if (m->pool[h->pool-1]!=0) return false;
    for (size_t i=0;i<65536;i++) if (m->root[i]>=h->nodes) return false;
    for (size_t i=0;i<h->nodes;i++) {
        Node v=m->nodes[i];
        uint32_t z=v.width&~HASHED;
        if ((v.width&HASHED) && (z<2 || (z&(z-1)))) return false;
        if (z>h->edges || v.offset>h->edges-z || v.count>h->words ||
            v.start>h->words-v.count || (i>0 && i<=NCAT && !v.count)) return false;
    }
    for (size_t i=0;i<h->edges;i++) if (m->edges[i].next>=h->nodes) return false;
    for (size_t i=0;i<h->words;i++) {
        if (m->words[i].left>=h->n || m->words[i].right>=h->n) return false;
        for (int j=0;j<5;j++) if (m->meta[i].off[j]>=h->pool) return false;
    }
    return true;
}
static int load_user(const char *path,UserDict *m) {
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    if (fd<0) return HY_IO;
    struct stat st;
    if (fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<(off_t)sizeof(Header)) {
        close(fd); return HY_MODEL;
    }
    void *ptr=mmap(NULL,st.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    if (ptr==MAP_FAILED) return HY_IO;
    m->h=ptr; m->size=st.st_size;
    return validate(m)?HY_OK:HY_MODEL;
}
int hy_get(const hy_model *m, uint32_t id, hy_features *out) {
    if (!m || !out) return HY_INVALID;
    if (!(id&USER_ID)) return ht_get(m->tags,id,out);
    const UserDict *u=&m->user;
    id&=~USER_ID;
    if (!u->h || id>=u->h->words) return HY_INVALID;
    const uint32_t *p=u->meta[id].off;
    *out=(hy_features){u->pool+p[0],u->pool+p[1],u->pool+p[2],
                      u->pool+p[3],u->pool+p[4],0};
    return HY_OK;
}

size_t hy_get_range(const hy_model *m,uint32_t first,hy_features *out,size_t capacity) {
    if (!m || !out || capacity>SIZE_MAX/sizeof *out) return 0;
    size_t n=0;
    while (n<capacity && n<=UINT32_MAX-first && !hy_get(m,first+(uint32_t)n,out+n))
        ++n;
    return n;
}

int hy_get_many(const hy_model *m,const hy_token *tokens,size_t count,hy_features *out) {
    if (!m || (count && (!tokens || !out)) || count>SIZE_MAX/sizeof *out) return HY_INVALID;
    for (size_t i=0;i<count;i++) {
        int r=hy_get(m,tokens[i].id,out+i);
        if (r) return r;
    }
    return HY_OK;
}

struct hy_worker {
    const hy_model *m;
    uint32_t *unicode,*offset;
    uint8_t *cut;
    int32_t *scores;
    hy_token *overrides;
    size_t score_cap,override_cap;
    size_t uc,xc,yc;
    hy_token *out;
    size_t oc,len;
};
static int init_buffers(hy_worker *w);
hy_worker *hy_new(const hy_model *m) {
    if (!m) return NULL;
    hy_worker *w=calloc(1,sizeof *w);
    if (!w) return NULL;
    w->m=m;
    if (init_buffers(w)) { hy_free(w); return NULL; }
    return w;
}
void hy_free(hy_worker *w) {
    if (!w) return;
    free(w->unicode); free(w->offset); free(w->cut); free(w->scores); free(w->overrides);
    free(w->out); free(w);
}
static void *grow(void *old, size_t *cap, size_t need, size_t unit) {
    size_t n=*cap?*cap:64;
    while (n<need) n+=n/2;
    void *p=realloc(old,n*unit);
    if (p) *cap=n;
    return p;
}
#define ENSURE(w,field,cap,need) do { \
    if ((need)>(w)->cap) { \
        void *tmp=grow((w)->field,&(w)->cap,(need),sizeof *(w)->field); \
        if (!tmp) return HY_NOMEM; \
        (w)->field=tmp; \
    } \
} while(0)

/* Keep the common short-document path allocation-free from the first call.
   Longer inputs grow on demand and reuse capacity. */
static int init_buffers(hy_worker *w) {
    enum { BYTES=512 };
    ENSURE(w,out,oc,BYTES);
    ENSURE(w,unicode,uc,BYTES);
    ENSURE(w,offset,xc,BYTES+1);
    ENSURE(w,cut,yc,BYTES);
    if (!w->m->short_units) ENSURE(w,scores,score_cap,BYTES);
    if (w->m->user.h) ENSURE(w,overrides,override_cap,64);
    return HY_OK;
}
int hy_key(const char *surface, size_t bytes, char *out, size_t capacity) {
    size_t n;
    return hy_key_n(surface,bytes,out,capacity,&n);
}
static inline uint32_t child(const UserDict *m, uint32_t index, uint32_t cp) {
    Node x=m->nodes[index];
    const Edge *a=m->edges+x.offset;
    uint32_t z=x.width;
    if (z&HASHED) {
        z&=~HASHED;
        unsigned shift=(unsigned)__builtin_clz(z)+1;
        uint32_t j=(cp*UINT32_C(2654435761))>>shift;
        for (uint32_t left=z;left;--left,j=(j+1)&(z-1)) {
            if (!a[j].next || a[j].cp==cp) return a[j].next;
        }
        return 0;
    }
    if (z<8) {
        for (uint32_t j=0;j<z;j++) if (a[j].cp==cp) return a[j].next;
        return 0;
    }
    uint32_t lo=0,hi=z;
    while (lo<hi) {
        uint32_t j=lo+(hi-lo)/2;
        if (a[j].cp<cp) lo=j+1; else hi=j;
    }
    return lo<z && a[lo].cp==cp ? a[lo].next : 0;
}

static inline uint32_t first(const UserDict *m,uint32_t c) {
    return c<65536 ? m->root[c] : child(m,0,c);
}
static inline bool white(uint32_t c) {
    /* Unicode White_Space. U+3000 is the only one on the triples path. */
    return c==32 || (c>=9 && c<=13) || c==0x85 || c==0xa0 || c==0x1680 ||
           (c>=0x2000 && c<=0x200a) || c==0x2028 || c==0x2029 ||
           c==0x202f || c==0x205f || c==0x3000;
}
/* Longest leftmost user spelling. Never cut inside a protected identifier,
   URL or grapheme. Use the cheapest entry to resolve duplicate spellings. */
static int user_words(hy_worker *w,size_t n,size_t *count) {
    const UserDict *u=&w->m->user;
    const uint32_t *cp=w->unicode;
    for (size_t i=0;i<n;) {
        if (i && w->cut[i-1]==HY_LOCKED) { i++; continue; }
        uint32_t v=first(u,cp[i]),chosen=0;
        size_t end=i;
        for (size_t j=i+1;v;j++) {
            Node a=u->nodes[v];
            if (a.count && w->cut[j-1]!=HY_LOCKED) { chosen=v; end=j; }
            if (j==n || !a.width || j-i>=128) break;
            v=child(u,v,cp[j]);
        }
        if (!chosen) { i++; continue; }
        Node a=u->nodes[chosen];
        uint32_t id=a.start;
        for (uint32_t k=id+1;k<a.start+a.count;k++)
            if (u->words[k].cost<u->words[id].cost) id=k;
        ENSURE(w,overrides,override_cap,*count+1);
        w->overrides[(*count)++]=(hy_token){w->offset[i],w->offset[end],id|USER_ID};
        if (i) w->cut[i-1]=1;
        memset(w->cut+i,0,end-i-1);
        w->cut[end-1]=1;
        i=end;
    }
    return HY_OK;
}

typedef struct {
    char *out;
    size_t capacity,used;
} Writer;

/* Operate on the very same final cuts used by the tagger. For uniform
   triples a speculative space is either retained or overwritten. */
static int write_run(Writer *dst,const char *text,const uint32_t *offset,
                     const uint8_t *cut,size_t n,bool triples) {
    size_t k=dst->used;
    if (triples && !k && dst->capacity>=4*n) {
        for (size_t i=0;i+1<n;i++) {
            uint32_t block;
            memcpy(&block,text+3*i,4);
            block=(block&UINT32_C(0xffffff))|UINT32_C(0x20000000);
            memcpy(dst->out+k,&block,4);
            k+=3+(cut[i]==1);
        }
        memcpy(dst->out+k,text+3*n-3,3);
        k+=3;
    } else {
        uint32_t start=offset[0];
        for (size_t i=0;i<n;i++) {
            if (cut[i]!=1) continue;
            size_t bytes=offset[i+1]-start;
            if (bytes+(k!=0)>dst->capacity-k) return HY_SIZE;
            if (k) dst->out[k++]=' ';
            memcpy(dst->out+k,text+start,bytes);
            k+=bytes;
            start=offset[i+1];
        }
    }
    dst->used=k;
    return HY_OK;
}

/* Uniform triples start at U+3000. Only FE00..FFFF and the two
   combining voicing marks may require folding, aliasing or span rules. */
static inline int label(hy_worker *w,Writer *dst,const char *text,size_t n,int uniform) {
    if (!n) return HY_OK;
    uint32_t *cp=w->unicode;
    size_t overrides=0;
    if (uniform!=TRIPLES_PLAIN) {
        size_t folded=hy_fold_run(cp,w->offset,n);
        if (folded!=n) uniform=MIXED;
        n=folded;
    }
    if (w->m->short_units) {
        /* Preserve the learned short-unit boundaries, except for explicit user entries. */
        if (hp_predict(w->m->refine,cp,n,w->cut)) return HY_MODEL;
    } else {
        ENSURE(w,scores,score_cap,n);
        if (hp_predict_scored(w->m->refine,cp,n,w->cut,w->scores)) return HY_MODEL;
        hy_reconsider(w->m->tags,text,w->offset,w->scores,n,w->cut);
        hy_repetitions(w->m->tags,text,w->offset,cp,n,w->cut);
        if (uniform!=TRIPLES_PLAIN) hy_protect_spans(cp,n,w->cut);
    }
    if (w->m->user.h) {
        int r=user_words(w,n,&overrides);
        if (r) return r;
    }
    if (dst) return write_run(dst,text,w->offset,w->cut,n,uniform!=MIXED);
    size_t first_token=w->len;
    uint32_t start=w->offset[0];
    for (size_t k=0;k<n;k++) {
        uint32_t end=w->offset[k+1];
        w->out[w->len]=(hy_token){start,end,NONE};
        start=w->cut[k]==1?end:start;
        w->len+=(w->cut[k]==1);
    }
    int r=ht_tag_variant(w->m->tags,text,w->out+first_token,w->len-first_token,
                         uniform==TRIPLES_PLAIN ? NULL : hy_alternate);
    if (r) return r;
    for (size_t j=first_token,k=0;k<overrides && j<w->len;j++)
        if (w->out[j].start==w->overrides[k].start) w->out[j].id=w->overrides[k++].id;
    return HY_OK;
}
/* Common case: one BMP character per 3 bytes. Accumulate all validity
   checks without a data-dependent branch. Slow path validates every other
   input, including overlongs, surrogates, U+2000..200A and U+3000. */
static inline int triples(const unsigned char *restrict p,size_t n,
                          uint32_t *restrict cp,uint32_t *restrict pos) {
    unsigned bad=0,special=0;
    for (size_t j=0;j<n;j++) {
        unsigned a=p[3*j], b=p[3*j+1], c=p[3*j+2];
        unsigned x=((a&15)<<12)|((b&63)<<6)|(c&63);
        bad|=(a-0xe3u>12u) | (a==0xed) | (x==0x3000);
        bad|=((b&192)^128)|((c&192)^128);
        special|=(x>=0xfe00) | (x-0x3099u<2);
        cp[j]=x;
        pos[j]=(uint32_t)(3*j);
    }
    pos[n]=(uint32_t)(3*n);
    return bad ? MIXED : special ? TRIPLES_SPECIAL : TRIPLES_PLAIN;
}

#if defined(__x86_64__) && !defined(HY_SCALAR)
/* Expand 16 UTF-8 triples (48 bytes) to as many uint32_t scalars.
   Only well-formed E3..EF sequences other than ED and U+3000 are accepted.
   Masking both ends matters for a line ending at an unmapped page. */
__attribute__((target("avx512f,avx512bw,avx512vbmi")))
static int triples_wide(const unsigned char *restrict p,size_t n,
                        uint32_t *restrict cp,uint32_t *restrict pos) {
    const __m512i index=_mm512_setr_epi32(
        0x00020100,0x00050403,0x00080706,0x000b0a09,
        0x000e0d0c,0x0011100f,0x00141312,0x00171615,
        0x001a1918,0x001d1c1b,0x00201f1e,0x00232221,
        0x00262524,0x00292827,0x002c2b2a,0x002f2e2d);
    __mmask16 bad=0,special=0;
    for (size_t i=0;i<n;i+=16) {
        unsigned len=n-i<16?(unsigned)(n-i):16;
        __mmask16 valid=(1u<<len)-1;
        __mmask64 read=(UINT64_C(1)<<(len*3))-1;
        __m512i raw=_mm512_maskz_loadu_epi8(read,p+3*i);
        __m512i v=_mm512_permutexvar_epi8(index,raw);
        __m512i a=_mm512_and_si512(v,_mm512_set1_epi32(255));
        __m512i cont=_mm512_and_si512(v,_mm512_set1_epi32(0xc0c000));
        __m512i top=_mm512_slli_epi32(_mm512_and_si512(a,_mm512_set1_epi32(15)),12);
        __m512i b=_mm512_and_si512(_mm512_srli_epi32(v,2),_mm512_set1_epi32(0xfc0));
        __m512i c=_mm512_and_si512(_mm512_srli_epi32(v,16),_mm512_set1_epi32(63));
        __m512i x=_mm512_ternarylogic_epi32(top,b,c,0xfe);
        __mmask16 err=_mm512_cmpgt_epu32_mask(_mm512_sub_epi32(a,_mm512_set1_epi32(0xe3)),
                                              _mm512_set1_epi32(12));
        err|=_mm512_cmpeq_epi32_mask(a,_mm512_set1_epi32(0xed));
        err|=_mm512_cmpneq_epi32_mask(cont,_mm512_set1_epi32(0x808000));
        err|=_mm512_cmpeq_epi32_mask(x,_mm512_set1_epi32(0x3000));
        bad|=valid&err;
        special|=_mm512_cmpge_epu32_mask(x,_mm512_set1_epi32(0xfe00));
        special|=_mm512_cmplt_epu32_mask(_mm512_sub_epi32(x,_mm512_set1_epi32(0x3099)),
                                         _mm512_set1_epi32(2));
        _mm512_mask_storeu_epi32(cp+i,valid,x);
        {
            __m512i offsets=_mm512_add_epi32(_mm512_set1_epi32((int)(3*i)),
                _mm512_setr_epi32(0,3,6,9,12,15,18,21,24,27,30,33,36,39,42,45));
            _mm512_mask_storeu_epi32(pos+i,valid,offsets);
        }
    }
    pos[n]=(uint32_t)(3*n);
    return bad ? MIXED : special ? TRIPLES_SPECIAL : TRIPLES_PLAIN;
}
#endif

static triple_decoder select_decoder(void) {
#if defined(__x86_64__) && !defined(HY_SCALAR)
    if (__builtin_cpu_supports("avx512f") && __builtin_cpu_supports("avx512bw") &&
        __builtin_cpu_supports("avx512vbmi")) return triples_wide;
#endif
    return triples;
}
/* The output format only controls tag assignment after all cuts are fixed. */
static int analyze(hy_worker *w,const char *data,size_t bytes,Writer *dst) {
    w->len=0;
    if (bytes>HY_MAX_INPUT) return HY_SIZE;
    if (!bytes) return HY_OK;
    size_t bound=bytes%3?bytes:bytes/3;
    ENSURE(w,unicode,uc,bound);
    ENSURE(w,offset,xc,bound+1);
    const unsigned char *s=(const unsigned char *)data;
    int uniform=bytes%3?MIXED:w->m->decode3(s,bound,w->unicode,w->offset);
    if (uniform==MIXED) {
        bound=bytes;
        ENSURE(w,unicode,uc,bound);
        ENSURE(w,offset,xc,bound+1);
    }
    ENSURE(w,cut,yc,bound);
    if (!dst) ENSURE(w,out,oc,bound);
    if (uniform!=MIXED) return label(w,dst,data,bound,uniform);
    uint32_t *cp=w->unicode;
    size_t n=0;
    for (size_t i=0;i<bytes;) {
        unsigned c;
        unsigned width=decode(s+i,bytes-i,&c);
        if (!width) return HY_UTF8;
        w->offset[n]=(uint32_t)i;
        if (white(c)) {
            int r=label(w,dst,data,n,MIXED);
            if (r) return r;
            n=0;
        } else cp[n++]=c;
        i+=width;
    }
    w->offset[n]=(uint32_t)bytes;
    return label(w,dst,data,n,MIXED);
}
int hy_analyze(hy_worker *w,const char *data,size_t bytes,const hy_token **tokens,size_t *count) {
    if (!w || !tokens || !count || (!data && bytes)) return HY_INVALID;
    *tokens=NULL; *count=0;
    int r=analyze(w,data,bytes,NULL);
    if (!r) { *tokens=w->out; *count=w->len; }
    return r;
}

int hy_kana_reading(const char *surface,size_t n,char *out,size_t cap) {
    return ht_reading(surface,n,out,cap);
}

int hy_wakati(hy_worker *w,const char *data,size_t bytes,
              char *out,size_t capacity,size_t *written) {
    if (!w || !written || !out || (!data && bytes)) return HY_INVALID;
    *written=0;
    Writer dst={out,capacity,0};
    int r=analyze(w,data,bytes,&dst);
    if (!r) *written=dst.used;
    return r;
}
