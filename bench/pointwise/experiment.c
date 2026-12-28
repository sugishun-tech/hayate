/* Isolated KWDLC experiment. No Hayate code, dictionary or runtime dependencies.
 * A row has eight offsets. Column 5-k votes for the boundary 5-k steps from
 * an n-gram's leftmost character in the padded, delayed output stream.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __SSE2__
#include <emmintrin.h>
#endif

enum {
    CAP = 2048, MAX_DOCS = 200000, EPOCHS = 8, SLOTS = 65536, MAX_WORD = 5,
    UNI = 0, BI = 1 << 14, TRI = BI + (1 << 16), TYPE = TRI + (1 << 16),
    BIAS = TYPE + 8 + 64 + 512 + 4096, DICT = BIAS + 1, ROWS = DICT + 3 * (MAX_WORD + 1),
    WINDOWS = 1 << 18, MAX_FEATURES = 40,
    DIRECT32 = 0, DIRECT8, TABLE, SCATTER, VECTOR, MODES
};
static const char *const names[] = {"direct_i32", "direct_i8", "types_i8", "scatter_i8", "simd_i8"};
static const int type_base[] = {TYPE, TYPE + 8, TYPE + 72, TYPE + 584};
typedef struct {
    unsigned bytes, n;
    uint8_t *utf8, *label;
} Doc;
typedef struct {
    unsigned n;
    Doc *docs;
} Corpus;
typedef struct {
    uint32_t x[CAP+8];
    uint8_t t[CAP+8], dict[CAP+8][3];
    int16_t score[CAP+16];
} Work;
typedef struct { uint32_t s[MAX_WORD]; unsigned n; } Entry;
typedef struct { unsigned n; int idx[MAX_FEATURES]; } Active;
static int32_t weight[ROWS*8], total[ROWS*8];
static int8_t quant[ROWS*8];
static int16_t types[WINDOWS];
static Entry lex[SLOTS];
static unsigned owner[SLOTS]; /* 1-based unique training sentence, zero if shared */
static unsigned size, peak;
static uint32_t seed;

static void fail(const char *s) { fprintf(stderr,"pointwise: %s\n",s); exit(1); }
static double now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) fail("clock");
    return t.tv_sec + t.tv_nsec * 1e-9;
}
static unsigned read_u32(void) {
    uint8_t b[4];
    if (fread(b,1,4,stdin)!=4) fail("missing record header");
    return b[0] + ((unsigned)b[1]<<8) + ((unsigned)b[2]<<16) + ((unsigned)b[3]<<24);
}
static Corpus read_set(void) {
    unsigned count=read_u32();
    if (!count || count>MAX_DOCS) fail("bad document count");
    Corpus c={count,calloc(count,sizeof(Doc))};
    if (!c.docs) fail("memory");
    unsigned chars=0;
    for (unsigned i=0;i<count;i++) {
        Doc *d=&c.docs[i];
        d->bytes=read_u32();
        d->n=read_u32();
        if (!d->n || d->n>CAP || d->bytes<d->n || d->bytes>d->n*4) fail("bad document");
        chars+=d->n;
        if (chars>1000000) fail("experiment expects <=1M characters per split");
        d->utf8=malloc(d->bytes + d->n);
        d->label=d->utf8 ? d->utf8+d->bytes : NULL;
        if (!d->utf8 || fread(d->utf8,1,d->bytes+d->n,stdin)!=d->bytes+d->n ||
            !d->label[d->n-1]) fail("invalid labels or data");
    }
    return c;
}
static void release(Corpus c) {
    for (unsigned i=0;i<c.n;i++) free(c.docs[i].utf8);
    free(c.docs);
}
static unsigned script(uint32_t c) {
    if (c>=0x4e00 && c<=0x9fff) return 1;
    if (c>=0x3041 && c<=0x309f) return 2;
    if ((c>=0x30a1 && c<=0x30ff && c!=0x30fb) || (c>=0xff66 && c<=0xff9f)) return 3;
    if (c>=0xff01 && c<=0xff5e) c-=0xfee0;
    if (c>='0' && c<='9') return 4;
    if ((c|32)>='a' && (c|32)<='z') return 5;
    if (c<128 || (c>=0x3000 && c<=0x3040) || c==0x30fb) return 6;
    return 7;
}
/* The same UTF-8 decode and validation run on every test iteration. */
static void prepare(const Doc *d, Work *w) {
    const uint8_t *p=d->utf8, *end=p+d->bytes;
    w->x[0]=w->x[1]=w->t[0]=w->t[1]=0;
    for (unsigned j=2;j<d->n+2;j++) {
        if (p==end) fail("short input");
        uint32_t c=*p++;
        if (c>=128) {
            if (c<194 || c>244) fail("invalid lead");
            int len=c<224?1:c<240?2:3;
            if (end-p<len) fail("truncated");
            c&=127u>>(len+1);
            for (int k=0;k<len;k++) {
                if ((*p&192)!=128) fail("bad continuation");
                c=(c<<6)|(*p++&63);
            }
            if ((len==2 && c<2048) || (len==3 && c<65536) ||
                (c>=0xd800 && c<0xe000) || c>0x10ffff) fail("invalid scalar");
        }
        w->x[j]=c+1; /* reserve zero for padding */
        w->t[j]=(uint8_t)script(c);
    }
    if (p!=end) fail("bad char count");
    for (unsigned j=d->n+2;j<d->n+8;j++) w->x[j]=w->t[j]=0;
}
static inline uint32_t extend(uint32_t h, uint32_t c) { return (h ^ c)*UINT32_C(2654435761); }
static inline unsigned uni(const uint32_t *x) { return UNI+(extend(0,x[0])>>18); }
static inline unsigned bi(const uint32_t *x) { return BI+(extend(extend(0,x[0]),x[1])>>16); }
static inline unsigned tri(const uint32_t *x) {
    return TRI+(extend(extend(extend(0,x[0]),x[1]),x[2])>>16);
}
/* Lexicon hashes use exact equality after probing. N-gram features use hashing
 * deliberately, so two distinct features can share an entire weight row. */
static Entry *lookup(const uint32_t *x,unsigned n,uint32_t h) {
    unsigned j=h>>16;
    while (lex[j].n && (lex[j].n!=n || memcmp(lex[j].s,x,n*sizeof(*x))))
        j=(j+1)&(SLOTS-1);
    return lex+j;
}
static void build_lexicon(Corpus train, Work *w) {
    for (unsigned i=0;i<train.n;i++) {
        Doc *d=&train.docs[i];
        prepare(d,w);
        for (unsigned b=0,j=0;j<d->n;j++) if (d->label[j]) {
            unsigned n=j+1-b;
            if (n>=2 && n<=MAX_WORD) {
                const uint32_t *x=w->x+b+2;
                uint32_t h=0;
                for (unsigned k=0;k<n;k++) h=extend(h,x[k]);
                Entry *e=lookup(x,n,h);
                if (!e->n) {
                    if (++size>=SLOTS*3/4) fail("lexicon too large");
                    memcpy(e->s,x,n*sizeof(*x));
                    e->n=n;
                    owner[e-lex]=i+1;
                } else if (owner[e-lex]!=i+1) owner[e-lex]=0;
            }
            b=j+1;
        }
    }
}
static inline void update(uint8_t *p,unsigned n) { if (*p<n) *p=(uint8_t)n; }
static void mark(Work *w,unsigned n,unsigned exclude) {
    memset(w->dict,0,(n+1)*sizeof(*w->dict));
    for (unsigned i=0;i+1<n;i++) {
        const uint32_t *x=w->x+i+2;
        uint32_t h=extend(0,x[0]);
        for (unsigned k=2;k<=MAX_WORD && i+k<=n;k++) {
            h=extend(h,x[k-1]);
            const Entry *e=lookup(x,k,h);
            if (!e->n || (exclude && owner[e-lex]==exclude)) continue;
            update(&w->dict[i][0],k);
            update(&w->dict[i+k][1],k);
            for (unsigned j=1;j<k;j++) update(&w->dict[i+j][2],k);
        }
    }
}

static inline void push(Active *a,unsigned row,unsigned col) { a->idx[a->n++]=(int)(8*row+col); }
static inline void chars(Active *a,const uint32_t *x) {
    for (unsigned k=0;k<6;k++) push(a,uni(x+k),5-k);
    for (unsigned k=0;k<5;k++) push(a,bi(x+k),5-k);
    for (unsigned k=0;k<4;k++) push(a,tri(x+k),5-k);
}
static inline void scripts(Active *a,const uint8_t *t) {
    push(a,BIAS,0);
    for (unsigned k=0;k<6;k++) {
        unsigned id=0;
        for (unsigned j=0;j<4 && j+k<6;j++) {
            id=8*id+t[k+j];
            push(a,type_base[j]+id,5-k);
        }
    }
}
static inline void dict_features(Active *a,const uint8_t *v) {
    for (unsigned j=0;j<3;j++) push(a,DICT+j*(MAX_WORD+1)+v[j],0);
}
static inline int dict_votes(const uint8_t *v) {
    return quant[8*(DICT+v[0])] + quant[8*(DICT+MAX_WORD+1+v[1])] +
           quant[8*(DICT+2*(MAX_WORD+1)+v[2])];
}

static void train_model(Corpus train, Work *w,int use_dict) {
    unsigned *order=malloc(train.n*sizeof(*order));
    if (!order) fail("memory");
    seed=317;
    peak=0;
    memset(weight,0,sizeof(weight));
    memset(total,0,sizeof(total));
    for (unsigned i=0;i<train.n;i++) order[i]=i;
    for (int epoch=0;epoch<EPOCHS;epoch++) {
        for (unsigned i=train.n;i>1;i--) {
            seed^=seed<<13; seed^=seed>>17; seed^=seed<<5;
            unsigned j=seed%i, tmp=order[j];
            order[j]=order[i-1]; order[i-1]=tmp;
        }
        for (unsigned i=0;i<train.n;i++) {
            Doc *d=&train.docs[order[i]];
            prepare(d,w);
            if (use_dict) mark(w,d->n,use_dict==2?order[i]+1:0);
            for (unsigned b=1;b<d->n;b++) {
                Active a={0};
                chars(&a,w->x+b-1);
                scripts(&a,w->t+b-1);
                if (use_dict) dict_features(&a,w->dict[b]);
                int64_t s=0;
                for (unsigned k=0;k<a.n;k++) s+=weight[a.idx[k]];
                int y=d->label[b-1]?1:-1;
                if (s*y<=1)
                    for (unsigned k=0;k<a.n;k++) weight[a.idx[k]]+=y;
            }
        }
        /* Snapshot averaging. The positive divisor EPOCHS does not affect sign. */
        for (unsigned j=0;j<ROWS*8;j++) total[j]+=weight[j];
    }
    free(order);
    for (unsigned j=0;j<ROWS*8;j++) if ((unsigned)abs(total[j])>peak) peak=(unsigned)abs(total[j]);
    if (!peak) fail("need at least one trainable boundary");
    for (unsigned j=0;j<ROWS*8;j++) {
        int64_t v=total[j];
        quant[j]=(int8_t)((v*127+(v<0?-(int64_t)peak:peak)/2)/peak);
    }
    for (unsigned id=0;id<WINDOWS;id++) {
        uint8_t t[6];
        for (unsigned k=0;k<6;k++) t[k]=(id>>(3*(5-k)))&7;
        Active a={0};
        scripts(&a,t);
        int s=0;
        for (unsigned k=0;k<a.n;k++) s+=quant[a.idx[k]];
        types[id]=(int16_t)s;
    }
}
static inline unsigned window(const uint8_t *t) {
    return ((unsigned)t[0]<<15) | ((unsigned)t[1]<<12) | ((unsigned)t[2]<<9) |
           ((unsigned)t[3]<<6) | ((unsigned)t[4]<<3) | t[5];
}
#ifdef __SSE2__
static inline __m128i row8(unsigned row) {
    __m128i x=_mm_setzero_si128();
    memcpy(&x,quant+8*row,8); /* Unaligned row, no vector pointer cast. */
    return _mm_unpacklo_epi8(x,_mm_cmpgt_epi8(_mm_setzero_si128(),x));
}
#endif

/* b is a 1-based boundary after b characters. y[b-1] is its Boolean label.
 * Interior windows begin at x[b-1]. A row for x[j] contributes to score[j+5-k]
 * where j=b-1+k. Thus score[b+4] contains the complete character vote.
 * A row can be accumulated unconditionally: unused columns are always zero. */
static void predict(const Doc *d,Work *w,int mode,int use_dict,uint8_t *y) {
    prepare(d,w);
    if (use_dict) mark(w,d->n,0);
    y[d->n-1]=1;
    if (mode<=TABLE) {
        for (unsigned b=1;b<d->n;b++) {
            Active a={0};
            chars(&a,w->x+b-1);
            int64_t s=0;
            if (mode==TABLE) s=types[window(w->t+b-1)];
            else scripts(&a,w->t+b-1);
            if (use_dict) dict_features(&a,w->dict[b]);
            if (mode==DIRECT32)
                for (unsigned j=0;j<a.n;j++) s+=total[a.idx[j]];
            else
                for (unsigned j=0;j<a.n;j++) s+=quant[a.idx[j]];
            y[b-1]=s>0;
        }
        return;
    }
    unsigned tid=0;
#ifdef __SSE2__
    if (mode==VECTOR) {
        __m128i pending=_mm_setzero_si128();
        for (unsigned j=0;j<d->n+4;j++) {
            const uint32_t *x=w->x+j;
            __m128i v=_mm_add_epi16(row8(uni(x)),_mm_add_epi16(row8(bi(x)),row8(tri(x))));
            pending=_mm_add_epi16(pending,v);
            tid=((tid<<3)|w->t[j])&(WINDOWS-1);
            if (j>=5) {
                int s=(int16_t)_mm_extract_epi16(pending,0)+types[tid];
                if (use_dict) s+=dict_votes(w->dict[j-4]);
                y[j-5]=s>0;
            }
            pending=_mm_srli_si128(pending,2);
        }
        return;
    }
#endif
    memset(w->score,0,(d->n+12)*sizeof(*w->score));
    for (unsigned j=0;j<d->n+4;j++) {
        const uint32_t *x=w->x+j;
        const int8_t *u=quant+8*uni(x), *p=quant+8*bi(x), *t=quant+8*tri(x);
        for (unsigned k=0;k<6;k++) w->score[j+k]+=(int16_t)(u[k]+p[k]+t[k]);
        tid=((tid<<3)|w->t[j])&(WINDOWS-1);
        if (j>=5) {
            int s=w->score[j]+types[tid];
            if (use_dict) s+=dict_votes(w->dict[j-4]);
            y[j-5]=s>0;
        }
    }
}
static void evaluate(Corpus test,Work *w,int mode,int use_dict) {
    unsigned tp=0,gold=0,pred=0,correct=0,flipped=0;
    uint8_t y[CAP],ref[CAP],raw[CAP];
    for (unsigned i=0;i<test.n;i++) {
        Doc *d=&test.docs[i];
        predict(d,w,DIRECT32,use_dict,raw);
        predict(d,w,DIRECT8,use_dict,ref);
        predict(d,w,mode,use_dict,y);
        if (mode!=DIRECT32 && memcmp(y,ref,d->n)) fail("quantized modes disagree");
        correct+=memcmp(y,d->label,d->n)==0;
        for (unsigned b=1;b<d->n;b++) {
            gold+=d->label[b-1];
            pred+=y[b-1];
            tp+=y[b-1] && d->label[b-1];
            flipped+=y[b-1]!=raw[b-1];
        }
    }
    size_t bytes=mode==DIRECT32?sizeof(total):sizeof(quant);
    if (mode>=TABLE) bytes+=sizeof(types);
    if (use_dict) bytes+=sizeof(lex);
    printf("eval %d %s %zu %u %u %u %u %u %u %u\n",use_dict,names[mode],bytes,
           peak,use_dict?size:0,tp,pred,gold,correct,flipped);
}
static volatile uint64_t sink;
static void time_mode(Corpus test,Work *w,int mode,int use_dict,unsigned loops,int round) {
    uint8_t y[CAP];
    uint64_t checksum=0;
    double start=now();
    for (unsigned k=0;k<loops;k++) {
        for (unsigned i=0;i<test.n;i++) {
            const Doc *d=&test.docs[i];
            predict(d,w,mode,use_dict,y);
            for (unsigned j=0;j<d->n;j++) checksum+=y[j];
        }
    }
    double elapsed=now()-start;
    sink=checksum;
    if (round>=0)
        printf("time %d %s %.9f %llu\n",use_dict,names[mode],elapsed,(unsigned long long)checksum);
}
int main(int argc,char **argv) {
    if (argc!=3) fail("usage: experiment rounds loops < packed_corpus");
    int rounds=atoi(argv[1]),loops=atoi(argv[2]);
    if (rounds<1 || rounds>99 || loops<1 || loops>1000) fail("rounds/loops out of range");
    Work *w=calloc(1,sizeof(*w));
    if (!w) fail("memory");
    Corpus train=read_set(),test=read_set();
    if (getc(stdin)!=EOF || ferror(stdin)) fail("trailing bytes or input error");
    int modes=VECTOR;
#ifdef __SSE2__
    modes=MODES;
#endif
    for (int use_dict=0;use_dict<=2;use_dict++) {
        double start=now();
        if (use_dict==1) build_lexicon(train,w);
        train_model(train,w,use_dict);
        printf("train %d %d %.9f\n",use_dict,EPOCHS,now()-start);
        for (int mode=0;mode<modes;mode++) evaluate(test,w,mode,use_dict);
        for (int r=-1;r<rounds;r++) {
            for (int m=0;m<modes;m++) time_mode(test,w,(m+r+1)%modes,use_dict,(unsigned)loops,r);
        }
    }
    free(w);
    release(train);
    release(test);
    return 0;
}
