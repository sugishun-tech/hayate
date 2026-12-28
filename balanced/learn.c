#include "balanced.h"
#include "table.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
enum { TAG=HB_ROWS*6, MASK=TAG+128*6, CTX=MASK+32768, TM=CTX+1024, BIAS=TM+8*(8+64+512+4096), DIM=BIAS+1, MAX_N=8192, M=600000 };
static unsigned shift[4]={0,8,72,584};
typedef struct {
    unsigned start, count;
} Doc;
typedef struct { unsigned n,idx[110]; int y; float alpha; } Features;
static Doc doc[60000];
static Features data[M];
static float w[DIM];
static uint32_t raw[MAX_N+8],idx=0,nd=0;
static hb_model model;
static unsigned t[65536];
static uint32_t seed=48251;
static unsigned random32(void) {
    seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
    return seed;
}
static void check(int ok) { if (!ok) { fputs("balanced training failed\n",stderr); exit(1); } }
static unsigned script(uint32_t c) {
    if (!c) return 0;
    if ((c>=0x3400 && c<=0x9fff) || c==0x3005 || (c>=0xf900 && c<=0xfaff)) return 1;
    if (c>=0x3041 && c<=0x309f) return 2;
    if ((c>=0x30a1 && c<=0x30ff && c!=0x30fb) || (c>=0xff66 && c<=0xff9f)) return 3;
    if (c>=0xff01 && c<=0xff5e) c-=0xfee0;
    if (c>='0' && c<='9') return 4;
    if ((c|32)>='a' && (c|32)<='z') return 5;
    if (c<128 || (c>=0x3000 && c<=0x3040) || c==0x30fb) return 6;
    return 7;
}
static void scripts(Features *f,const unsigned *types) {
    f->idx[f->n++]=BIAS;
    for (unsigned i=0;i<6;i++) {
        unsigned h=0;
        for (unsigned k=0;k<4 && i+k<6;k++) {
            h=h*8+types[i+k];
            f->idx[f->n++]=TM+8*(shift[k]+h)+i;
        }
    }
}

static uint32_t slots[HB_ROWS];
static uint8_t cls[HB_ROWS],freq[HB_ROWS];
static void init(FILE *lex) {
    uint32_t len,*cp=raw+4;
    while (fread(&len,4,1,stdin)==1 && len) {
        check(len<=MAX_N && fread(cp,4,len,stdin)==len);
        for (unsigned k=0;k<len;k++) {
            cp[k]>>=1;
            for (unsigned n=2;n<=HB_MAX && n<=k+1;n++) {
                uint32_t h=hb_hash(cp+k-1,n),id=hb_id(n,h);
                if (!freq[id]) slots[id]=h;
                if (slots[id]==h) { if (freq[id]<255) freq[id]++; }
                else freq[id]--;
            }
        }
    }
    check(!fseek(stdin,0,SEEK_SET));
    uint32_t rec[6];
    while(fread(rec,24,1,lex)==1){
        unsigned n=rec[0]; if (n>HB_MAX || !n) continue;
        check(rec[1]>0 && rec[1]<32);
        unsigned id=rec[2]&65535;
        if (n>1) {
            uint32_t h=hb_hash(rec+n,n);
            id=hb_id(n,h);
            if (freq[id]<2 && !cls[id]) slots[id]=h;
            if (slots[id]!=h) continue;
        }
        cls[id]=rec[1];
    }
}
static void lex_feats(Features *f,unsigned mask) {
    unsigned l=0,r=0,mid=0;
    for (unsigned n=2;n<=4;n++) {
        if ((mask>>(12+n-2))&1) l=n;
        if ((mask>>(3*(4-n)+n-2))&1) r=n;
        for (unsigned j=5-n;j<4;j++) if ((mask>>(3*j+n-2))&1) mid=n;
    }
    f->idx[f->n++]=MASK+mask;
    f->idx[f->n++]=CTX+l*25+r*5+mid;
    f->idx[f->n++]=CTX+125+l*5+r;
    f->idx[f->n++]=CTX+150+l*5+mid;
    f->idx[f->n++]=CTX+175+r*5+mid;
    f->idx[f->n++]=CTX+200+l;
    f->idx[f->n++]=CTX+205+r;
    f->idx[f->n++]=CTX+210+mid;
}
static unsigned append(Features *f,const uint32_t *p,unsigned lane) {
    unsigned mask=0;
    for (unsigned n=1;n<=HB_MAX;n++){
        unsigned id=p[0]&65535;
        if (n>1){
            uint32_t h=hb_hash(p,n);
            id=hb_id(n,h);
            if ((slots[id]&32767)!=(h&32767)) continue;
        }
        f->idx[f->n++]=id*6+lane;
        if (cls[id]){
            if (n>1 && lane<5) mask |= 1u<<((n-2)+lane*3);
            unsigned base=TAG+192*(n-1)+lane;
            f->idx[f->n++]=base;
            f->idx[f->n++]=base+6*cls[id];
        }
    }
    return mask;
}
static void read_split(void) {
    uint32_t len;
    while (1) {
        check(fread(&len,4,1,stdin)==1);
        if (!len) break;
        check(len<=MAX_N && nd<60000 && idx+len<M);
        uint32_t *cp=raw+4;
        check(fread(cp,4,len,stdin)==len);
        doc[nd++]=(Doc){idx,len-1};
        for (unsigned i=0;i<len;i++) {
            data[idx+i].y=(cp[i]&1)?1:-1;
            cp[i]>>=1;
        }
        cp[len+3]=cp[len]=cp[len+1]=cp[len+2]=0;
        for (unsigned b=1;b<len;b++) {
            Features *f=data+idx++;
            uint32_t *x=cp+b-3;
            unsigned type[6],mask=0;
            for (int j=0;j<6;j++) {
                type[j]=t[x[j]&65535];
                mask|=append(f,x+j,5-j);
            }
            lex_feats(f,mask);
            scripts(f,type);
        }
    }
}
static int clip(float v) {
    return v>127 ? 127 : v< -127 ? -127 : (int)roundf(v);
}
int main(int argc,char **argv) {
    if (argc!=5) { fprintf(stderr,"usage: learn OUT epochs LEXICON scale < training-data\n"); return 1; }
    int epochs=atoi(argv[2]);
    float scale=strtof(argv[4],NULL);
    check(epochs>=1 && epochs<=100 && scale>0 && scale<10000);
    for (unsigned i=0;i<65536;i++) model.script[i]=(uint8_t)(t[i]=script(i));
    FILE *lex=fopen(argv[3],"rb");check(lex!=NULL);init(lex);fclose(lex);
    read_split();
    unsigned docs=nd,end=idx;
    read_split();
    check(docs && nd>docs && end && idx>end);
    fprintf(stderr,"train %u docs, dev %u docs, %u / %u gaps\n",docs,nd-docs,end,idx-end);
    for (int epoch=1;epoch<=epochs;epoch++) {
        for (unsigned j=docs;j>1;j--) {
            unsigned k=random32()%j;
            Doc tmp=doc[j-1];doc[j-1]=doc[k];doc[k]=tmp;
        }
        for (unsigned d=0;d<docs;d++) for (unsigned i=0;i<doc[d].count;i++) {
            Features *f=data+doc[d].start+i;
            float sum=0;
            for (unsigned a=0;a<f->n;a++) sum+=w[f->idx[a]];
            float score=sum*f->y;
            float diag=3.0f;
            float g=score-1+f->alpha*diag;
            float next=fmaxf(0,f->alpha-g/(f->n+diag));
            float delta=(next-f->alpha)*f->y;
            if (delta) {
                for (unsigned a=0;a<f->n;a++) w[f->idx[a]]+=delta;
                f->alpha=next;
            }
        }
        int tp=0,ng=0,np=0;
        for (unsigned i=end;i<idx;i++) {
            Features *f=data+i;
            float value=0;
            for (unsigned k=0;k<f->n;k++) value+=w[f->idx[k]];
            np+=value>0; ng+=f->y>0; tp+=value>0&&f->y>0;
        }
        fprintf(stderr,"%d %.6f\n",epoch,200.0*tp/(ng+np));
    }
    float peak=0;
    for (unsigned j=0;j<TM;j++) peak=fmaxf(peak,fabsf(w[j]));
    check(peak>0);
    double factor=scale/peak;
    for (unsigned id=0;id<HB_ROWS;id++){
        model.row[id].sig=(uint16_t)((slots[id]&32767) | ((cls[id]!=0)<<15));
        unsigned n=id<HB_U?1:2+(id-HB_U)/HB_B;
        for (unsigned k=0;k<6;k++){
            float v=w[id*6+k];
            if (cls[id]){
                unsigned base=TAG+192*(n-1)+k;
                v+=w[base]+w[base+6*cls[id]];
            }
            model.row[id].w[k]=(int8_t)clip(v*factor);
        }
    }
    for (unsigned i=0;i<HB_TYPES;i++) {
        Features f={0};
        unsigned types[6];
        for (unsigned j=0;j<6;j++) types[j]=(i>>((5-j)*3))&7;
        scripts(&f,types);
        float sum=0;
        for (unsigned j=0;j<f.n;j++) sum+=w[f.idx[j]];
        model.bias[i]=(int16_t)round(fmax(-30000.,fmin(30000.,sum*factor)));
    }
    for (unsigned j=0;j<32768;j++) {
        Features f={0};
        lex_feats(&f,j);
        double sum=0;
        for (unsigned i=0;i<f.n;i++) sum+=w[f.idx[i]];
        model.lex[j]=(int16_t)round(sum*factor);
    }
    memcpy(model.magic,HB_MAGIC,8);
    model.dimensions[0]=HB_ROWS;model.dimensions[1]=HB_TYPES;
    FILE *fp=fopen(argv[1],"wb");
    check(fp && fwrite(&model,sizeof model,1,fp)==1 && !fclose(fp));
    return 0;
}
