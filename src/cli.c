#define _POSIX_C_SOURCE 200809L
#include "hayate.h"
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    const hy_model *m;
    char *buf;
    size_t cap,used;
} Printer;

static int reserve(Printer *p,size_t n) {
    if (n>SIZE_MAX/2 || p->used>SIZE_MAX/2-n) return HY_SIZE;
    if (p->used+n>p->cap) {
        size_t cap=2*(p->used+n);
        char *b=realloc(p->buf,cap);
        if (!b) return HY_NOMEM;
        p->buf=b; p->cap=cap;
    }
    return HY_OK;
}
static int flush(Printer *p) {
    if (p->used && fwrite(p->buf,1,p->used,stdout)!=p->used) return HY_IO;
    p->used=0;
    return HY_OK;
}
static int attributes(Printer *p,uint32_t id,const char *s,size_t bytes) {
    hy_features f;
    if (hy_get(p->m,id,&f)) return HY_MODEL;
    const char *v[]={f.lemma,f.pos,f.reading,f.ctype,f.cform};
    for (int j=0;j<5;j++) {
        if (j==2 && f.unknown) {
            int r=reserve(p,bytes+8);
            if (r) return r;
            char *reading=p->buf+p->used+1;
            size_t len;
            r=hy_key_n(s,bytes,reading,bytes+1,&len);
            if (r) return r;
            if (!hy_kana_reading(reading,len,reading,bytes+1)) {
                p->buf[p->used]='\t'; p->used+=len+1;
                continue;
            }
        }
        int fallback=!j && (f.unknown || !strcmp(f.lemma,"*"));
        size_t z=fallback?bytes:strlen(v[j]);
        int r=reserve(p,z+8);
        if (r) return r;
        p->buf[p->used++]='\t';
        memcpy(p->buf+p->used,fallback?s:v[j],z); p->used+=z;
    }
    p->buf[p->used++]='\t'; p->buf[p->used++]=(char)('0'+f.unknown);
    p->buf[p->used++]='\n';
    return HY_OK;
}
static int tagged(Printer *p,hy_worker *w,const char *line,size_t size) {
    const hy_token *tokens;
    size_t count;
    int r=hy_analyze(w,line,size,&tokens,&count);
    if (r) return r;
    /* Only cache the suffix. A normalized lookup may have different bytes. */
    for (size_t i=0;i<count;i++) {
        hy_token t=tokens[i];
        size_t bytes=t.end-t.start,len=0;
        const char *s=line+t.start,*suffix=hy_suffix(p->m,t.id,&len);
        if ((r=reserve(p,bytes+len+4))) return r;
        if (bytes==3) memcpy(p->buf+p->used,s,3);
        else if (bytes==6) memcpy(p->buf+p->used,s,6);
        else memcpy(p->buf+p->used,s,bytes);
        p->used+=bytes;
        if (suffix) {
            memcpy(p->buf+p->used,suffix,len);
            p->used+=len;
        } else if ((r=attributes(p,t.id,s,bytes))) return r;
    }
    if ((r=reserve(p,4))) return r;
    memcpy(p->buf+p->used,"EOS\n",4); p->used+=4;
    return HY_OK;
}
static int run(const hy_model *m,int wakati) {
    hy_worker *w=hy_new(m);
    if (!w) return HY_NOMEM;
    char *line=NULL;
    size_t cap=0;
    Printer p={.m=m};
    const int interactive=isatty(STDIN_FILENO) || isatty(STDOUT_FILENO);
    int r=reserve(&p,65536);
    ssize_t bytes;
    while (!r && (bytes=getline(&line,&cap,stdin))>=0) {
        if (bytes && line[bytes-1]=='\n') bytes--;
        if (bytes>=INT32_MAX) { r=HY_SIZE; break; }
        size_t start=p.used;
        if (wakati) {
            size_t written;
            if ((r=reserve(&p,2*(size_t)bytes+2))) break;
            r=hy_wakati(w,line,(size_t)bytes,p.buf+p.used,p.cap-p.used-1,&written);
            if (!r) {
                p.used+=written;
                p.buf[p.used++]='\n';
            }
        } else r=tagged(&p,w,line,(size_t)bytes);
        if (r) { p.used=start; break; }
        if ((interactive || p.used>=65536) && (r=flush(&p))) break;
        if (interactive && fflush(stdout)) { r=HY_IO; break; }
    }
    if (!r && !feof(stdin)) r=HY_IO;
    if (r!=HY_IO && flush(&p)) r=HY_IO;
    hy_free(w); free(line); free(p.buf);
    return r;
}
static int usage(int status) {
    fprintf(status?stderr:stdout,"hayate " HY_VERSION "\n"
        "Usage: hayate [--model juman|ipadic|unidic] [-M models] [-u user.hyd] [-w] < input.txt\n"
        "       hayate --version\n"
        "One UTF-8 document per line. Default model: juman. -w prints surfaces only.\n");
    return status;
}
int main(int argc,char **argv) {
    if (argc==2 && !strcmp(argv[1],"--version")) {
        puts("hayate " HY_VERSION);
        return 0;
    }
    const char *models=getenv("HAYATE_MODELS"),*user=NULL;
    static const struct option options[]={
        {"model",required_argument,NULL,'m'}, {0,0,0,0}
    };
    const char *name=NULL;
    int opt, wakati=0;
    while ((opt=getopt_long(argc,argv,"hwM:u:",options,NULL))!=-1) {
        if (opt=='u') user=optarg;
        else if (opt=='M') models=optarg;
        else if (opt=='m' && !name) name=optarg;
        else if (opt=='w') wakati=1;
        else return usage(opt=='h'?0:2);
    }
    if (optind!=argc) return usage(2);
    if (!name) name="juman";
#ifdef HY_SYSTEM
    if (!models) models="/usr/share/hayate/models";
#else
    if (!models) models="models";
#endif
    hy_model *m=NULL;
    int r=hy_open_model(models,name,user,&m);
    if (r) {
        fprintf(stderr,"hayate: model %s in %s%s%s: %s\n",name,models,
                user?" or ":"",user?user:"",hy_error(r));
        if (r==HY_INVALID || r==HY_SIZE) return usage(2);
        return 1;
    }
    r=run(m,wakati);
    if (fflush(stdout)) r=HY_IO;
    if (r) fprintf(stderr,"hayate: %s\n",hy_error(r));
    hy_close(m);
    return r?1:0;
}
