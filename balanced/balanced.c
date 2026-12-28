#define _POSIX_C_SOURCE 200809L
#include "balanced.h"
#include "table.h"
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <unistd.h>
#if defined(__SSE2__) && !defined(HY_SCALAR)
#include <smmintrin.h>
#endif
hb_model *hb_load(const char *path) {
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    if (fd<0) return NULL;
    struct stat st;
    if (fstat(fd,&st) || st.st_size!=(off_t)sizeof(hb_model) || !S_ISREG(st.st_mode)) {
        close(fd); return NULL;
    }
    hb_model *m=mmap(NULL,sizeof *m,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    if (m==MAP_FAILED) return NULL;
    if (memcmp(m->magic,HB_MAGIC,8) || m->dimensions[0]!=HB_ROWS ||
        m->dimensions[1]!=HB_TYPES) {
        hb_destroy(m); return NULL;
    }
    return m;
}
void hb_destroy(hb_model *m) { if (m) munmap(m,sizeof *m); }


void hb_scalar(const hb_model *m,const uint32_t *cp,size_t n,uint8_t *cut) {
    for (size_t b=1;b<n;b++) {
        const uint32_t *x=cp+b-3;
        int sum=0;
        unsigned id=0,mask=0;
        for (int j=0;j<6;j++) {
            id=(id*8+hb_type(m,x[j]))&(HB_TYPES-1);
            sum+=m->row[x[j]&65535].w[5-j];
            for (unsigned len=2;len<=HB_MAX;len++){
                uint32_t h=hb_hash(x+j,len);
                hb_row row=m->row[hb_id(len,h)];
                if (((h^row.sig)&32767)==0) {
                    sum+=row.w[5-j];
                    mask|=(unsigned)(row.sig>>15)<<(3*(5-j)+len-2);
                }
            }
        }
        cut[b-1]=(uint8_t)(sum+m->bias[id]+m->lex[mask&32767]>0);
    }
    if (n) cut[n-1]=1;
}

#if defined(__SSE2__) && !defined(HY_SCALAR)
__attribute__((target("sse4.1")))
static inline __m128i expand(uint64_t row) {
    __m128i v=_mm_cvtsi64_si128(row);
    return _mm_cvtepi8_epi16(v);
}
static inline uint64_t slot(const hb_model *m,uint32_t h,unsigned len) {
    uint64_t v;
    memcpy(&v,m->row+hb_id(len,h),8);
    return v&-(uint64_t)((((v>>48)^h)&32767)==0);
}
__attribute__((target("sse4.1")))
static void packed(const hb_model *m,const uint32_t *cp,size_t n,uint8_t *cut) {
    __m128i s=_mm_setzero_si128();
    uint32_t t=0,mask=0;
    const uint32_t *x=cp-2;
    for (size_t i=0;i<n+4;i++) {
        uint32_t c=x[i];
        uint64_t p;
        memcpy(&p,m->row+(c&65535),8);
        uint64_t q=slot(m,hb_hash(x+i,2),2);
        uint64_t r=slot(m,hb_hash(x+i,3),3);
        uint64_t u=slot(m,hb_hash(x+i,4),4);
        s=_mm_add_epi16(s,_mm_add_epi16(_mm_add_epi16(expand(p),expand(q)),_mm_add_epi16(expand(r),expand(u))));
        t=(t*8+hb_type(m,c))&(HB_TYPES-1);
        mask=(mask*8+(q>>63)+((r>>63)<<1)+((u>>63)<<2))&32767;
        if (i>=5) cut[i-5]=(uint8_t)((int16_t)_mm_extract_epi16(s,0)+m->bias[t]+m->lex[mask]>0);
        s=_mm_srli_si128(_mm_slli_si128(s,4),6);
    }
    cut[n-1]=1;
}
#endif
void hb_predict(const hb_model *m,const uint32_t *cp,size_t n,uint8_t *cut) {
    if (!n) return;
#if defined(__SSE2__) && !defined(HY_SCALAR)
    if (__builtin_cpu_supports("sse4.1")) {
        packed(m,cp,n,cut);
        return;
    }
#endif
    hb_scalar(m,cp,n,cut);
}
