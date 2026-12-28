/* JUMAN-compatible context tagger. The decoder only sees the selected spans. */
#define _POSIX_C_SOURCE 200809L
#include "tags.h"
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../src/pages.h"

typedef struct {
    char magic[8];
    uint32_t records, groups, nodes, hot, cold, bytes, base, first_cold;
} Header;
typedef struct { uint32_t hash, id; } Slot;
typedef struct { uint32_t tree, group, surface, lemma, yomi; } Entry;
typedef struct { uint32_t pos, sub, ct, cf, key[4]; } Group;
typedef struct { uint32_t column, value, yes, no; } Node;
typedef struct { uint32_t offset,length; } Line;
/* Raw bytes, zero-padded, plus the exact length and a 16-bit base ID.
   A byte match alone would alias trailing NULs with the padding. */
typedef struct { uint64_t a; uint32_t b,packed; } Short;
enum { HOT_WORDS=64, MAX_GRAMMAR=1280, LEX_SIZE=8192, MAX_LEX=256 };
typedef struct {
    uint64_t left[MAX_GRAMMAR],right[MAX_GRAMMAR],lex[4][MAX_LEX];
    uint32_t leaf[64],n;
} Decision;

struct ht_model {
    Decision *decisions[HOT_WORDS];
    uint8_t lex[LEX_SIZE+1],used;
    const Header *h;
    size_t length;
    const uint32_t *direct;
    const Slot *hot,*cold;
    const Entry *entry;
    const Group *groups;
    const Node *nodes;
    const Line *lines;
    const char *pool;
    Short fast[65536];
};
#define TREE UINT32_C(0x80000000)
#define MULT UINT64_C(0x9e3779b97f4a7c15)
_Static_assert(sizeof(Header)==40 && sizeof(Slot)==8 && sizeof(Entry)==20 &&
               sizeof(Group)==32 && sizeof(Node)==16 && sizeof(Line)==8 &&
               sizeof(Short)==16 && sizeof(size_t)==8,"HTAG requires a 64-bit ABI");
static int power2(uint32_t n) { return n>=2 && !(n&(n-1)); }
static int child_ok(uint32_t k,uint32_t current,uint32_t total) {
    return k&TREE ? (k&~TREE)>0 && (k&~TREE)<current : k>=3 && k<total;
}
static inline uint32_t short_hash(uint64_t a,uint32_t b) {
    return (uint32_t)(((a^b)*MULT)>>48);
}

/* Give each root-to-leaf path one bit. Every test rules out all leaves
   in one child for each possible value of the tested input. At run time
   intersect six masks (two groups and four lexical IDs). Exactly one of
   the used bits survives. Unused higher bits cannot affect the first set
   bit. Bounds also limit work for deep trees and shared subtrees in an
   untrusted model. Uncompiled trees keep the ordinary decoder. */
static int trace_leaves(ht_model *m,Decision *d,uint32_t val,unsigned depth) {
    if (d->n>=64) return 0;
    if (!(val&TREE)) {
        d->leaf[d->n++]=val;
        return 1;
    }
    if (depth>=64) return 0;
    Node nd=m->nodes[val&~TREE];
    uint64_t yes=UINT64_MAX<<d->n;
    if (!trace_leaves(m,d,nd.yes,depth+1) || d->n>=64) return 0;
    uint64_t no=UINT64_MAX<<d->n;
    yes^=no;
    if (!trace_leaves(m,d,nd.no,depth+1)) return 0;
    if (d->n<64) no^=UINT64_MAX<<d->n;
    if (nd.column<8) {
        uint64_t *array=nd.column<4 ? d->left:d->right;
        for (uint32_t i=0;i<=m->h->groups;i++) {
            uint32_t test=i? m->groups[i-1].key[nd.column&3]:0;
            array[i]&=~(test==nd.value?no:yes);
        }
    } else {
        /* Class 0 represents IDs not tested by any compiled tree. Future
           classes already have the same masks as class 0 in older trees. */
        if (nd.value>=LEX_SIZE) return 0;
        if (!m->lex[nd.value]) {
            if (m->used>=MAX_LEX-1) return 0;
            m->lex[nd.value]=++m->used;
        }
        uint64_t *array=d->lex[nd.column-8];
        for (unsigned i=0;i<MAX_LEX;i++)
            array[i]&=~(m->lex[nd.value]==i ? no : yes);
    }
    return 1;
}
static void compile_decisions(ht_model *m) {
    if (m->h->groups>=MAX_GRAMMAR) return;
    for (uint32_t id=1;id<HOT_WORDS && id<m->h->first_cold;id++) {
        if (!m->entry[id].tree) continue;
        Decision *d=malloc(sizeof(*d));
        if (!d) return;
        memset(d,255,sizeof(*d));
        d->n=0;
        if (!trace_leaves(m,d,m->entry[id].tree,0)) free(d);
        else m->decisions[id]=d;
    }
}
static inline uint8_t lex_class(const ht_model *m,uint32_t i) {
    return m->lex[i<LEX_SIZE?i:LEX_SIZE];
}

static int validate(ht_model *m) {
    const Header *h=m->h;
    const uint16_t one=1;
    if (!*(const unsigned char *)&one || memcmp(h->magic,"HTAG0001",8) ||
        !power2(h->hot) || !power2(h->cold) || !h->groups || !h->nodes || !h->bytes ||
        h->records>=TREE || h->nodes>=TREE || h->first_cold<3 || h->first_cold>h->base ||
        h->base>h->records) return 0;
    uint32_t lines=h->records-h->base+h->first_cold;
    size_t n=sizeof(*h)+65536*sizeof(uint32_t)+((size_t)h->hot+h->cold)*sizeof(Slot)+
        h->records*sizeof(Entry)+h->groups*sizeof(Group)+h->nodes*sizeof(Node)+
        lines*sizeof(Line)+h->bytes;
    if (n!=m->length) return 0;
    m->direct=(const uint32_t *)(h+1);
    m->hot=(const Slot *)(m->direct+65536);
    m->cold=m->hot+h->hot;
    m->entry=(const Entry *)(m->cold+h->cold);
    m->groups=(const Group *)(m->entry+h->records);
    m->nodes=(const Node *)(m->groups+h->groups);
    m->lines=(const Line *)(m->nodes+h->nodes);
    m->pool=(const char *)(m->lines+lines);
    if (m->pool[h->bytes-1]) return 0;
    for (size_t i=0;i<65536;i++) if (m->direct[i]>=h->base) return 0;
    for (size_t i=0;i<(size_t)h->hot+h->cold;i++)
        if (m->hot[i].id>=h->base) return 0;
    for (size_t i=0;i<h->records;i++) {
        Entry e=m->entry[i];
        if (e.group>=h->groups || e.surface>=h->bytes || e.lemma>=h->bytes ||
            e.yomi>=h->bytes || (e.tree && (!(e.tree&TREE) || !(e.tree&~TREE) ||
            (e.tree&~TREE)>=h->nodes))) return 0;
    }
    for (size_t i=0;i<h->groups;i++) {
        Group g=m->groups[i];
        if (g.pos>=h->bytes || g.sub>=h->bytes || g.ct>=h->bytes || g.cf>=h->bytes) return 0;
    }
    for (uint32_t i=1;i<h->nodes;i++) {
        Node t=m->nodes[i];
        if (t.column>=12 || !child_ok(t.yes,i,h->records) ||
            !child_ok(t.no,i,h->records)) return 0;
    }
    for (size_t i=0;i<lines;i++) {
        Line f=m->lines[i];
        if (f.offset>=h->bytes || f.length>h->bytes-f.offset) return 0;
    }
    uint32_t stop=h->first_cold<65536 ? h->first_cold:65536;
    /* Place frequent words last so they win collisions. A tagger remains
       correct even if all entries miss this accelerator. */
    for (uint32_t i=stop;i>3;i--) {
        uint32_t off=m->entry[i-1].surface;
        const char *p=m->pool+off;
        size_t len=strnlen(p,h->bytes-off<13?h->bytes-off:13);
        if (len>12 || len<3 || len%3 || len==h->bytes-off) continue;
        Short item={.packed=(i-1)|((uint32_t)len<<16)};
        memcpy(&item,p,len);
        m->fast[short_hash(item.a,item.b)]=item;
    }
    return 1;
}
void ht_prefault(const ht_model *m) {
    if (m) hy_touch_pages(m->h, m->length);
}
void ht_destroy(ht_model *m) {
    if (!m) return;
    for (size_t i=0;i<HOT_WORDS;i++) free(m->decisions[i]);
    munmap((void *)m->h,m->length);
    free(m);
}
ht_model *ht_load(const char *path) {
    if (!path) return NULL;
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    if (fd<0) return NULL;
    struct stat st;
    if (fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<(off_t)sizeof(Header)) {
        close(fd); return NULL;
    }
    void *p=mmap(NULL,st.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    if (p==MAP_FAILED) return NULL;
    ht_model *m=calloc(1,sizeof(*m));
    if (!m) { munmap(p,st.st_size); return NULL; }
    m->h=p; m->length=st.st_size;
    if (!validate(m)) { ht_destroy(m); return NULL; }
    compile_decisions(m);
    return m;
}
int ht_get(const ht_model *m,uint32_t id,hy_features *out) {
    if (!m || !id || id>=m->h->records || !out) return HY_INVALID;
    const Entry *e=m->entry+id;
    const Group *g=m->groups+e->group;
    *out=(hy_features){m->pool+e->lemma,m->pool+g->pos,m->pool+e->yomi,
                       m->pool+g->ct,m->pool+g->cf,id<3};
    return HY_OK;
}
const char *ht_subpos(const ht_model *m,uint32_t id) {
    if (!m || !id || id>=m->h->records) return NULL;
    return m->pool+m->groups[m->entry[id].group].sub;
}
const char *ht_line(const ht_model *m,uint32_t id,size_t *len) {
    if (!m || !len || id<3 || id>=m->h->records) return NULL;
    if (id>=m->h->first_cold) {
        if (id<m->h->base) return NULL;
        id=id-m->h->base+m->h->first_cold;
    }
    Line line=m->lines[id];
    if (!line.length) return NULL;
    *len=line.length;
    return m->pool+line.offset;
}
static int matches(const ht_model *m,uint32_t id,const unsigned char *p,size_t n) {
    uint32_t off=m->entry[id].surface;
    return n<m->h->bytes-off && !m->pool[off+n] &&
           !memcmp(p,m->pool+off,n) && !memchr(p,0,n);
}
static uint32_t probe(const ht_model *m,const Slot *table,uint32_t size,uint32_t hash,
                      const unsigned char *p,size_t n) {
    uint32_t j=hash&(size-1);
    for (uint32_t left=size;left;left--,j=(j+1)&(size-1)) {
        Slot s=table[j];
        if (!s.id) break;
        if (s.hash!=hash) continue;
        if (matches(m,s.id,p,n)) return s.id;
    }
    return 0;
}
static int digits(const unsigned char *p,size_t n) {
    while (n) {
        if (*p>='0' && *p<='9') {p++; n--;}
        else if (n>=3 && p[0]==0xef && p[1]==0xbc && p[2]>=0x90 && p[2]<=0x99) {
            p+=3; n-=3;
        } else return 0;
    }
    return 1;
}
static uint32_t lookup(const ht_model *m,const unsigned char *p,size_t n) {
    uint32_t key;
    if (n==3 && p[0]>=0xe0 && p[0]<0xf0) {
        key=m->direct[((p[0]&15)<<12)|((p[1]&63)<<6)|(p[2]&63)];
    } else {
        uint64_t x=0;
        if (n==6) {
            uint32_t low;
            uint16_t high;
            memcpy(&low,p,4); memcpy(&high,p+4,2);
            x=low|((uint64_t)high<<32);
        } else if (n<=8) memcpy(&x,p,n);
        else {
            uint64_t tail;
            memcpy(&x,p,8); memcpy(&tail,p+n-8,8);
            x^=tail*MULT;
        }
        uint32_t hash=(uint32_t)(((x^((uint64_t)n<<52))*MULT)>>32);
        /* Start both independent memory reads before chasing collisions. */
        Slot hot=m->hot[hash&(m->h->hot-1)];
        Slot cold=m->cold[hash&(m->h->cold-1)];
        key=hot.hash==hash ? hot.id : (cold.hash==hash ? cold.id : 0);
        if (key && matches(m,key,p,n)) return key;
        key=probe(m,m->hot,m->h->hot,hash,p,n);
        if (!key) key=probe(m,m->cold,m->h->cold,hash,p,n);
    }
    return key?key:(digits(p,n)?2:1);
}
int ht_evidence(const ht_model *m,const char *surface,size_t n) {
    uint32_t id=lookup(m,(const unsigned char *)surface,n);
    return id<3 ? 0 : id<m->h->first_cold ? 2 : 1;
}
static uint32_t ordinary(const ht_model *m,uint32_t base,uint32_t prev,uint32_t left,uint32_t right,
                          uint32_t older,uint32_t further) {
    uint32_t action=m->entry[base].tree;
    uint32_t context[12]={0};
    if (prev) memcpy(context,m->groups[m->entry[prev].group].key,4*sizeof(uint32_t));
    if (right) memcpy(context+4,m->groups[m->entry[right].group].key,4*sizeof(uint32_t));
    context[8]=left;
    context[9]=right;
    context[10]=older;
    context[11]=further;
    do {
        Node node=m->nodes[action&~TREE];
        action=node.value==context[node.column]?node.yes:node.no;
    } while (action&TREE);
    return action;
}
int ht_tag_variant(const ht_model *m,const char *utf8,hy_token *t,size_t count,ht_alias alternate) {
    if (!m || (count && (!utf8 || !t))) return HY_INVALID;
    if (!count) return HY_OK;
    uint32_t last=0,end=t[count-1].end;
    if (t[0].start>=end) return HY_INVALID;
    const unsigned char *p=(const unsigned char *)utf8;
    /* Compare 12 bytes at a time without ever reading beyond the input.
       The tail copy supplies zero padding for the last 12 positions. */
    static const uint64_t masks[][2]={
        [3]={0xffffff,0}, [6]={0xffffffffffff,0},
        [9]={UINT64_MAX,0xff}, [12]={UINT64_MAX,0xffffffff}
    };
    unsigned char tail[24]={0};
    size_t head=end<12?0:end-12;
    memcpy(tail,p+head,end-head);
    /* First issue independent table lookups for a block. Defer all misses
       (including out-of-range lengths) to the full dictionary. */
    for (size_t offset=0;offset<count;) {
        size_t n=count-offset<64?count-offset:64;
        uint64_t miss=0;
        for (size_t j=0;j<n;j++) {
            size_t i=j+offset;
            uint32_t a=t[i].start,b=t[i].end;
            if (a<last || b<=a || b>end) return HY_INVALID;
            uint32_t len=b-a;
            size_t mask=len<=12?len:0;
            const unsigned char *q=a>=head?tail+(a-head):p+a;
            uint64_t x;
            uint32_t y;
            memcpy(&x,q,8); memcpy(&y,q+8,4);
            x&=masks[mask][0]; y&=(uint32_t)masks[mask][1];
            Short s=m->fast[short_hash(x,y)];
            uint64_t bad=(s.a^x) | (s.b^y) | ((s.packed>>16)^len);
            miss|=(uint64_t)!!bad<<j;
            t[i].id=s.packed&0xffff;
            last=b;
        }
        while (miss) {
            size_t i=offset+(unsigned)__builtin_ctzll(miss);
            const unsigned char *word=p+t[i].start;
            size_t bytes=t[i].end-t[i].start;
            t[i].id=lookup(m,word,bytes);
            if (alternate && t[i].id<3) {
                char buf[192];
                size_t len=alternate((const char *)word,bytes,buf,sizeof buf);
                if (len && len<=sizeof buf)
                    t[i].id=lookup(m,(const unsigned char *)buf,len);
            }
            miss&=miss-1;
        }
        offset+=n;
    }
    /* Resolve only ambiguous words, from left to right. Grammatical
       context uses the resolved previous token, lexical tests use the
       original surface IDs even across a 64-token block boundary. */
    uint32_t bases[66]={0};
    for (size_t offset=0;offset<count;) {
        size_t n=count-offset<64?count-offset:64;
        uint64_t trees=0;
        for (size_t j=0;j<n;j++) {
            uint32_t id=t[offset+j].id;
            bases[j+2]=id;
            trees|=(uint64_t)((id<m->h->first_cold) & (m->entry[id].tree>>31))<<j;
        }
        while (trees) {
            size_t j=(unsigned)__builtin_ctzll(trees);
            trees&=trees-1;
            size_t i=offset+j;
            uint32_t base=bases[j+2],prev=i?t[i-1].id:0;
            uint32_t right=i+1<count?t[i+1].id:0;
            uint32_t further=i+2<count?t[i+2].id:0;
            uint32_t left=bases[j+1],older=bases[j];
            const Decision *d=base<HOT_WORDS ? m->decisions[base]:NULL;
            if (d) {
                uint64_t viable=d->left[prev?1+m->entry[prev].group:0] &
                    d->right[right?1+m->entry[right].group:0] &
                    d->lex[0][lex_class(m,left)] & d->lex[1][lex_class(m,right)] &
                    d->lex[2][lex_class(m,older)] & d->lex[3][lex_class(m,further)];
                t[i].id=d->leaf[__builtin_ctzll(viable)];
            } else {
                t[i].id=ordinary(m,base,prev,left,right,older,further);
            }
        }
        bases[0]=bases[n];
        bases[1]=bases[n+1];
        offset+=n;
    }
    return HY_OK;
}

int ht_tag(const ht_model *m,const char *utf8,hy_token *t,size_t count) {
    return ht_tag_variant(m,utf8,t,count,NULL);
}

int ht_reading(const char *surface,size_t n,char *out,size_t cap) {
    if (!surface || !out || !n || n%3) return HY_INVALID;
    if (cap<=n) return HY_SIZE;
    const unsigned char *p=(const unsigned char *)surface;
    for (size_t i=0;i<n;i+=3) {
        if (p[i]!=0xe3 || (p[i+1]&0xc0)!=0x80 || (p[i+2]&0xc0)!=0x80)
            return HY_INVALID;
        unsigned cp=0x3000u+((p[i+1]&63u)<<6)+(p[i+2]&63u);
        if (cp>=0x30a1 && cp<=0x30f6) cp-=96;
        else if ((cp<0x3041 || cp>0x3096) && cp!=0x30fc) return HY_INVALID;
        out[i]=(char)0xe3;
        out[i+1]=(char)(0x80|((cp>>6)&63));
        out[i+2]=(char)(0x80|(cp&63));
    }
    out[n]=0;
    return HY_OK;
}

/* A private formatting plan for the CLI. Keep the first few thousand
   frequent forms and context variants, with a bounded memory footprint. */
void ht_prepare_rows(const ht_model *m,ht_rows *out) {
    out->base=m->h->base;
    uint32_t hot=m->h->first_cold<HT_HOT?m->h->first_cold:HT_HOT;
    uint32_t extra=m->h->records-m->h->base;
    if (extra>HT_EXTRA) extra=HT_EXTRA;
    for (uint32_t j=0;j<hot+extra;j++) {
        uint32_t id=j<hot?j:m->h->base+(j-hot);
        size_t n;
        const char *tail=ht_line(m,id,&n);
        if (!tail || n>=sizeof out->rows[0].data) continue;
        const char *s=m->pool+m->entry[id].surface;
        size_t z=strnlen(s,sizeof out->rows[0].data-n+1);
        if (z+n>sizeof out->rows[0].data) continue;
        ht_row *r=out->rows+(j<hot?j:HT_HOT+(j-hot));
        memcpy(r->data,s,z);
        memcpy(r->data+z,tail,n);
        r->len=(uint8_t)(z+n);
    }
}
