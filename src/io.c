#include "hayate.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const hy_model *m;
    const hy_text *in;
    hy_output *out;
    size_t docs;
    hy_mode mode;
    atomic_size_t cursor;
} Job;

static void *process(void *p) {
    Job *job=p;
    hy_worker *w=hy_new(job->m);
    for (;;) {
        size_t i=atomic_fetch_add_explicit(&job->cursor,1,memory_order_relaxed);
        if (i>=job->docs) break;
        hy_output *r=job->out+i;
        const hy_token *t=NULL;
        r->count=0;
        r->status=w?hy_analyze(w,job->in[i].data,job->in[i].size,job->mode,&t,&r->count):HY_NOMEM;
        if (r->status==HY_OK && r->count) {
            if (r->capacity<r->count || !r->tokens) r->status=HY_SIZE;
            else memcpy(r->tokens,t,r->count*sizeof *t);
        }
    }
    hy_free(w);
    return NULL;
}
int hy_batch(const hy_model *m, const hy_text *in, hy_output *out,
             size_t docs, hy_mode mode, unsigned threads) {
    if (!m || (docs && (!in || !out)) || threads<1 || threads>256 ||
        docs>SIZE_MAX/sizeof(hy_output) || (unsigned)mode>HY_PRACTICAL_SEG) return HY_INVALID;
    if (!docs) return HY_OK;
    if (threads>docs) threads=(unsigned)docs;
    Job j={m,in,out,docs,mode,0};
    pthread_t ids[255];
    unsigned n=0;
    for (;n+1<threads;n++) if (pthread_create(ids+n,NULL,process,&j)) break;
    process(&j);
    for (unsigned i=0;i<n;i++) pthread_join(ids[i],NULL);
    return n+1==threads ? HY_OK : HY_THREAD;
}
struct hy_stream {
    hy_worker *w;
    hy_mode mode;
    hy_sink sink;
    void *ctx;
    char *buf;
    size_t size,cap;
    int finished;
};
hy_stream *hy_stream_new(const hy_model *m, hy_mode mode, hy_sink sink, void *ctx) {
    if (!m || (unsigned)mode>HY_PRACTICAL_SEG || !sink) return NULL;
    hy_stream *s=calloc(1,sizeof *s);
    if (!s) return NULL;
    s->w=hy_new(m);
    if (!s->w) { free(s); return NULL; }
    s->mode=mode; s->sink=sink; s->ctx=ctx;
    return s;
}
void hy_stream_free(hy_stream *s) {
    if (s) { hy_free(s->w); free(s->buf); free(s); }
}
static int emit(hy_stream *s, const char *p, size_t n) {
    const hy_token *tokens;
    size_t count;
    int r=hy_analyze(s->w,p,n,s->mode,&tokens,&count);
    return r ? r : s->sink(s->ctx,(hy_text){p,n},tokens,count);
}
int hy_feed(hy_stream *s, const char *p, size_t n, int last) {
    if (!s || (!p && n) || s->finished) return HY_INVALID;
    s->finished=1; /* no retries after a partially emitted batch */
    while (n) {
        const char *nl=memchr(p,'\n',n);
        size_t chunk=nl?(size_t)(nl-p):n;
        if (chunk>INT32_MAX-1-s->size) return HY_SIZE;
        if (s->size || (!nl && !last)) {
            if (s->size+chunk>s->cap) {
                size_t cap=2*(s->size+chunk);
                void *b=realloc(s->buf,cap);
                if (!b) return HY_NOMEM;
                s->buf=b; s->cap=cap;
            }
            memcpy(s->buf+s->size,p,chunk);
            s->size+=chunk;
        }
        if (nl || last) {
            int r=s->size ? emit(s,s->buf,s->size) : emit(s,p,chunk);
            if (r) return r;
            s->size=0;
        }
        if (!nl) break;
        p=nl+1; n-=chunk+1;
    }
    if (last && s->size) return emit(s,s->buf,s->size);
    s->finished=last;
    return HY_OK;
}
