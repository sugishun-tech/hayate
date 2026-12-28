#include "swift.h"
#include "table.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
enum { TM=HS_ROWS*8, BIAS=TM+8*(8+64+512+4096), DIM=BIAS+1, MAX_N=8192, M=2000000 };
static unsigned shift[4]={0,8,72,584};
typedef struct {
    unsigned start, count;
} Doc;
typedef struct { unsigned n,idx[36]; int y; } Features;
static Doc doc[60000];
static Features data[M];
static float w[DIM],avg[DIM],squares[DIM];
static uint32_t raw[MAX_N+8],idx=0,nd=0;
static hs_model model;
static unsigned t[65536];
static uint32_t seed=48251;
static unsigned random32(void) {
    seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
    return seed;
}
static void check(int ok) { if (!ok) { fputs("swift training failed\n",stderr); exit(1); } }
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
static void read_split(void) {
    uint32_t len;
    while (1) {
        check(fread(&len,4,1,stdin)==1);
        if (!len) break;
        check(len<=MAX_N && nd<60000 && idx+len<M);
        uint32_t *cp=raw+3;
        check(fread(cp,4,len,stdin)==len);
        doc[nd++]=(Doc){idx,len-1};
        for (unsigned i=0;i<len;i++) {
            data[idx+i].y=(cp[i]&1)?1:-1;
            cp[i]>>=1;
        }
        cp[len]=cp[len+1]=cp[len+2]=0;
        for (unsigned b=1;b<len;b++) {
            Features *f=data+idx++;
            uint32_t *x=cp+b-3;
            unsigned type[6];
            for (int j=0;j<6;j++) {
                type[j]=t[x[j]&65535];
                f->idx[f->n++]=8*hs_one(x[j])+5-j;
                if (j) f->idx[f->n++]=8*hs_two(x[j-1],x[j])+5-j;
                if (j>=2) f->idx[f->n++]=8*hs_three(x[j-2],x[j-1],x[j])+5-j;
            }
            scripts(f,type);
        }
    }
}
static int clip(float v) {
    return v>127 ? 127 : v< -127 ? -127 : (int)roundf(v);
}
int main(int argc,char **argv) {
    if (argc!=5) { fprintf(stderr,"usage: learn OUT epochs method scale < training-data\n"); return 1; }
    int epochs=atoi(argv[2]), method=atoi(argv[3]);
    float scale=strtof(argv[4],NULL);
    check(epochs>=1 && epochs<=100 && method>=0 && method<=3 && scale>0 && scale<10000);
    for (unsigned i=0;i<65536;i++) model.script[i]=(uint8_t)(t[i]=script(i));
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
            if (method==0 && score>1) continue;
            if ((method==1 || method==2) && score>=1) continue;
            float delta=method==0?1:(method==3?1/(1+expf(score)):fminf(0.03f,(1-score)/f->n));
            if (method==2) delta*=5;
            for (unsigned a=0;a<f->n;a++) {
                unsigned j=f->idx[a];
                float v=delta;
                if (method>=2) {
                    squares[j]+=v*v;
                    v*=0.2f/sqrtf(squares[j]+0.1f);
                }
                w[j]+=v*f->y;
            }
        }
        for (unsigned j=0;j<DIM;j++) avg[j]+=w[j];
        int tp=0,ng=0,np=0;
        for (unsigned i=end;i<idx;i++) {
            Features *f=data+i;
            float value=0;
            for (unsigned k=0;k<f->n;k++) value+=avg[f->idx[k]];
            np+=value>0; ng+=f->y>0; tp+=value>0&&f->y>0;
        }
        fprintf(stderr,"%d %.6f\n",epoch,200.0*tp/(ng+np));
    }
    float peak=0;
    for (unsigned j=0;j<TM;j++) peak=fmaxf(peak,fabsf(avg[j]));
    check(peak>0);
    double factor=scale/peak;
    for (unsigned j=0;j<TM;j++) model.row[j>>3].w[j&7]=(int8_t)clip(avg[j]*factor);
    for (unsigned i=0;i<HS_TYPES;i++) {
        Features f={0};
        unsigned types[6];
        for (unsigned j=0;j<6;j++) types[j]=(i>>((5-j)*3))&7;
        scripts(&f,types);
        float sum=0;
        for (unsigned j=0;j<f.n;j++) sum+=avg[f.idx[j]];
        model.bias[i]=(int16_t)round(fmax(-30000.,fmin(30000.,sum*factor)));
    }
    memcpy(model.magic,HS_MAGIC,8);
    model.dimensions[0]=HS_ROWS;model.dimensions[1]=HS_TYPES;
    FILE *fp=fopen(argv[1],"wb");
    check(fp && fwrite(&model,sizeof model,1,fp)==1 && !fclose(fp));
    return 0;
}
