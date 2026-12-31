#include "hayate.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef COUNT_ALLOCATIONS
#include <stdatomic.h>
static atomic_size_t allocations;
void *__real_malloc(size_t);
void *__real_realloc(void *,size_t);
void *__real_calloc(size_t,size_t);
void *__wrap_malloc(size_t n){ ++allocations; return __real_malloc(n); }
void *__wrap_calloc(size_t a,size_t b){ ++allocations; return __real_calloc(a,b); }
void *__wrap_realloc(void *p,size_t n){ ++allocations; return __real_realloc(p,n); }
#endif
static uint32_t seed=0x726ac017;
static uint32_t rnd(void) {
    seed=seed*1664525u+1013904223u;
    return seed;
}
static void exercise(hy_worker *w,const hy_model *m,const char *p,size_t len,int valid) {
    const hy_token *tokens=NULL;
    size_t n=0;
    int r=hy_analyze(w,p,len,&tokens,&n);
    if (r) { assert(!valid && r==HY_UTF8 && !tokens && !n); return; }
    uint32_t end=0;
    for (size_t i=0;i<n;i++) {
        hy_token t=tokens[i];
        assert(t.start>=end && t.end>t.start && t.end<=len);
        assert(((unsigned char)p[t.start]&192)!=128);
        assert(t.end==len || ((unsigned char)p[t.end]&192)!=128);
        hy_features f;
        assert(!hy_get(m,t.id,&f));
        assert(f.pos && f.reading && f.ctype && f.cform && f.lemma);
        end=t.end;
    }
}
static int sink(void *ctx,hy_text x,const hy_token *t,size_t n) {
    int *line=ctx;
    const char *want[]={"猫が","", "🍵と𠮷", "終わり"};
    assert(*line<4 && x.size==strlen(want[*line]) && !memcmp(x.data,want[*line],x.size));
    if (n) assert(t[n-1].end==x.size);
    else assert(!x.size);
    ++*line;
    return 0;
}
static void streams(hy_model *m) {
    const char text[]="猫が\n\n🍵と𠮷\n終わり";
    size_t n=sizeof text-1;
    for (size_t split=0;split<=n;split++) {
        int line=0;
        hy_stream *s=hy_stream_new(m,sink,&line);
        assert(s);
        assert(!hy_feed(s,text,split,0));
        assert(!hy_feed(s,text+split,n-split,1));
        assert(line==4 && hy_feed(s,NULL,0,1)==HY_INVALID);
        hy_stream_free(s);
    }
}
static void batch(hy_model *m) {
    enum { N=130 };
    hy_text d[N];
    hy_output o[N];
    hy_token t[N][20];
    for (int i=0;i<N;i++) {
        const char *p=i%2 ? "私は学生です" : "すもももももももものうち";
        d[i]=(hy_text){p,strlen(p)};
        o[i]=(hy_output){t[i],20,0,0};
    }
    d[0]=(hy_text){"\xff",1};
    o[1].capacity=0;
    assert(!hy_batch(m,d,o,N,4));
    assert(o[0].status==HY_UTF8 && o[1].status==HY_SIZE);
    for (int i=2;i<N;i++) {
        assert(!o[i].status && o[i].count);
        assert(o[i].count==o[i%2+2].count);
        assert(!memcmp(t[i],t[i%2+2],o[i].count*sizeof(hy_token)));
    }
}
static void model_selection(void) {
    hy_model *m=NULL;
    char path[PATH_MAX+1];
    memset(path,'x',PATH_MAX);
    path[PATH_MAX]='\0';
    assert(hy_open_model(NULL,"juman",NULL,&m)==HY_INVALID && !m);
    assert(hy_open_model("",NULL,NULL,&m)==HY_INVALID && !m);
    assert(hy_open_model("models","",NULL,&m)==HY_INVALID && !m);
    assert(hy_open_model("models","../ipadic",NULL,&m)==HY_INVALID && !m);
    assert(hy_open_model("models","juman",NULL,NULL)==HY_INVALID);
    assert(hy_open_model(path,"unidic",NULL,&m)==HY_SIZE && !m);
    assert(hy_open_model("tests","unidic",NULL,&m)==HY_MODEL && !m);
    const char *names[]={NULL,"juman","ipadic","unidic"};
    const char *sample="東京で働いた。 C++ 𠮷野家";
    for (size_t i=0;i<sizeof names/sizeof *names;i++) {
        assert(!hy_open_model("models",names[i],NULL,&m));
        hy_worker *w=hy_new(m);
        assert(w);
        exercise(w,m,sample,strlen(sample),1);
        hy_free(w);
        hy_close(m);
    }
}

int main(int argc,char **argv) {
    assert(argc==2);
    model_selection();
    hy_model *m=NULL;
    assert(!hy_open("models/refine.bin","models/tags.bin",NULL,&m));
    hy_worker *w=hy_new(m);
    assert(w);
    const hy_token *t;
    size_t n;
    hy_prefault(m);
    hy_prefault(NULL);
    hy_features pair[2],first[2];
    assert(hy_get_many(NULL,NULL,0,NULL)==HY_INVALID);
    assert(!hy_get_many(m,NULL,0,NULL));
    assert(!hy_get_range(m,UINT32_MAX,pair,2));
    assert(hy_get_range(m,1,first,2)==2);
    const hy_token ids[]={{0,1,1},{1,2,2}};
    assert(!hy_get_many(m,ids,2,pair) && pair[1].lemma==first[1].lemma);
    assert(hy_get_many(m,ids,SIZE_MAX,pair)==HY_INVALID);
    assert(hy_get_many(m,NULL,1,pair)==HY_INVALID);
#ifdef COUNT_ALLOCATIONS
    size_t cold=allocations;
    exercise(w,m,"東京都で働く",strlen("東京都で働く"),1);
    assert(cold==allocations);
#endif
    const char *bad[]={"\xc0\xaf","\xc1\x81","\xf4\x90\x80\x80","\xf5\x80\x80\x80",
                       "\xed\xa0\x80","\xe0\x80\xbf","\xf0\x80\x80\xaf","\xe3\x81","\x80"};
    for (size_t i=0;i<sizeof bad/sizeof *bad;i++) {
        assert(hy_analyze(w,bad[i],strlen(bad[i]),&t,&n)==HY_UTF8);
    }
    assert(!hy_analyze(w,NULL,0,&t,&n) && !n);
    assert(hy_analyze(w,"",SIZE_MAX,&t,&n)==HY_SIZE);
    assert(hy_analyze(NULL,"",0,&t,&n)==HY_INVALID);
    streams(m);
    batch(m);
    const char *units[]={"漢","ぁ","は","山","ｶ","カ","ヾ","な","９","十","生","🔥",
                         "𠮷","\n","\t","A","+","\xf4\x8f\xbf\xbf","。","、","i","１"};
    unsigned rounds=(unsigned)strtoul(argv[1],NULL,10);
    for (unsigned j=0;j<rounds;j++) {
        char bytes[256];
        size_t len=0,items=rnd()%64;
        for (size_t k=0;k<items;k++) {
            const char *p=units[rnd()%(sizeof units/sizeof *units)];
            size_t l=strlen(p);
            memcpy(bytes+len,p,l); len+=l;
        }
        exercise(w,m,bytes,len,1);
        if (j%2 && len) bytes[rnd()%len]=(char)(rnd()>>24);
        else {
            len=rnd()%256;
            for (size_t k=0;k<len;k++) bytes[k]=(char)(rnd()>>24);
        }
        exercise(w,m,bytes,len,0);
    }
#ifdef COUNT_ALLOCATIONS
    const char *p="東京都で新しい仕事を探しています。12345 ABC すもももももももものうち";
    exercise(w,m,p,strlen(p),1);
    size_t before=allocations;
    for (int i=0;i<10000;i++) exercise(w,m,p,strlen(p),1);
    assert(before==allocations);
    printf("allocation calls after warmup = %zu (10000 analyses)\n",allocations-before);
#endif
    hy_free(w); hy_close(m);
    printf("native OK, %u valid + %u arbitrary/mutated inputs\n",rounds,rounds);
    return 0;
}
