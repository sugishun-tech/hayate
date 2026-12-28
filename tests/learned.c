/* Differential tests for the learned segmenters, without a labelled corpus. */
#include "hayate.h"
#include "../swift/swift.h"
#include "../balanced/balanced.h"
#include "../precision/precision.h"
#include <assert.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LEN(x) (sizeof(x)/sizeof(*(x)))
static const char balanced[]="models/balanced.bin", swift[]="models/swift.bin", refine[]="models/refine.bin", tags[]="models/tags.bin";
static const hy_mode modes[]={HY_SWIFT,HY_REFINE,HY_BALANCED,HY_SWIFT_SEG,HY_REFINE_SEG,HY_BALANCED_SEG,
                              HY_PRACTICAL,HY_PRACTICAL_SEG};

static uint32_t rnd(void) {
    static uint32_t seed=0x2d0a228f;
    seed^=seed<<13;
    seed^=seed>>17;
    seed^=seed<<5;
    return seed;
}

static int space(uint32_t c) {
    return c==32 || (c>=9 && c<=13) || c==0x3000 || c==0xa0 ||
           (c>=0x2000 && c<=0x200a) || c==0x2028 || c==0x2029;
}

static uint32_t scalar(void) {
    static const uint32_t symbols[]={
        0,1,127,128,2047,2048,0xd7ff,0xe000,0xffff,0x10000,0x10ffff,
        9,10,13,32,0xa0,0x2001,0x2028,0x2029,0x3000,0x3099,0x30fc,0xff76,
        0x304c,0x306e,0x3067,0x3059,0x305f,0x308b,0x306f,0x3002,0x3001,
        0x65e5,0x5c71,0x5408,0x20bb7,0x1f525,0xfe0f,0x200d,'A','z','0','9'
    };
    switch (rnd()%8) {
        case 0: {
            uint32_t c=rnd()%0x10f800;
            return c>=0xd800 ? c+0x800 : c;
        }
        case 1: return 0x3041+rnd()%190;
        case 2: return 0x4e00+rnd()%0x5200;
        default: return symbols[rnd()%LEN(symbols)];
    }
}

static size_t encode(char *s,uint32_t c) {
    size_t n=c<128?1:c<2048?2:c<65536?3:4;
    static const uint8_t prefix[]={0,0,0xc0,0xe0,0xf0};
    for (size_t i=n-1;i;i--,c>>=6) s[i]=(char)(0x80|(c&63));
    s[0]=(char)(prefix[n]|c);
    return n;
}

static void check_tag(const hy_model *m,hy_token t,const char *s) {
    hy_features f;
    assert(hy_get(m,t.id,&f)==HY_OK);
    assert(f.lemma && f.pos && f.reading && f.ctype && f.cform);
    assert(f.unknown==0 || f.unknown==1);
    size_t bytes=0;
    const char *line=hy_suffix(m,t.id,&bytes);
    if (!line) return;
    /* The optional preformatted output must match standard CLI formatting. */
    const char *fields[]={f.lemma,f.pos,f.reading,f.ctype,f.cform};
    size_t pos=0;
    for (size_t i=0;i<LEN(fields);i++) {
        int fallback=!i && (f.unknown || !strcmp(f.lemma,"*"));
        size_t n=fallback ? (size_t)t.end-t.start : strlen(fields[i]);
        assert(pos<bytes && line[pos++]=='\t');
        assert(n<=bytes-pos && !memcmp(line+pos,fallback?s+t.start:fields[i],n));
        pos+=n;
    }
    assert(bytes-pos==3 && line[pos]=='\t' && line[pos+1]=='0'+f.unknown && line[pos+2]=='\n');
}

/* Compare the fast writer to surfaces reconstructed from hy_analyze.
   Copy all expectations before the next call reuses the worker. */
static void writer(hy_worker *w,const char *s,size_t n,hy_mode mode,
                   const hy_token *t,size_t count,int exhaustive) {
    const size_t cap=2*n+1;
    char *want=malloc(cap);
    unsigned char *buf=malloc(cap+2);
    assert(buf && want);
    size_t len=0;
    for (size_t i=0;i<count;i++) {
        if (i) want[len++]=' ';
        size_t bytes=t[i].end-t[i].start;
        assert(bytes<=cap-len);
        memcpy(want+len,s+t[i].start,bytes);
        len+=bytes;
    }
    size_t choices[]={cap,len,len?len-1:0};
    size_t trials=exhaustive ? cap+1 : LEN(choices);
    for (size_t i=0;i<trials;i++) {
        size_t limit=exhaustive ? i : choices[i], written=SIZE_MAX;
        memset(buf,0xe9,cap+2);
        int r=hy_wakati(w,s,n,mode,(char *)buf+1,limit,&written);
        if (limit<len) assert(r==HY_SIZE && written==0);
        else assert(!r && len==written && !memcmp(buf+1,want,len));
        assert(buf[0]==0xe9);
        for (size_t j=limit+1;j<cap+2;j++) assert(buf[j]==0xe9);
    }
    free(buf);
    free(want);
}

static void writer_edges(hy_worker *w) {
    const char *cases[]={"", "　", "猫　犬", "　猫　　　犬　", "猫犬", "ABC", "猫𠮷",
        "猫\xe0\xa0\x80犬", "猫\xed\x9f\xbf犬", "猫\xe2\x80\x80犬",
        "猫\xe2\x80\xa8犬", "猫\xef\xbf\xbf犬", "猫\t犬\t犬\t", "猫と犬は可愛い。"};
    char out[8];
    size_t written;
    for (size_t i=0;i<LEN(modes);i++) {
        hy_mode mode=modes[i];
        assert(!hy_wakati(w,NULL,0,mode,out,0,&written) && !written);
        assert(hy_wakati(w,NULL,1,mode,out,sizeof out,&written)==HY_INVALID);
        assert(hy_wakati(w,"a",1,mode,NULL,sizeof out,&written)==HY_INVALID);
        assert(hy_wakati(w,"a",1,mode,out,sizeof out,NULL)==HY_INVALID);
        assert(hy_wakati(w,"",SIZE_MAX,mode,out,sizeof out,&written)==HY_SIZE);
        assert(!hy_wakati(w,"猫　犬",9,mode,out,sizeof out,&written));
        assert(written==7 && !memcmp(out,"猫 犬",7));
        for (size_t k=0;k<LEN(cases);k++) {
            const hy_token *t;
            size_t count,n=strlen(cases[k]);
            assert(!hy_analyze(w,cases[k],n,mode,&t,&count));
            writer(w,cases[k],n,mode,t,count,1);
        }
    }
}

static void invalid(hy_worker *w,const char *s,size_t n) {
    char *out=malloc(2*n+1);
    assert(out);
    for (size_t i=0;i<LEN(modes);i++) {
        hy_token marker;
        const hy_token *t=&marker;
        size_t count=123;
        assert(hy_analyze(w,s,n,modes[i],&t,&count)==HY_UTF8);
        assert(!t && !count);
        count=123;
        assert(hy_wakati(w,s,n,modes[i],out,2*n+1,&count)==HY_UTF8 && !count);
    }
    free(out);
}

/* Decode neither bytes nor offsets here. Build independent references directly
   from the generated Unicode scalars, splitting whitespace before prediction. */
enum Distribution { RUN, MIXED, TRIPLES };
static void exercise(hy_model *m,hy_worker *w,hs_model *hs,hp_model *hp,hb_model *hb,size_t n,
                     enum Distribution kind) {
    uint32_t *cp=calloc(n+8,sizeof *cp);
    size_t *offset=malloc((n+1)*sizeof *offset);
    char *s=malloc(n*4+1);
    uint8_t *a=malloc(n+2),*b=malloc(n+2),*ref=malloc(n+2);
    assert(cp && offset && s && a && b && ref);
    cp+=4;
    offset[0]=0;
    for (size_t i=0;i<n;i++) {
        if (kind==TRIPLES) cp[i]=rnd()%2 ? 0x3041+rnd()%190 : 0x4e00+rnd()%0x5200;
        else do cp[i]=scalar(); while (kind==RUN && space(cp[i]));
        offset[i+1]=offset[i]+encode(s+offset[i],cp[i]);
    }
    /* An exact-size buffer makes unintended sentinel reads visible to ASan. */
    s=realloc(s,offset[n]?offset[n]:1);
    assert(s);
    /* Four zero scalars at either end, even with N=0 or embedded U+0000.
       Guard both output ends and initialize the interiors differently. */
    memset(a,0xa5,n+2);
    memset(b,0x5a,n+2);
    memset(ref,0x33,n+2);
    hs_scalar(hs,cp,n,a+1);
    hs_predict(hs,cp,n,b+1);
    assert(!memcmp(a+1,b+1,n));
    assert(a[0]==0xa5 && a[n+1]==0xa5 && b[0]==0x5a && b[n+1]==0x5a);
    for (size_t i=0;i<n;i++) assert(a[i+1]<=1);
    if (n) assert(a[n]);
    memset(a+1,0x55,n);
    memset(b+1,0xaa,n);
    hb_scalar(hb,cp,n,a+1);
    hb_predict(hb,cp,n,b+1);
    assert(!memcmp(a+1,b+1,n));
    assert(a[0]==0xa5 && a[n+1]==0xa5 && b[0]==0x5a && b[n+1]==0x5a);
    for (int model=0;model<3;model++) {
        for (size_t i=0;i<n;) {
            if (space(cp[i])) { ++i; continue; }
            size_t j=i+1;
            while (j<n && !space(cp[j])) ++j;
            if (model!=1) {
                uint32_t *p=calloc(j-i+8,sizeof *p);
                assert(p);
                memcpy(p+4,cp+i,(j-i)*sizeof *p);
                if (!model) hs_scalar(hs,p+4,j-i,ref+i+1);
                else hb_scalar(hb,p+4,j-i,ref+i+1);
                free(p);
            } else {
                assert(!hp_predict(hp,cp+i,j-i,ref+i+1));
                /* Check block seams against differently aligned windows, each
                   shorter than one internal block with ample context. */
                if (j-i>256) for (size_t x=i;x<j;x+=191) {
                    size_t left=x==i?i:x-16;
                    size_t end=j-x<191?j:x+191;
                    size_t right=j-end<16?j:end+16;
                    uint8_t local[191+32];
                    assert(!hp_predict(hp,cp+left,right-left,local));
                    assert(!memcmp(local+(x-left),ref+x+1,end-x));
                }
            }
            assert(ref[j]==1 && ref[0]==0x33 && ref[n+1]==0x33);
            i=j;
        }
        for (int full=0;full<=1;full++) {
            hy_mode mode=modes[model+(full?0:3)];
            const hy_token *t;
            size_t count;
            assert(!hy_analyze(w,s,offset[n],mode,&t,&count));
            size_t k=0,start=0;
            for (size_t i=0;i<n;i++) {
                if (space(cp[i])) { start=i+1; continue; }
                if (!ref[i+1]) continue;
                assert(k<count && t[k].start==offset[start] && t[k].end==offset[i+1]);
                if (full) check_tag(m,t[k],s);
                else assert(t[k].id==UINT32_MAX);
                k++;
                start=i+1;
            }
            assert(k==count);
            writer(w,s,offset[n],mode,t,count,0);
        }
    }
    /* Practical still reports original scalar boundaries after folding.
       Check losslessness, tag lookups and both output paths independently. */
    const hy_token *tokens;
    size_t total;
    assert(!hy_analyze(w,s,offset[n],HY_PRACTICAL,&tokens,&total));
    hy_token *copy=malloc((total+1)*sizeof *copy);
    assert(copy);
    size_t cursor=0;
    for (size_t j=0;j<total;j++) {
        hy_token t=copy[j]=tokens[j];
        while (cursor<n && space(cp[cursor])) cursor++;
        assert(cursor<n && offset[cursor]==t.start && t.end>t.start);
        while (cursor<n && offset[cursor]<t.end) {
            assert(!space(cp[cursor]));
            cursor++;
        }
        assert(offset[cursor]==t.end);
        check_tag(m,t,s);
    }
    while (cursor<n && space(cp[cursor])) cursor++;
    assert(cursor==n);
    writer(w,s,offset[n],HY_PRACTICAL,copy,total,0);
    size_t tagged=total;
    assert(!hy_analyze(w,s,offset[n],HY_PRACTICAL_SEG,&tokens,&total) && total==tagged);
    for (size_t j=0;j<total;j++)
        assert(copy[j].start==tokens[j].start && copy[j].end==tokens[j].end && tokens[j].id==UINT32_MAX);
    free(copy);
    if (n) {
        s[rnd()%offset[n]]=(char)0xff;
        invalid(w,s,offset[n]);
    }
    free(cp-4); free(offset); free(s); free(a); free(b); free(ref);
}

static const char *const examples[]={
    "今日は天気がよかった。","1234\tリモート求人　東京","𠮷と🍵","",
    "   ", "すもももももももものうち","東京に住んでいる。","A\r"
};
enum { CAP=96 };
static void compare(const hy_token *a,size_t n,const hy_token *b,size_t k) {
    assert(n==k);
    for (size_t i=0;i<n;i++)
        assert(a[i].start==b[i].start && a[i].end==b[i].end && a[i].id==b[i].id);
}

static void batch(const hy_model *m,hy_worker *w,hy_mode mode) {
    enum { N=137 };
    hy_text in[N];
    hy_output out[N];
    hy_token buf[N][CAP];
    for (size_t i=0;i<N;i++) {
        const char *s=examples[i%LEN(examples)];
        in[i]=(hy_text){s,strlen(s)};
        out[i]=(hy_output){buf[i],CAP,0,-1};
    }
    in[0]=(hy_text){"\x80",1};
    out[1].capacity=0;
    assert(hy_batch(m,in,out,N,mode,0)==HY_INVALID);
    assert(!hy_batch(m,in,out,N,mode,4));
    assert(out[0].status==HY_UTF8 && !out[0].count);
    assert(out[1].status==HY_SIZE && out[1].count);
    for (size_t i=2;i<N;i++) {
        const hy_token *t;
        size_t n;
        assert(out[i].status==HY_OK);
        assert(!hy_analyze(w,in[i].data,in[i].size,mode,&t,&n));
        compare(out[i].tokens,out[i].count,t,n);
    }
}

typedef struct { hy_worker *w; hy_mode mode; size_t line,fail; } Lines;
static int sink(void *ctx,hy_text input,const hy_token *t,size_t n) {
    Lines *l=ctx;
    assert(l->line<LEN(examples));
    const char *s=examples[l->line++];
    assert(input.size==strlen(s) && (!input.size || !memcmp(input.data,s,input.size)));
    const hy_token *a;
    size_t count;
    assert(!hy_analyze(l->w,s,input.size,l->mode,&a,&count));
    compare(t,n,a,count);
    return l->line==l->fail ? HY_IO : HY_OK;
}
static void streams(const hy_model *m,hy_worker *w,hy_mode mode) {
    char input[LEN(examples)*(CAP+1)];
    size_t n=0;
    for (size_t i=0;i<LEN(examples);i++) {
        size_t bytes=strlen(examples[i]);
        assert(bytes<=CAP);
        if (i) input[n++]='\n';
        memcpy(input+n,examples[i],bytes);
        n+=bytes;
    }
    for (size_t split=0;split<=n;split++) {
        Lines l={w,mode,0,0};
        hy_stream *s=hy_stream_new(m,mode,sink,&l);
        assert(s);
        assert(!hy_feed(s,input,split,0));
        assert(!hy_feed(s,input+split,n-split,1));
        assert(l.line==LEN(examples) && hy_feed(s,NULL,0,1)==HY_INVALID);
        hy_stream_free(s);
    }
    Lines l={w,mode,0,2};
    hy_stream *s=hy_stream_new(m,mode,sink,&l);
    assert(s && hy_feed(s,input,n,1)==HY_IO && l.line==2);
    assert(hy_feed(s,NULL,0,1)==HY_INVALID);
    hy_stream_free(s);
    l=(Lines){w,mode,0,0};
    s=hy_stream_new(m,mode,sink,&l);
    assert(s && !hy_feed(s,"\xf0\x9f",2,0));
    assert(hy_feed(s,NULL,0,1)==HY_UTF8 && !l.line);
    hy_stream_free(s);
}

typedef struct {
    const hy_model *m;
    hy_mode mode;
    size_t n[LEN(examples)];
    hy_token expected[LEN(examples)][CAP];
} Job;
static void *thread(void *ctx) {
    Job *job=ctx;
    hy_worker *w=hy_new(job->m);
    assert(w);
    for (size_t j=0;j<512;j++) {
        size_t i=j%LEN(examples);
        const hy_token *t;
        size_t n;
        assert(!hy_analyze(w,examples[i],strlen(examples[i]),job->mode,&t,&n));
        compare(t,n,job->expected[i],job->n[i]);
    }
    hy_free(w);
    return NULL;
}
static void threads(const hy_model *m,hy_worker *w) {
    Job jobs[LEN(modes)];
    pthread_t ids[LEN(modes)];
    for (size_t j=0;j<LEN(modes);j++) {
        jobs[j].m=m;
        jobs[j].mode=modes[j];
        for (size_t i=0;i<LEN(examples);i++) {
            const hy_token *t;
            size_t n;
            assert(!hy_analyze(w,examples[i],strlen(examples[i]),modes[j],&t,&n));
            assert(n<=CAP);
            if (modes[j]<HY_SWIFT_SEG || modes[j]==HY_PRACTICAL)
                for (size_t k=0;k<n;k++) check_tag(m,t[k],examples[i]);
            jobs[j].n[i]=n;
            if (n) memcpy(jobs[j].expected[i],t,n*sizeof *t);
        }
    }
    for (size_t j=0;j<LEN(modes);j++) assert(!pthread_create(ids+j,NULL,thread,jobs+j));
    for (size_t j=0;j<LEN(modes);j++) assert(!pthread_join(ids[j],NULL));
}

static void kana(void) {
    const char s[]="ァキラひらヴのー";
    char out[sizeof s];
    assert(hy_kana_reading(s,sizeof s-1,out,sizeof s-1)==HY_SIZE);
    assert(!hy_kana_reading(s,sizeof s-1,out,sizeof out));
    assert(!strcmp(out,"ぁきらひらゔのー"));
    const char *bad[]={"","x","漢字","カ・ナ","123","あ漢","\xe3\x00\x81"};
    for (size_t i=0;i<LEN(bad);i++)
        assert(hy_kana_reading(bad[i],strlen(bad[i]),out,sizeof out)==HY_INVALID);
    assert(hy_kana_reading("\xe3\x00\x81",3,out,sizeof out)==HY_INVALID);
}

static void loading(void) {
    hy_model *m=NULL;
    assert(hy_open_learned(NULL,NULL,NULL,tags,&m)==HY_INVALID);
    assert(hy_open_learned(swift,NULL,NULL,NULL,NULL)==HY_INVALID);
    assert(hy_open_learned(refine,NULL,NULL,NULL,&m)==HY_MODEL && !m);
    assert(hy_open_learned(swift,swift,NULL,NULL,&m)==HY_MODEL && !m);
    assert(hy_open_learned(NULL,refine,NULL,swift,&m)==HY_MODEL && !m);
    assert(hy_open_learned(NULL,NULL,swift,NULL,&m)==HY_MODEL && !m);
    for (size_t i=0;i<3;i++) {
        assert(!hy_open_learned(i?NULL:swift,i==1?refine:NULL,i==2?balanced:NULL,NULL,&m));
        hy_worker *w=hy_new(m);
        assert(w);
        const hy_token *t;
        size_t n;
        assert(hy_analyze(w,"x",1,HY_FULL,&t,&n)==HY_MODEL);
        assert(hy_analyze(w,"x",1,HY_PRACTICAL,&t,&n)==HY_MODEL);
        assert(hy_analyze(w,"x",1,HY_PRACTICAL_SEG,&t,&n)==HY_MODEL);
        assert(hy_analyze(w,"x",1,modes[i],&t,&n)==HY_MODEL);
        assert(hy_analyze(w,"x",1,modes[3+(i+1)%3],&t,&n)==HY_MODEL);
        assert(!hy_analyze(w,"x",1,modes[3+i],&t,&n) && n==1);
        hy_features f;
        assert(hy_get(m,t[0].id,&f)==HY_INVALID);
        char out[12];
        assert(!hy_wakati(w,"日本",6,modes[i],out,sizeof out,&n) && n>=6);
        assert(hy_wakati(w,"日本",6,modes[3+(i+1)%3],out,sizeof out,&n)==HY_MODEL);
        hy_free(w);
        hy_close(m);
    }
}

int main(int argc,char **argv) {
    if (argc!=2) return 2;
    char *end;
    unsigned long rounds=strtoul(argv[1],&end,10);
    if (!*argv[1] || *end || rounds>UINT_MAX) return 2;
    hy_mode parsed;
    assert(!hy_parse_mode("practical",&parsed) && parsed==HY_PRACTICAL);
    assert(!hy_parse_mode("practical-segment",&parsed) && parsed==HY_PRACTICAL_SEG);
    assert(hy_parse_mode("Practical",&parsed)==HY_INVALID);
    kana();
    loading();
    hs_model *hs=hs_load(swift);
    hb_model *hb=hb_load(balanced);
    hp_model *hp=hp_load(refine);
    hy_model *m;
    assert(hs && hp && hb && !hy_open_learned(swift,refine,balanced,tags,&m));
    hy_worker *w=hy_new(m);
    assert(w);
    writer_edges(w);
    const char *bad[]={"猫\xe0\x9f\xbf犬","猫\xed\xa0\x80犬","猫\xe3\x80\xc0犬",
        "猫\xe3\xc0\x80犬","猫\xf0\x9f\x8b犬","\xc0\xaf","\xc1\x81","\xf4\x90\x80\x80","\xf5\x80\x80\x80",
        "\xed\xa0\x80","\xe0\x80\xbf","\xf0\x80\x80\xaf","\xe3\x81","\x80","\xed\xbf\xbf",
        "\xfe","\xff","\xf0\x9f\x80","a　猫\xe3\x20\x81","xyz \t\xc2"};
    for (size_t i=0;i<LEN(bad);i++) invalid(w,bad[i],strlen(bad[i]));
    for (size_t i=0;i<LEN(modes);i++) {
        const hy_token *t;
        size_t n;
        assert(!hy_analyze(w,NULL,0,modes[i],&t,&n) && !n);
        assert(hy_analyze(w,"",SIZE_MAX,modes[i],&t,&n)==HY_SIZE);
        assert(hy_analyze(w,NULL,1,modes[i],&t,&n)==HY_INVALID);
        batch(m,w,modes[i]);
        streams(m,w,modes[i]);
    }
    threads(m,w);
    const size_t lengths[]={0,1,2,3,4,5,6,7,8,15,16,17,63,64,65,255,256,257,511,512,513,65539};
    for (size_t i=0;i<LEN(lengths);i++) {
        exercise(m,w,hs,hp,hb,lengths[i],RUN);
        exercise(m,w,hs,hp,hb,lengths[i],TRIPLES);
    }
    for (unsigned long i=0;i<rounds;i++) exercise(m,w,hs,hp,hb,rnd()%96,i%4?MIXED:RUN);
    hy_free(w);
    hy_close(m);
    hp_destroy(hp);
    hb_destroy(hb);
    hs_destroy(hs);
    printf("learned OK, %lu random inputs, four learned modes, tags, threads, batch, stream\n",rounds);
    return 0;
}
