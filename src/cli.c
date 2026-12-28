#define _POSIX_C_SOURCE 200809L
#include "hayate.h"
#include "modes.h"
#include "../tags/tags.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    const hy_model *m;
    hy_mode mode;
    int wakati;
    ht_rows *plan;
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
static int print_line(void *ctx,hy_text text,const hy_token *tokens,size_t count) {
    Printer *p=ctx;
    int search=p->mode==HY_SEARCH;
    int simple=p->wakati || p->mode==HY_SEGMENT || p->mode==HY_POINT || (p->mode>=HY_SWIFT && !want_tags(p->mode)) || search;
    p->used=0;
    int r=reserve(p,text.size+count+5);
    if (r) return r;
    for (size_t i=0;i<count;i++) {
        hy_token t=tokens[i];
        if (p->plan) {
            uint32_t j=t.id;
            if (j>=p->plan->base) j=HT_HOT+(j-p->plan->base);
            else if (j>=HT_HOT) j=0;
            if (j<HT_HOT+HT_EXTRA && p->plan->rows[j].len) {
                const ht_row *row=p->plan->rows+j;
                if ((r=reserve(p,sizeof *row+4))) return r;
                /* The next word or EOS overwrites the unused tail. */
                memcpy(p->buf+p->used,row,sizeof *row);
                p->used+=row->len;
                continue;
            }
        }
        const char *s=text.data+t.start;
        size_t bytes=t.end-t.start;
        if (simple && i) p->buf[p->used++]=' ';
        if (search) {
            size_t n=0;
            r=hy_key_n(s,bytes,p->buf+p->used,p->cap-p->used,&n);
            if (r) return r;
            p->used+=n;
            continue;
        }
        if (!simple && (r=reserve(p,bytes))) return r;
        if (bytes==3) memcpy(p->buf+p->used,s,3);
        else if (bytes==6) memcpy(p->buf+p->used,s,6);
        else memcpy(p->buf+p->used,s,bytes);
        p->used+=bytes;
        if (!simple) {
            size_t zbytes;
            const char *suffix=hy_suffix(p->m,t.id,&zbytes);
            if (suffix) {
                if ((r=reserve(p,zbytes+4))) return r;
                memcpy(p->buf+p->used,suffix,zbytes);
                p->used+=zbytes;
                continue;
            }
            hy_features f;
            if (hy_get(p->m,t.id,&f)) return HY_MODEL;
            const char *v[]={f.lemma,f.pos,f.reading,f.ctype,f.cform};
            for (int j=0;j<5;j++) {
                if (j==2 && f.unknown && p->mode>=HY_SWIFT) {
                    if ((r=reserve(p,bytes+8))) return r;
                    char *reading=p->buf+p->used+1;
                    const char *source=s;
                    size_t len=bytes;
                    if (p->mode==HY_PRACTICAL) {
                        r=hy_practical_key_n(s,bytes,reading,bytes+1,&len);
                        if (r) return r;
                        source=reading;
                    }
                    if (!hy_kana_reading(source,len,reading,bytes+1)) {
                        p->buf[p->used]='\t'; p->used+=len+1;
                        continue;
                    }
                }
                int fallback=!j && (f.unknown || !strcmp(f.lemma,"*"));
                size_t z=fallback?bytes:strlen(v[j]);
                if ((r=reserve(p,z+8))) return r;
                p->buf[p->used++]='\t';
                memcpy(p->buf+p->used,fallback?s:v[j],z); p->used+=z;
            }
            p->buf[p->used++]='\t'; p->buf[p->used++]=(char)('0'+f.unknown);
            p->buf[p->used++]='\n';
        }
    }
    if (simple) p->buf[p->used++]='\n';
    else { memcpy(p->buf+p->used,"EOS\n",4); p->used+=4; }
    return fwrite(p->buf,1,p->used,stdout)==p->used?HY_OK:HY_IO;
}
/* Preserve the streaming API for ordinary output. The learned
   segmentation path can avoid materializing offsets and token records. */
static int split_lines(Printer *p) {
    hy_worker *w=hy_new(p->m);
    if (!w) return HY_NOMEM;
    char *line=NULL;
    size_t cap=0;
    int r=HY_OK;
    ssize_t bytes;
    while ((bytes=getline(&line,&cap,stdin))>=0) {
        if (bytes && line[bytes-1]=='\n') bytes--;
        if (bytes>=INT32_MAX) { r=HY_SIZE; break; }
        size_t need=2*(size_t)bytes+2;
        if (p->cap-p->used<need) {
            if (p->used && fwrite(p->buf,1,p->used,stdout)!=p->used) { r=HY_IO; break; }
            p->used=0;
            r=reserve(p,need<65536?65536:need);
            if (r) break;
        }
        size_t written;
        r=hy_wakati(w,line,(size_t)bytes,p->mode,p->buf+p->used,p->cap-p->used-1,&written);
        if (r) break;
        p->used+=written;
        p->buf[p->used++]='\n';
    }
    if (!r && !feof(stdin)) r=HY_IO;
    if (p->used && fwrite(p->buf,1,p->used,stdout)!=p->used) r=HY_IO;
    hy_free(w);free(line);
    return r;
}
static int usage(int status) {
    fprintf(status?stderr:stdout,"hayate 0.4.0\n"
        "Usage: hayate [-d model.hyd] [-M models] [-u user.hyd] [-m segment|fast|exact|full|search|point|swift|balanced|refine|practical] [-w] < input.txt\n"
        "One UTF-8 document per line. -w prints surfaces only. Default mode: full.\n"
        "-u adds standalone user words for practical only.\n");
    return status;
}
int main(int argc,char **argv) {
    const char *path=getenv("HAYATE_DICT");
    const char *models=getenv("HAYATE_MODELS");
    const char *user=NULL;
    Printer p={.mode=HY_FULL};
    int opt;
    while ((opt=getopt(argc,argv,"hd:m:wM:u:"))!=-1) {
        if (opt=='d') path=optarg;
        else if (opt=='u') user=optarg;
        else if (opt=='M') models=optarg;
        else if (opt=='m') { if (hy_parse_mode(optarg,&p.mode)) return usage(2); }
        else if (opt=='w') p.wakati=1;
        else return usage(opt=='h'?0:2);
    }
    if (optind!=argc || (user && !practical(p.mode))) return usage(2);
    hy_model *m=NULL;
    int r;
    if (p.mode>=HY_SWIFT) {
        if (p.wakati) p.mode=segment_mode(p.mode);
#ifdef HY_SYSTEM
        if (!models) models="/usr/share/hayate/models";
#else
        if (!models) models="models";
#endif
        char sw[4096],ref[4096],bal[4096],tag[4096];
        if (strlen(models)>sizeof sw-16) return usage(2);
        snprintf(sw,sizeof sw,"%s/swift.bin",models);
        snprintf(ref,sizeof ref,"%s/refine.bin",models);
        snprintf(bal,sizeof bal,"%s/balanced.bin",models);
        snprintf(tag,sizeof tag,"%s/tags.bin",models);
        int middle=p.mode==HY_BALANCED || p.mode==HY_BALANCED_SEG;
        int fast=p.mode==HY_SWIFT || p.mode==HY_SWIFT_SEG;
        r=hy_open_learned_with_user(fast?sw:NULL,fast||middle?NULL:ref,middle?bal:NULL,
                                    need_lexicon(p.mode)?tag:NULL,user,&m);
        path=models;
    } else {
        if (!path) {
#ifdef HY_SYSTEM
            path="/usr/share/hayate/hayate.hyd";
#else
            path="build/hayate.hyd";
#endif
        }
        r=hy_open(path,&m);
    }
    if (r) {
        fprintf(stderr,"hayate: %s%s%s: %s\n",path,user?" or ":"",user?user:"",hy_error(r));
        return 1;
    }
    p.m=m;
    /* Practical may use a dictionary alias with a different surface. */
    if (want_tags(p.mode) && !practical(p.mode)) {
        p.plan=calloc(1,sizeof *p.plan);
        if (p.plan) hy_prepare_rows(m,p.plan);
    }
    if (p.mode>=HY_SWIFT && !want_tags(p.mode)) r=split_lines(&p);
    else {
        hy_stream *st=hy_stream_new(m,p.mode,print_line,&p);
        if (!st) r=HY_NOMEM;
        char buf[65536];
        while (!r) {
            size_t n=fread(buf,1,sizeof buf,stdin);
            if (ferror(stdin)) { r=HY_IO; break; }
            r=hy_feed(st,buf,n,!n);
            if (!n) break;
        }
        hy_stream_free(st);
    }
    if (fflush(stdout)) r=HY_IO;
    if (r) fprintf(stderr,"hayate: %s\n",hy_error(r));
    hy_close(m); free(p.buf); free(p.plan);
    return r?1:0;
}
