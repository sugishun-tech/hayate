#include "practical.h"
#include "utf8.h"
#include <stdbool.h>
#include <string.h>

/* The table covers U+FF61..FF9F, including the two voicing marks. */
static inline uint32_t kana(uint32_t c) {
    static const uint16_t wide[]={
        0x3002,0x300c,0x300d,0x3001,0x30fb,0x30f2,0x30a1,0x30a3,
        0x30a5,0x30a7,0x30a9,0x30e3,0x30e5,0x30e7,0x30c3,0x30fc,
        0x30a2,0x30a4,0x30a6,0x30a8,0x30aa,0x30ab,0x30ad,0x30af,
        0x30b1,0x30b3,0x30b5,0x30b7,0x30b9,0x30bb,0x30bd,0x30bf,
        0x30c1,0x30c4,0x30c6,0x30c8,0x30ca,0x30cb,0x30cc,0x30cd,
        0x30ce,0x30cf,0x30d2,0x30d5,0x30d8,0x30db,0x30de,0x30df,
        0x30e0,0x30e1,0x30e2,0x30e4,0x30e6,0x30e8,0x30e9,0x30ea,
        0x30eb,0x30ec,0x30ed,0x30ef,0x30f3,0x3099,0x309a
    };
    return c>=0xff61 && c<=0xff9f ? wide[c-0xff61] : c;
}

static inline uint32_t compose(uint32_t base,uint32_t mark) {
    uint32_t h=base>=0x30a1 && base<=0x30fe ? base-0x60 : base;
    if (h>=0x306f && h<=0x307b && (h-0x306f)%3==0)
        return base+(mark==0x3099?1:2);
    if (mark!=0x3099) return 0;
    if ((h>=0x304b && h<=0x3061 && (h&1)) || h==0x3064 ||
        h==0x3066 || h==0x3068 || h==0x309d) return base+1;
    if (h==0x3046) return base+0x4e;
    if (base>=0x30ef && base<=0x30f2) return base+8;
    return 0;
}

size_t hy_fold_run(uint32_t *cp,uint32_t *offset,size_t n) {
    size_t j=0;
    while (j<n && cp[j]-0xff61u>0x3e && cp[j]-0x3099u>1) j++;
    for (size_t i=j;i<n;i++) {
        uint32_t c=kana(cp[i]);
        if (j && (c==0x3099 || c==0x309a)) {
            uint32_t x=compose(cp[j-1],c);
            if (x) { cp[j-1]=x; continue; }
        }
        offset[j]=offset[i];
        cp[j++]=c;
    }
    offset[j]=offset[n];
    return j;
}

static inline void triple(char *p,uint32_t c) {
    p[0]=(char)(0xe0|(c>>12));
    p[1]=(char)(0x80|((c>>6)&63));
    p[2]=(char)(0x80|(c&63));
}

/* Search keys narrow and lowercase ASCII. The tag dictionary instead
   contains many full-width Latin spellings. Keep their original case. */
static int normalize(const char *s,size_t n,char *out,size_t cap,size_t *written,bool key) {
    size_t j=0;
    uint32_t prev=0;
    for (size_t i=0;i<n;) {
        uint32_t raw;
        unsigned width=decode((const unsigned char *)s+i,n-i,&raw);
        if (!width) return HY_UTF8;
        uint32_t c=kana(raw);
        if (c==0x3099 || c==0x309a) {
            uint32_t joined=compose(prev,c);
            if (joined) {
                triple(out+j-3,joined);
                prev=joined;
                i+=width;
                continue;
            }
        }
        if (key) {
            if (c>=0xff01 && c<=0xff5e) c-=0xfee0;
            if (c>='A' && c<='Z') c+=32;
        } else if (c>=33 && c<=126) c+=0xfee0;
        size_t len=c<128 ? 1 : c==raw ? width : 3;
        if (len>cap-j) return HY_SIZE;
        if (len==1) out[j]=(char)c;
        else if (c!=raw) triple(out+j,c);
        else memmove(out+j,s+i,width);
        j+=len;
        prev=c;
        i+=width;
    }
    *written=j;
    return HY_OK;
}
int hy_key_n(const char *s,size_t n,char *out,size_t cap,size_t *written) {
    if (!s || !out || !written || cap<=n) return HY_INVALID;
    int status=normalize(s,n,out,cap-1,written,true);
    if (!status) out[*written]=0;
    return status;
}

size_t hy_alternate(const char *s,size_t n,char *out,size_t cap) {
    size_t len;
    if (n>cap || normalize(s,n,out,cap,&len,false)) return 0;
    return len==n && !memcmp(s,out,n) ? 0 : len;
}

/* The model saw folded kana. Check the corresponding spelling here too,
   so that a narrow-width query gets the same boundary evidence. */
static int evidence(const ht_model *tags,const char *s,size_t n) {
    int found=ht_evidence(tags,s,n);
    if (found) return found;
    char buf[192];
    size_t len=hy_alternate(s,n,buf,sizeof buf);
    return len ? ht_evidence(tags,buf,len) : 0;
}

/* Use the original signed margins for both neighbours, never an earlier
   correction. The bounded window prevents quadratic work on long OOV runs.
   Threshold and minimum split length selected on KWDLC dev. */
void hy_reconsider(const ht_model *tags,const char *text,const uint32_t *offset,
                   const int32_t *scores,size_t n,uint8_t *cut) {
    enum { LIMIT=16, MARGIN=80 };
    for (size_t i=1;i<n;i++) {
        if (scores[i-1]<-MARGIN || scores[i-1]>MARGIN) continue;
        size_t lo=i-1,hi=i+1;
        while (lo && scores[lo-1]<=0 && hi-lo<=LIMIT) lo--;
        while (hi<n && scores[hi-1]<=0 && hi-lo<=LIMIT) hi++;
        if (hi-lo>LIMIT || (!cut[i-1] && hi-lo<3)) continue;
        const char *a=text+offset[lo], *b=text+offset[i];
        size_t left=offset[i]-offset[lo],right=offset[hi]-offset[i];
        if (!cut[i-1] && left==right && !memcmp(a,b,left)) continue;
        bool known=evidence(tags,a,left+right)>0;
        if (known!=(cut[i-1]!=0)) continue;
        bool both=evidence(tags,a,left)==2 && evidence(tags,b,right)==2;
        cut[i-1]=(uint8_t)both;
    }
}

/* Repeated kana lose most of the context used by the classifier. Keep
   the first noun, then prefer alternating particles and nouns to a chain
   of identical particles. Require both readings in the tag lexicon.
   Consume whole runs once, even in an unusually long repetition. */
void hy_repetitions(const ht_model *tags,const char *text,const uint32_t *off,
                    const uint32_t *cp,size_t n,uint8_t *cut) {
    for (size_t i=0;i+3<n;i++) {
        if (cp[i]!=cp[i+1] || cp[i]<0x3041 || cp[i]>0x3096) continue;
        size_t end=i+2;
        while (end<n && cp[end]==cp[i]) end++;
        size_t first=i;
        i=end-1;
        if (end-first<4) continue;
        const char *s=text+off[first];
        const char *single=ht_base_pos(tags,s,off[first+1]-off[first]);
        if (!single || strcmp(single,"助詞")) continue;
        const char *pair=ht_base_pos(tags,s,off[first+2]-off[first]);
        if (!pair || strcmp(pair,"名詞")) continue;
        /* If the run begins inside a word, preserve it through the
           classifier's first cut. Otherwise look for a preceding noun. */
        size_t a=first;
        if (a && !cut[a-1]) {
            do { a++; } while (a<end && !cut[a-1]);
        }
        size_t lo=a ? a-1 : 0;
        while (lo && !cut[lo-1] && a-lo<=128) lo--;
        if (a-lo>128) continue;
        const char *left=a ? ht_base_pos(tags,text+off[lo],off[a]-off[lo]) : NULL;
        if (!left || strcmp(left,"名詞")) {
            if (a!=first || (end-a)%3==1) continue;
            cut[a]=0; cut[a+1]=1;
            a+=2;
        }
        if (end-a<3 || (end-a)%3==2) continue;
        /* A final isolated particle is possible before the next word. */
        while (end-a>=3) {
            cut[a]=1; cut[a+1]=0; cut[a+2]=1;
            a+=3;
        }
        if (a<end) cut[a]=1;
    }
}
