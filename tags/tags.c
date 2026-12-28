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

typedef struct {
    char magic[8];
    uint32_t records, groups, nodes, hot, cold, bytes, base, first_cold;
} Header;
typedef struct { uint32_t hash, id; } Slot;
typedef struct { uint32_t tree, group, surface, lemma, yomi; } Entry;
typedef struct { uint32_t pos, sub, ct, cf, key[4]; } Group;
typedef struct { uint32_t column, value, yes, no; } Node;
typedef struct { uint32_t offset,length; } Line;
struct ht_model {
    const Header *h;
    size_t length;
    const uint32_t *direct;
    const Slot *hot,*cold;
    const Entry *entry;
    const Group *groups;
    const Node *nodes;
    const Line *lines;
    const char *pool;
    uint64_t hot6[32768]; /* 6 exact bytes, 16-bit ID. Misses use complete table. */
};
#define TREE UINT32_C(0x80000000)
#define MULT UINT64_C(0x9e3779b97f4a7c15)
_Static_assert(sizeof(Header)==40 && sizeof(Slot)==8 && sizeof(Entry)==20 &&
               sizeof(Group)==32 && sizeof(Node)==16 && sizeof(Line)==8 &&
               sizeof(size_t)==8,"HTAG requires a 64-bit ABI");
static int power2(uint32_t n) { return n>=2 && !(n&(n-1)); }
static int child_ok(uint32_t k,uint32_t current,uint32_t total) {
    return k&TREE ? (k&~TREE)>0 && (k&~TREE)<current : k>=3 && k<total;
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
        if (h->bytes-off<7 || m->pool[off+6] || memchr(m->pool+off,0,6)) continue;
        uint64_t key=0;
        memcpy(&key,m->pool+off,6);
        m->hot6[(key*MULT)>>49]=key|((uint64_t)(i-1)<<48);
    }
    return 1;
}
void ht_destroy(ht_model *m) {
    if (m) { munmap((void *)m->h,m->length); free(m); }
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
static uint32_t probe(const ht_model *m,const Slot *table,uint32_t size,uint32_t hash,
                      const unsigned char *p,size_t n) {
    uint32_t j=hash&(size-1);
    for (uint32_t left=size;left;left--,j=(j+1)&(size-1)) {
        Slot s=table[j];
        if (!s.id) break;
        if (s.hash!=hash) continue;
        uint32_t off=m->entry[s.id].surface;
        if (n<m->h->bytes-off && !m->pool[off+n] &&
            !memcmp(p,m->pool+off,n) && !memchr(p,0,n)) return s.id;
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
            uint64_t slot=m->hot6[(x*MULT)>>49];
            if ((slot&UINT64_C(0xffffffffffff))==x && slot) return (uint32_t)(slot>>48);
        } else if (n<=8) memcpy(&x,p,n);
        else {
            uint64_t tail;
            memcpy(&x,p,8); memcpy(&tail,p+n-8,8);
            x^=tail*MULT;
        }
        uint32_t hash=(uint32_t)(((x^((uint64_t)n<<52))*MULT)>>32);
        key=probe(m,m->hot,m->h->hot,hash,p,n);
        if (!key) key=probe(m,m->cold,m->h->cold,hash,p,n);
    }
    return key?key:(digits(p,n)?2:1);
}
int ht_tag(const ht_model *m,const char *utf8,hy_token *t,size_t count) {
    if (!m || (count && (!utf8 || !t))) return HY_INVALID;
    uint32_t last=0;
    for (size_t i=0;i<count;i++) {
        uint32_t a=t[i].start,b=t[i].end;
        if (a<last || b<=a) return HY_INVALID;
        t[i].id=lookup(m,(const unsigned char *)utf8+a,b-a);
        last=b;
    }
    uint32_t left=0,older=0;
    for (size_t i=0;i<count;i++) {
        uint32_t base=t[i].id;
        uint32_t action=base<m->h->first_cold ? m->entry[base].tree : 0;
        if (action) {
            uint32_t right=i+1<count?t[i+1].id:0;
            uint32_t context[12]={0};
            if (i) memcpy(context,m->groups[m->entry[t[i-1].id].group].key,4*sizeof(uint32_t));
            if (right) memcpy(context+4,m->groups[m->entry[right].group].key,4*sizeof(uint32_t));
            context[8]=left;
            context[9]=right;
            context[10]=older;
            context[11]=i+2<count?t[i+2].id:0;
            do {
                Node node=m->nodes[action&~TREE];
                action=node.value==context[node.column]?node.yes:node.no;
            } while (action&TREE);
            t[i].id=action;
        }
        older=left;
        left=base;
    }
    return HY_OK;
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
