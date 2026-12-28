#define _POSIX_C_SOURCE 200809L
#include "hayate.h"
#include "pages.h"
#include "utf8.h"
#include "modes.h"
#include "practical.h"
#include "spans.h"
#include "../swift/swift.h"
#include "../balanced/balanced.h"
#include "../tags/tags.h"
#include "../precision/precision.h"
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__x86_64__) && !defined(HY_SCALAR)
#include <immintrin.h>
#endif

enum { OTHER, SPACE, KANJI, SYMBOL, NUMBER, ALPHA, HIRA, KATA, KNUM, GREEK, CYRILLIC, NCAT };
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

static inline uint32_t category(uint32_t c);
typedef int (*triple_decoder)(const unsigned char *,size_t,uint32_t *,uint32_t *);
static triple_decoder select_decoder(void);
struct hy_model {
    triple_decoder decode3;
    hb_model *balanced;
    hs_model *swift;
    hp_model *refine;
    ht_model *tags;
    hy_model *user;
    hs_kernel swift_fn;
    hb_kernel balanced_fn;
    const Header *h;
    size_t size;
    const uint32_t *root;
    const Node *nodes;
    const Edge *edges;
    const Word *words;
    const Meta *meta;
    const char *pool;
    const int16_t *matrix;
    uint32_t unknown_end;
    unsigned char cat[65536];
};

const char *hy_error(int code) {
    static const char *const err[]={"OK","invalid argument","invalid UTF-8","out of memory",
        "invalid model","size limit exceeded","I/O failure","thread failure"};
    return (unsigned)code<sizeof err/sizeof *err ? err[code] : "callback failed";
}
int hy_parse_mode(const char *name, hy_mode *mode) {
    static const char *const names[]={"segment","fast","exact","full","search","point","swift","refine","balanced","swift-segment","refine-segment","balanced-segment",
                                      "practical","practical-segment"};
    if (name && mode) for (int i=0;i<=HY_PRACTICAL_SEG;i++) {
        if (!strcmp(name,names[i])) { *mode=(hy_mode)i; return HY_OK; }
    }
    return HY_INVALID;
}
void hy_close(hy_model *m) {
    if (m) {
        if (m->h) munmap((void *)m->h,m->size);
        hs_destroy(m->swift);
        hb_destroy(m->balanced);
        hp_destroy(m->refine);
        ht_destroy(m->tags);
        hy_close(m->user);
        free(m);
    }
}
int hy_open_learned(const char *swift_path,const char *refine_path,
                    const char *balanced_path,const char *tag_path,hy_model **out) {
    return hy_open_learned_with_user(swift_path,refine_path,balanced_path,tag_path,NULL,out);
}
int hy_open_learned_with_user(const char *swift_path,const char *refine_path,
                    const char *balanced_path,const char *tag_path,
                    const char *user_path,hy_model **out) {
    if (!out || (!swift_path && !refine_path && !balanced_path) ||
        (user_path && (!refine_path || !tag_path))) return HY_INVALID;
    *out=NULL;
    hy_model *m=calloc(1,sizeof *m);
    if (!m) return HY_NOMEM;
    if ((swift_path && !(m->swift=hs_load(swift_path))) ||
        (refine_path && !(m->refine=hp_load(refine_path))) ||
        (balanced_path && !(m->balanced=hb_load(balanced_path))) ||
        (tag_path && !(m->tags=ht_load(tag_path)))) {
        hy_close(m); return HY_MODEL;
    }
    if (user_path) {
        int r=hy_open(user_path,&m->user);
        /* HTAG checks that its own IDs never use the high bit. */
        if (r || m->user->h->ipa || m->user->h->words>=USER_ID) {
            hy_close(m); return r ? r : HY_MODEL;
        }
    }
    m->decode3=select_decoder();
    if (m->swift) m->swift_fn=hs_select();
    if (m->balanced) m->balanced_fn=hb_select();
    *out=m;
    return HY_OK;
}
void hy_prefault(const hy_model *m) {
    if (!m) return;
    if (m->h) hy_touch_pages(m->h,m->size);
    hs_prefault(m->swift);
    hb_prefault(m->balanced);
    hp_prefault(m->refine);
    ht_prefault(m->tags);
    if (m->user) hy_prefault(m->user);
}
void hy_prepare_rows(const hy_model *m,ht_rows *out) {
    if (m && m->tags && out) ht_prepare_rows(m->tags,out);
}
const char *hy_suffix(const hy_model *m,uint32_t id,size_t *bytes) {
    return m && m->tags && bytes ? ht_line(m->tags,id,bytes) : NULL;
}
static bool validate(hy_model *m) {
    const Header *h=m->h;
    const uint16_t endian=1;
    if (*(const unsigned char *)&endian!=1 || memcmp(h->magic,"HAYATE02",8) ||
        h->nodes<=NCAT || !h->pool || !h->n || h->n>65535 || h->ipa>1 ||
        (h->pool&3) || h->words==NONE) return false;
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
    m->matrix=(const int16_t *)(m->pool+h->pool);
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
    m->unknown_end=m->nodes[NCAT].start+m->nodes[NCAT].count;
    return true;
}
int hy_open(const char *path, hy_model **out) {
    if (!path || !out) return HY_INVALID;
    *out=NULL;
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    if (fd<0) return HY_IO;
    struct stat st;
    if (fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<(off_t)sizeof(Header)) {
        close(fd); return HY_MODEL;
    }
    void *ptr=mmap(NULL,st.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    if (ptr==MAP_FAILED) return HY_IO;
    hy_model *m=calloc(1,sizeof *m);
    if (!m) { munmap(ptr,st.st_size); return HY_NOMEM; }
    m->h=ptr; m->size=st.st_size;
    if (!validate(m)) { hy_close(m); return HY_MODEL; }
    for (unsigned i=0;i<65536;i++) m->cat[i]=(unsigned char)category(i);
    *out=m;
    return HY_OK;
}
int hy_get(const hy_model *m, uint32_t id, hy_features *out) {
    if (!m || !out || id==NONE) return HY_INVALID;
    if (m->user && (id&USER_ID)) return hy_get(m->user,id&~USER_ID,out);
    if (m->tags) return ht_get(m->tags,id,out);
    if (!m->h || id>=m->h->words) return HY_INVALID;
    const uint32_t *p=m->meta[id].off;
    *out=(hy_features){m->pool+p[0],m->pool+p[1],m->pool+p[2],
                      m->pool+p[3],m->pool+p[4],id<m->unknown_end};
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

typedef struct { uint32_t cp, byte, end, cat; } Char;
typedef struct { int64_t cost; uint32_t start, word, prev, next, right; } State;
typedef struct { int64_t cost; uint32_t row, index; } Pred;
struct hy_worker {
    const hy_model *m;
    uint32_t *unicode,*offset;
    uint8_t *cut;
    int32_t *scores;
    hy_token *overrides;
    size_t score_cap,override_cap;
    size_t uc,xc,yc;
    Char *chars;
    uint32_t *head;
    State *states;
    Pred *incoming;
    size_t ic,degree;
    hy_token *out;
    size_t cc,hc,sc,oc,used,len;
    int64_t cost;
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
    free(w->chars); free(w->head); free(w->states); free(w->incoming); free(w->out); free(w);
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
   Longer inputs and dense lattices still grow on demand and reuse capacity. */
static int init_buffers(hy_worker *w) {
    enum { BYTES=512 };
    ENSURE(w,out,oc,BYTES);
    if (w->m->h) {
        ENSURE(w,chars,cc,BYTES+1);
        ENSURE(w,head,hc,BYTES+1);
        ENSURE(w,states,sc,2*BYTES);
#ifndef HY_LINKED
        ENSURE(w,incoming,ic,64);
#endif
    } else {
        ENSURE(w,unicode,uc,BYTES+8);
        ENSURE(w,offset,xc,BYTES+1);
        ENSURE(w,cut,yc,BYTES+8);
        if (w->m->tags && w->m->refine) ENSURE(w,scores,score_cap,BYTES);
        if (w->m->user) ENSURE(w,overrides,override_cap,64);
        memset(w->unicode,0,4*sizeof *w->unicode);
    }
    return HY_OK;
}

static inline uint32_t category(uint32_t c) {
    if (c>=0x4e00 && c<=0x9fff) {
        switch(c) {
        case 0x4e00: case 0x4e8c: case 0x4e09: case 0x56db: case 0x4e94:
        case 0x516d: case 0x4e03: case 0x516b: case 0x4e5d: case 0x5341:
        case 0x767e: case 0x5343: case 0x4e07: case 0x5104: case 0x5146: return KNUM;
        default:return KANJI;
        }
    }
    if (c>=0x3041 && c<=0x309f) return HIRA;
    if ((c>=0x30a1 && c<=0x30ff && c!=0x30fb) || (c>=0xff66 && c<=0xff9f)) return KATA;
    if (c==32 || (c>=9 && c<=13) || c==0x3000 || c==0xa0 ||
        (c>=0x2000 && c<=0x200a) || c==0x2028 || c==0x2029) return SPACE;
    if ((c>=0x3400 && c<=0x4dbf) || c==0x3005 || (c>=0xf900 && c<=0xfaff) ||
        (c>=0x20000 && c<=0x323af)) return KANJI;
    if (c>=0xff01 && c<=0xff5e) c-=0xfee0;
    if (c>='0' && c<='9') return NUMBER;
    if (((c|32)>='a' && (c|32)<='z') || (c>=0xc0 && c<=0x24f)) return ALPHA;
    if (c>=0x370 && c<=0x3ff) return GREEK;
    if (c>=0x400 && c<=0x52f) return CYRILLIC;
    if (c<128 || (c>=0x2000 && c<0x3041) || c==0x30fb) return SYMBOL;
    return OTHER;
}
int hy_key_n(const char *surface, size_t bytes, char *out, size_t capacity, size_t *written) {
    if (!written) return HY_INVALID;
    if (!surface || !out || capacity<=bytes) return HY_INVALID;
    size_t j=0;
    for (size_t i=0;i<bytes;) {
        uint32_t c;
        unsigned l=decode((const unsigned char *)surface+i,bytes-i,&c);
        if (!l) return HY_UTF8;
        if (c>=0xff01 && c<=0xff5e) c-=0xfee0;
        if (c<128) out[j++]=(char)(c>='A'&&c<='Z'?c+32:c);
        else { memmove(out+j,surface+i,l); j+=l; }
        i+=l;
    }
    out[j]=0; *written=j;
    return HY_OK;
}
int hy_key(const char *surface, size_t bytes, char *out, size_t capacity) {
    size_t n;
    return hy_key_n(surface,bytes,out,capacity,&n);
}
static inline uint32_t child(const hy_model *m, uint32_t index, uint32_t cp) {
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

/* HY_MERGE keeps one witness per (end,right). All predecessors are final before use.
   Ties: earlier start, smaller word ID, then smaller predecessor right ID. */
static inline bool tie_less(const hy_worker *w, uint32_t a, uint32_t b) {
    const State *x=w->states+a, *y=w->states+b;
    if (x->right!=y->right) return x->right<y->right;
    if (x->start!=y->start) return x->start<y->start;
    return x->word<y->word;
}
#ifndef HY_LINKED
/* Each following candidate scans this contiguous projection of predecessors. */
static int prepare(hy_worker *w,uint32_t i) {
    w->degree=0;
    for (uint32_t k=w->head[i];k!=NONE;k=w->states[k].next) {
        ENSURE(w,incoming,ic,w->degree+1);
        const State *s=&w->states[k];
        w->incoming[w->degree++]=(Pred){s->cost,s->right*w->m->h->n,k};
    }
    return HY_OK;
}
#endif
static int relax(hy_worker *w, uint32_t i, uint32_t end, Node v) {
    const hy_model *m=w->m;
    if (v.count>=NONE-w->used) return HY_SIZE;
    ENSURE(w,states,sc,w->used+v.count);
    for (uint32_t id=v.start;id<v.start+v.count;id++) {
        const Word b=m->words[id];
#ifdef HY_LINKED
        const uint32_t n=m->h->n;
        int64_t best=INT64_MAX;
        uint32_t pred=NONE;
        const int16_t *col=m->matrix+b.left;
        for (uint32_t k=w->head[i]; k!=NONE;k=w->states[k].next) {
            const State *s=&w->states[k];
            int64_t val=s->cost+col[s->right*n];
            if (val<best || (val==best && tie_less(w,k,pred))) { pred=k; best=val; }
        }
#else
        const int16_t *col=m->matrix+b.left;
        const Pred *p=w->incoming;
        int64_t best=p[0].cost+col[p[0].row];
        uint32_t pred=p[0].index;
        for (size_t j=1;j<w->degree;j++) {
            int64_t val=p[j].cost+col[p[j].row];
            if (val<best || (val==best && tie_less(w,p[j].index,pred))) {
                pred=p[j].index; best=val;
            }
        }
#endif
        best+=b.cost;
        uint32_t k=w->head[end];
#ifdef HY_MERGE
        while (k!=NONE && w->states[k].right!=b.right) k=w->states[k].next;
#else
        k=NONE;
#endif
        if (k==NONE) {
            k=(uint32_t)w->used++;
            w->states[k].next=w->head[end];
            w->head[end]=k;
        } else {
            const State *old=&w->states[k];
            if (best>old->cost || (best==old->cost &&
                (i>old->start || (i==old->start && id>=old->word)))) continue;
        }
        w->states[k]=(State){best,i,id,pred,w->states[k].next,b.right};
    }
    return HY_OK;
}
static inline uint32_t first(const hy_model *m,uint32_t c) {
    return c<65536 ? m->root[c] : child(m,0,c);
}
static int exact(hy_worker *w, uint32_t begin, uint32_t end) {
    const hy_model *m=w->m;
    const Char *c=w->chars;
    w->used=1;
    ENSURE(w,states,sc,1);
    w->states[0]=(State){0,begin,NONE,NONE,NONE,0};
    memset(w->head+begin+1,0xff,(end-begin)*sizeof *w->head);
    w->head[begin]=0;
    for (uint32_t i=begin;i<end;i++) {
        if (w->head[i]==NONE) continue;
#ifndef HY_LINKED
        int status=prepare(w,i);
        if (status) return status;
#endif
        bool known=false;
        uint32_t v=first(m,c[i].cp);
        for (uint32_t j=i+1;v;j++) {
            Node a=m->nodes[v];
            if (a.count) {
                known=true;
                int r=relax(w,i,j,a);
                if (r) return r;
            }
            if (j>=end || !a.width) break;
            v=child(m,v,c[j].cp);
        }
        uint32_t k=c[i].cat;
        bool always=k==KATA || k==ALPHA || k==NUMBER || k==KNUM || k==GREEK || k==CYRILLIC;
        if (known && (!always || !m->h->ipa)) continue;
        Node u=m->nodes[k+1];
        uint32_t last=c[i].end;
        uint32_t short_end=i;
        if (k==KANJI || k==HIRA || k==KATA) short_end=last>i+2 ? i+2 : last;
        for (uint32_t j=i+1;j<=short_end;j++) {
            int r=relax(w,i,j,u);
            if (r) return r;
        }
        if (k!=KANJI && last>short_end) {
            int r=relax(w,i,last,u);
            if (r) return r;
        }
    }
    uint32_t best=NONE;
    int64_t val=INT64_MAX;
    for (uint32_t k=w->head[end];k!=NONE;k=w->states[k].next) {
        const State *s=w->states+k;
        int64_t t=s->cost+m->matrix[s->right*m->h->n];
        if (t<val || (t==val && tie_less(w,k,best))) { val=t; best=k; }
    }
    if (best==NONE) return HY_MODEL;
    w->cost+=val;
    size_t lo=w->len;
    while (best!=0) {
        State s=w->states[best];
        w->out[w->len++]=(hy_token){c[s.start].byte,c[end].byte,s.word};
        end=s.start; best=s.prev;
    }
    for (size_t hi=w->len;hi>lo+1;lo++) {
        hy_token t=w->out[lo]; w->out[lo]=w->out[--hi]; w->out[hi]=t;
    }
    return HY_OK;
}
/* Approximate, longest known prefix, locally best incoming cost. */
static void greedy(hy_worker *w, uint32_t i, uint32_t end, bool search) {
    const hy_model *m=w->m;
    const Char *c=w->chars;
    uint32_t right=0;
    while (i<end) {
        uint32_t v=first(m,c[i].cp),next=0,chosen=0;
        for (uint32_t j=i+1;v;j++) {
            Node a=m->nodes[v];
            if (a.count) { next=j; chosen=v; }
            if (j>=end || !a.width) break;
            v=child(m,v,c[j].cp);
        }
        uint32_t k=c[i].cat;
        if (!chosen || ((k==ALPHA || k==NUMBER || k==KATA) && next<c[i].end)) {
            chosen=k+1;
            next=(k==KANJI || k==HIRA) ? i+1 : c[i].end;
        }
        if (search && (k==ALPHA || k==NUMBER)) {
            uint32_t j=c[i].end;
            while (j<end) {
                if (c[j].cat==ALPHA || c[j].cat==NUMBER) { j=c[j].end; continue; }
                uint32_t x=c[j].cp;
                if (x>=0xff01 && x<=0xff5e) x-=0xfee0;
                if (x!='_' && x!='#' && x!='+') break;
                j++;
            }
            if (j>next) { next=j; chosen=ALPHA+1; }
        }
        Node a=m->nodes[chosen];
        uint32_t id=a.start;
        int64_t val=INT64_MAX;
        const int16_t *row=m->matrix+right*m->h->n;
        for (uint32_t x=a.start;x<a.start+a.count;x++) {
            Word b=m->words[x];
            int64_t t=(int64_t)b.cost+row[b.left];
            if (t<val) { val=t; id=x; }
        }
        w->out[w->len++]=(hy_token){c[i].byte,c[next].byte,id};
        right=m->words[id].right; i=next;
    }
}
/* Independent pointwise experiment, integer linear boundary classifier.
   Scores are hand specified. No dictionary candidates are used. */
static void point(hy_worker *w, uint32_t i, uint32_t end) {
    const Char *c=w->chars;
    uint32_t start=i;
    for (i++;i<=end;i++) {
        uint32_t a=c[i-1].cat, b=c[i].cat;
        int score=-3+5*(a!=b)+4*(a==SYMBOL)+4*(a==OTHER);
        if (a==HIRA || b==HIRA) {
            uint32_t x=a==HIRA?c[i-1].cp:c[i].cp;
            if (x==0x306f || x==0x304c || x==0x3092 || x==0x306e || x==0x306b ||
                x==0x3082 || x==0x3068 || x==0x3078) score+=4;
            if (a==KANJI && b==HIRA) score-=3;
        }
        if (i==end || score>0) {
            w->out[w->len++]=(hy_token){c[start].byte,c[i].byte,NONE};
            start=i;
        }
    }
}
static inline bool white(uint32_t c) {
    return c==32 || (c>=9 && c<=13) || c==0x3000 || c==0xa0 ||
           (c>=0x2000 && c<=0x200a) || c==0x2028 || c==0x2029;
}
/* Longest leftmost user spelling. Never cut inside a protected identifier,
   URL or grapheme. Use the cheapest entry to resolve duplicate spellings. */
static int user_words(hy_worker *w,size_t n,size_t *count) {
    const hy_model *u=w->m->user;
    const uint32_t *cp=w->unicode+4;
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

static inline int label(hy_worker *w,hy_mode mode,const char *text,size_t n) {
    if (!n) return HY_OK;
    uint32_t *cp=w->unicode+4;
    size_t overrides=0;
    memset(cp+n,0,4*sizeof(*cp));
    if (practical(mode)) {
        n=hy_fold_run(cp,w->offset,n);
        ENSURE(w,scores,score_cap,n);
        if (hp_predict_scored(w->m->refine,cp,n,w->cut,w->scores)) return HY_MODEL;
        hy_reconsider(w->m->tags,text,w->offset,w->scores,n,w->cut);
        hy_protect_spans(cp,n,w->cut);
        if (w->m->user) {
            int r=user_words(w,n,&overrides);
            if (r) return r;
        }
    } else if (mode==HY_SWIFT || mode==HY_SWIFT_SEG) {
        w->m->swift_fn(w->m->swift,cp,n,w->cut);
    } else if (mode==HY_BALANCED || mode==HY_BALANCED_SEG) {
        w->m->balanced_fn(w->m->balanced,cp,n,w->cut);
    } else {
        int r=hp_predict(w->m->refine,cp,n,w->cut);
        if (r) return HY_MODEL;
    }
    size_t first_token=w->len;
    uint32_t start=w->offset[0];
    for (size_t k=0;k<n;k++) {
        uint32_t end=w->offset[k+1];
        w->out[w->len]=(hy_token){start,end,NONE};
        start=w->cut[k]==1?end:start;
        w->len+=(w->cut[k]==1);
    }
    if (want_tags(mode)) {
        int r=ht_tag_variant(w->m->tags,text,w->out+first_token,w->len-first_token,
                             practical(mode)?hy_alternate:NULL);
        if (r) return r;
        for (size_t j=first_token,k=0;k<overrides && j<w->len;j++)
            if (w->out[j].start==w->overrides[k].start) w->out[j].id=w->overrides[k++].id;
    }
    return HY_OK;
}
/* Common case: one BMP character per 3 bytes. Accumulate all validity
   checks without a data-dependent branch. Slow path validates every other
   input, including overlongs, surrogates, U+2000..200A and U+3000. */
static inline int triples(const unsigned char *restrict p,size_t n,
                          uint32_t *restrict cp,uint32_t *restrict pos) {
    unsigned bad=0;
    for (size_t j=0;j<n;j++) {
        unsigned a=p[3*j], b=p[3*j+1], c=p[3*j+2];
        unsigned x=((a&15)<<12)|((b&63)<<6)|(c&63);
        bad|=(a-0xe3u>12u) | (a==0xed) | (x==0x3000);
        bad|=((b&192)^128)|((c&192)^128);
        cp[j]=x;
        if (pos) pos[j]=(uint32_t)(3*j);
    }
    if (pos) pos[n]=(uint32_t)(3*n);
    return bad==0;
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
    __mmask16 bad=0;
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
        _mm512_mask_storeu_epi32(cp+i,valid,x);
        if (pos) {
            __m512i offsets=_mm512_add_epi32(_mm512_set1_epi32((int)(3*i)),
                _mm512_setr_epi32(0,3,6,9,12,15,18,21,24,27,30,33,36,39,42,45));
            _mm512_mask_storeu_epi32(pos+i,valid,offsets);
        }
    }
    if (pos) pos[n]=(uint32_t)(3*n);
    return !bad;
}
#endif

static triple_decoder select_decoder(void) {
#if defined(__x86_64__) && !defined(HY_SCALAR)
    if (__builtin_cpu_supports("avx512f") && __builtin_cpu_supports("avx512bw") &&
        __builtin_cpu_supports("avx512vbmi")) return triples_wide;
#endif
    return triples;
}
static int learned(hy_worker *w, const char *data,size_t bytes,hy_mode mode) {
    if ((need_lexicon(mode) && !w->m->tags) ||
        ((mode==HY_SWIFT || mode==HY_SWIFT_SEG) && !w->m->swift) ||
        ((mode==HY_BALANCED || mode==HY_BALANCED_SEG) && !w->m->balanced) ||
        ((mode==HY_REFINE || mode==HY_REFINE_SEG || practical(mode)) && !w->m->refine))
        return HY_MODEL;
    if (!bytes) return HY_OK;
    ENSURE(w,unicode,uc,bytes+8);
    ENSURE(w,offset,xc,bytes+1);
    ENSURE(w,cut,yc,bytes+8);
    ENSURE(w,out,oc,bytes);
    uint32_t *cp=w->unicode+4;
    const unsigned char *s=(const unsigned char *)data;
    if (!(bytes%3) && w->m->decode3(s,bytes/3,cp,w->offset))
        return label(w,mode,data,bytes/3);
    size_t n=0;
    for (size_t i=0;i<bytes;) {
        unsigned c;
        unsigned width=decode(s+i,bytes-i,&c);
        if (!width) return HY_UTF8;
        w->offset[n]=(uint32_t)i;
        if (white(c)) {
            int r=label(w,mode,data,n);
            if (r) return r;
            n=0;
        } else cp[n++]=c;
        i+=width;
    }
    w->offset[n]=(uint32_t)bytes;
    return label(w,mode,data,n);
}
int hy_analyze(hy_worker *w, const char *data, size_t bytes, hy_mode mode,
               const hy_token **tokens, size_t *count) {
    if (!w || !tokens || !count || (!data && bytes) || (unsigned)mode>HY_PRACTICAL_SEG) return HY_INVALID;
    *tokens=NULL; *count=w->len=0; w->cost=0;
    if (bytes>HY_MAX_INPUT) return HY_SIZE;
    if (mode>=HY_SWIFT) {
        int r=learned(w,data,bytes,mode);
        if (!r) { *tokens=w->out; *count=w->len; }
        return r;
    }
    if (!w->m->h) return HY_MODEL;
    if (!bytes) return HY_OK;
    /* One pass over input. Store offsets and code points only, no text copy.
       Each like-script run records its exclusive end to avoid quadratic scans. */
    bool spaces=false;
    uint32_t n=0,run=0;
    ENSURE(w,chars,cc,bytes/3+2);
    for (size_t i=0;i<bytes;) {
        uint32_t cp;
        unsigned width=decode((const unsigned char *)data+i,bytes-i,&cp);
        if (!width) return HY_UTF8;
        ENSURE(w,chars,cc,(size_t)n+2);
        uint32_t k=cp<65536?w->m->cat[cp]:category(cp);
        spaces |= k==SPACE;
        if (n && w->chars[n-1].cat!=k)
            while (run<n) w->chars[run++].end=n;
        w->chars[n++]=(Char){cp,(uint32_t)i,0,k};
        i+=width;
    }
    while (run<n) w->chars[run++].end=n;
    w->chars[n]=(Char){0,(uint32_t)bytes,n,SPACE};
    ENSURE(w,out,oc,n);
    if (mode!=HY_FAST && mode!=HY_SEARCH && mode!=HY_POINT) { ENSURE(w,head,hc,(size_t)n+1); }
    for (uint32_t start=0;start<n;) {
        if (w->chars[start].cat==SPACE) { start=w->chars[start].end; continue; }
        uint32_t end=n;
        if (spaces) {
            end=start+1;
            while (end<n && w->chars[end].cat!=SPACE) end++;
        }
        if (mode==HY_FAST || mode==HY_SEARCH) greedy(w,start,end,mode==HY_SEARCH);
        else if (mode==HY_POINT) point(w,start,end);
        else {
            int r=exact(w,start,end);
            if (r) return r;
        }
        start=end;
    }
    *tokens=w->out; *count=w->len;
    return HY_OK;
}
int64_t hy_cost(const hy_worker *w) { return w?w->cost:0; }

int hy_kana_reading(const char *surface,size_t n,char *out,size_t cap) {
    return ht_reading(surface,n,out,cap);
}

int hy_wakati(hy_worker *w,const char *data,size_t bytes,hy_mode mode,
              char *out,size_t capacity,size_t *written) {
    if (!w || !written || !out || (!data && bytes) || (unsigned)mode>HY_PRACTICAL_SEG)
        return HY_INVALID;
    *written=0;
    if (bytes>HY_MAX_INPUT) return HY_SIZE;
    mode=segment_mode(mode);
    if (mode>=HY_SWIFT_SEG && !w->m->decode3) return HY_MODEL;
    if (mode>=HY_SWIFT_SEG && mode<=HY_BALANCED_SEG && bytes && !(bytes%3) && capacity>=bytes+bytes/3) {
        const size_t n=bytes/3;
        ENSURE(w,unicode,uc,n+8);
        ENSURE(w,cut,yc,n+8);
        uint32_t *cp=w->unicode+4;
        if (w->m->decode3((const unsigned char *)data,n,cp,NULL)) {
            if (mode==HY_SWIFT_SEG || mode==HY_BALANCED_SEG) {
                if (mode==HY_SWIFT_SEG ? !w->m->swift : !w->m->balanced) return HY_MODEL;
                memset(cp+n,0,4*sizeof(*cp));
                if (mode==HY_SWIFT_SEG) w->m->swift_fn(w->m->swift,cp,n,w->cut);
                else w->m->balanced_fn(w->m->balanced,cp,n,w->cut);
            } else if (hp_predict(w->m->refine,cp,n,w->cut)) return HY_MODEL;
            w->len=0; w->cost=0;
            size_t k=0;
            /* Each provisional space is either kept or overwritten. */
            for (size_t j=0;j+1<n;j++) {
                uint32_t block;
                memcpy(&block,data+3*j,4);
                block=(block&UINT32_C(0xffffff))|UINT32_C(0x20000000);
                memcpy(out+k,&block,4);
                k+=3+w->cut[j];
            }
            memcpy(out+k,data+bytes-3,3);
            *written=k+3;
            return HY_OK;
        }
    }
    const hy_token *tokens;
    size_t count;
    int r=hy_analyze(w,data,bytes,mode,&tokens,&count);
    if (r) return r;
    size_t k=0;
    for (size_t j=0;j<count;j++) {
        size_t size=tokens[j].end-tokens[j].start;
        if (size+(j!=0)>capacity-k) return HY_SIZE;
        if (j) out[k++]=' ';
        memcpy(out+k,data+tokens[j].start,size);
        k+=size;
    }
    *written=k;
    return HY_OK;
}
