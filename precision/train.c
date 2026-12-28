/* Dual coordinate descent on an L2-regularized squared hinge objective.
   Training uses only the train split. dev is diagnostic, never updated on. */
#include "internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

typedef struct {
    uint32_t ix[80];
    unsigned nz;
    float alpha;
    int y;
} Pattern;
typedef struct {
    Pattern *data;
    unsigned num,cap;
} Set;
static void die(const char *msg) {fprintf(stderr,"precision: %s\n",msg);exit(1);}
static float w[HP_TOTAL];
static int8_t q[HP_TOTAL];
static unsigned seed=317;
static unsigned rnd(void) {return seed=1664525u*seed+1013904223u;}
static inline void add(Pattern *p,unsigned i) {
    if (i>=HP_TOTAL || p->nz>=80) die("feature index");
    p->ix[p->nz++]=i;
}
static void add_types(Pattern *p,const uint8_t *t) {
    add(p,HP_BIAS);
    for (unsigned i=0;i<6;i++) {
        unsigned h=0;
        for (unsigned j=0;j<4 && i+j<6;j++) {
            h=h*8+t[i+j];
            add(p,hp_type_row(j+1,h)+5-i);
        }
    }
}
static void feats(Pattern *p,const uint32_t *x,const uint8_t *t,const HpMarks *d,unsigned mode) {
    for (unsigned i=0;i<6;i++) add(p,hp_uni(x[i])*8+5-i);
    for (unsigned i=0;i<5;i++) add(p,hp_bi(x[i],x[i+1])*8+5-i);
    for (unsigned i=0;i<4;i++) add(p,hp_tri(x[i],x[i+1],x[i+2])*8+5-i);
    add_types(p,t);
    const uint8_t *s=d->s;
    unsigned lengths=0;
    for (unsigned i=0;i<3;i++) {
        unsigned a=s[i], b=s[(i+1)%3];
        lengths=lengths*9+(a>>5);
        unsigned off=HP_WORD+i*(256+32+9);
        add(p,off+a);add(p,off+256+(a&31));add(p,off+288+(a>>5));
        off=HP_PAIR+i*(65536+1024+81);
        add(p,off+a*256+b);
        add(p,off+65536+(a&31)*32+(b&31));
        add(p,off+66560+(a>>5)*9+(b>>5));
        if (mode&1) add(p,HP_CTX+(i*9+(a>>5))*64+t[2]*8+t[3]);
        if (mode&2) {
            add(p,HP_EXT+i*512+d[-1].s[i]);
            add(p,HP_EXT+i*512+256+d[1].s[i]);
        }
        if (mode&4) {
            add(p,hp_context(i*2,a,x[2]));
            add(p,hp_context(i*2+1,a,x[3]));
        }
    }
    add(p,HP_LEN+lengths);
}
static Set read_set(const char *path,const hp_model *m) {
    FILE *f=fopen(path,"rb");
    if (!f) die("missing split");
    Set a={0};
    unsigned n;
    while (fread(&n,4,1,f)==1) {
        if (!n || n>65535) die("invalid size");
        uint32_t *x=calloc(n+6,sizeof(*x));
        uint8_t *t=calloc(n+6,1),*y=malloc(n);
        HpMarks *d=calloc(n+1,sizeof(*d));
        if (!x||!t||!y||!d) die("allocation");
        if (fread(x+2,4,n,f)!=n || fread(y,1,n,f)!=n) die("truncated split");
        hp_match(m,x+2,n,d);
        for (unsigned i=0;i<n;i++) { t[i+2]=(uint8_t)hp_kind(x[i+2]); x[i+2]++; }
        if (a.num>4000000) die("split too large");
        if (a.num+n>a.cap) {
            a.cap=2*(a.num+n);
            a.data=realloc(a.data,a.cap*sizeof(Pattern));
            if (!a.data) die("memory");
        }
        for (unsigned i=1;i<n;i++) {
            Pattern *p=a.data+a.num++;
            p->nz=0; p->alpha=0; p->y=y[i-1]?1:-1;
            feats(p,x+i-1,t+i-1,d+i,m->disk->mode);
        }
        free(x);free(t);free(y);free(d);
    }
    if (!a.num || ferror(f)) die("empty or corrupt split");
    fclose(f);
    return a;
}
static float predict(const Pattern *p) {
    float z=0;
    for (unsigned j=0;j<p->nz;j++) z+=w[p->ix[j]];
    return z;
}
static void train(Set data,unsigned *order,float diag) {
    for (unsigned i=data.num;i>1;i--) {
        unsigned j=rnd()%i;
        unsigned temp=order[i-1];order[i-1]=order[j];order[j]=temp;
    }
    for (unsigned k=0;k<data.num;k++) {
        Pattern *p=data.data+order[k];
        float g=p->y*predict(p)-1+p->alpha*diag;
        float next=fmaxf(0,p->alpha-g/(p->nz+diag));
        float delta=(next-p->alpha)*p->y;
        if (delta) {
            for (unsigned j=0;j<p->nz;j++) w[p->ix[j]]+=delta;
            p->alpha=next;
        }
    }
}
static void quantize(void) {
    float max=0;
    for (int i=0;i<HP_TOTAL;i++) max=fmaxf(max,fabsf(w[i]));
    if (max==0) die("empty model");
    float factor=127/max;
    for (int i=0;i<HP_TOTAL;i++) q[i]=(int8_t)roundf(w[i]*factor);
}
static void evaluate(Set a,unsigned epoch) {
    unsigned tp=0,gold=0,pred=0,fp=0,ft=0;
    for (unsigned i=0;i<a.num;i++) {
        Pattern *p=a.data+i;
        int v=0;
        for (unsigned j=0;j<p->nz;j++) v+=q[p->ix[j]];
        gold+=p->y==1;
        fp+=predict(p)>0;
        ft+=predict(p)>0 && p->y==1;
        pred+=v>0;
        tp+=v>0 && p->y==1;
    }
    fprintf(stderr,"dev epoch=%u float=%.6f q8=%.6f TP=%u FP=%u FN=%u\n",epoch,2.0*ft/(fp+gold),2.0*tp/(pred+gold),tp,pred-tp,gold-tp);
}
int main(int argc,char **argv) {
    if (argc!=8) die("lex train dev output cost mode epochs");
    unsigned mode=(unsigned)atoi(argv[6]),epochs=(unsigned)atoi(argv[7]);
    float cost=strtof(argv[5],NULL);
    if (mode>7 || !(cost>=.00001f && cost<=100) || !epochs || epochs>500) die("parameters");
    FILE *f=fopen(argv[1],"rb");
    if (!f || fseek(f,0,SEEK_END)) die("cannot read lexicon");
    long n=ftell(f);
    if (n<262152 || n>100000000) die("bad lexicon size");
    rewind(f);
    size_t bytes=offsetof(HpDisk,states)+(size_t)n;
    HpDisk *h=calloc(1,bytes);
    if (!h || fread((char *)h+offsetof(HpDisk,states),1,(size_t)n,f)!=(size_t)n) die("lexicon");
    fclose(f);
    memcpy(h->magic,"HPLEX002",8);h->mode=mode;
    /* Temporary lexicon is private output from lex.py. */
    if (sizeof(*h)+(size_t)h->slots*8!=bytes) die("lexicon layout");
    hp_model model={.disk=h,.edges=(const HpEdge *)(h+1),.bytes=bytes};
    if (h->slots<65536 || h->states) die("invalid states");
    for (unsigned i=0;i<65536u+h->slots;i++) {
        uint32_t v=i<65536?h->root[i]:model.edges[i-65536].next;
        if ((v&0xffffffu)>h->slots-65536 || (v>>24)>=32) die("invalid offset");
    }
    Set tr=read_set(argv[2],&model),dev=read_set(argv[3],&model);
    unsigned *order=malloc(tr.num*sizeof(unsigned));
    if (!order) die("memory");
    for (unsigned i=0;i<tr.num;i++) order[i]=i;
    for (unsigned epoch=1;epoch<=epochs;epoch++) {
        train(tr,order,.5f/cost);
        if (epoch%5==0 || epoch==epochs || epoch==1) {
            quantize();evaluate(dev,epoch);
        }
    }
    free(tr.data);free(dev.data);free(order);
    for (unsigned k=0;k<HP_TBL;k++) {
        uint8_t t[6];
        for (unsigned j=0;j<6;j++) t[j]=(uint8_t)((k>>(3*(5-j)))&7);
        Pattern p={0};
        add_types(&p,t);
        int z=0;
        for (unsigned j=0;j<p.nz;j++) z+=q[p.ix[j]];
        h->types[k]=(int16_t)z;
    }
    memcpy(h->weights,q,HP_FEAT);
    FILE *out=fopen(argv[4],"wb");
    if (!out || fwrite(h,1,bytes,out)!=bytes || fclose(out)) die("write file");
    free(h);
    return 0;
}
