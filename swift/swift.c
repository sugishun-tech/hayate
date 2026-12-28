#define _POSIX_C_SOURCE 200809L
#include "swift.h"
#include "table.h"
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../src/pages.h"
#if defined(__SSE2__) && !defined(HY_SCALAR)
#include <emmintrin.h>
#endif
hs_model *hs_load(const char *path) {
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    if (fd<0) return NULL;
    struct stat st;
    if (fstat(fd,&st) || st.st_size!=(off_t)sizeof(hs_model) || !S_ISREG(st.st_mode)) {
        close(fd); return NULL;
    }
    hs_model *m=mmap(NULL,sizeof *m,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    if (m==MAP_FAILED) return NULL;
    if (memcmp(m->magic,HS_MAGIC,8) || m->dimensions[0]!=HS_ROWS ||
        m->dimensions[1]!=HS_TYPES) {
        hs_destroy(m); return NULL;
    }
    return m;
}
void hs_prefault(const hs_model *m) {
    if (m) hy_touch_pages(m, sizeof *m);
}
void hs_destroy(hs_model *m) { if (m) munmap(m,sizeof *m); }

/* Slow, independent gather kernel. No boundary depends on other labels. */
void hs_scalar(const hs_model *m,const uint32_t *cp,size_t n,uint8_t *cut) {
    for (size_t b=1;b<n;b++) {
        const uint32_t *x=cp+b-3;
        int sum=0;
        unsigned id=0;
        for (int j=0;j<6;j++) {
            id=(id*8+hs_type(m,x[j]))&(HS_TYPES-1);
            sum+=m->row[hs_one(x[j])].w[5-j];
            if (j) sum+=m->row[hs_two(x[j-1],x[j])].w[5-j];
            if (j>=2) sum+=m->row[hs_three(x[j-2],x[j-1],x[j])].w[5-j];
        }
        cut[b-1]=(uint8_t)(sum+m->bias[id]>0);
    }
    if (n) cut[n-1]=1;
}

#if defined(__SSE2__) && !defined(HY_SCALAR)
#include <smmintrin.h>
#if defined(__GNUC__) || defined(__clang__)
__attribute__((target("sse4.1")))
#endif
static void hs_sse41(const hs_model *m,const uint32_t *cp,size_t n,uint8_t *cut) {
    /* Prefix lanes before the first gap carry no information. */
    __m128i s=_mm_setzero_si128();
    uint32_t t=0;
    const uint32_t *x=cp-2;
    for (size_t i=0;i<n+4;i++) {
        uint32_t c=x[i],b=x[(ptrdiff_t)i-1],a=x[(ptrdiff_t)i-2];
        __m128i p=_mm_cvtepi8_epi16(_mm_loadl_epi64((const __m128i_u *)(m->row+hs_one(c))));
        __m128i q=_mm_cvtepi8_epi16(_mm_loadl_epi64((const __m128i_u *)(m->row+hs_two(b,c))));
        __m128i r=_mm_cvtepi8_epi16(_mm_loadl_epi64((const __m128i_u *)(m->row+hs_three(a,b,c))));
        s=_mm_add_epi16(s,_mm_add_epi16(p,_mm_add_epi16(q,r)));
        t=(t*8+hs_type(m,c))&(HS_TYPES-1);
        if (i>=5) cut[i-5]=(uint8_t)((int16_t)_mm_cvtsi128_si32(s)+m->bias[t]>0);
        s=_mm_srli_si128(s,2);
    }
    cut[n-1]=1;
}
#endif
hs_kernel hs_select(void) {
#if defined(__SSE2__) && !defined(HY_SCALAR)
    if (__builtin_cpu_supports("sse4.1")) return hs_sse41;
#endif
    return hs_scalar;
}
void hs_predict(const hs_model *m,const uint32_t *cp,size_t n,uint8_t *cut) {
    if (n) hs_select()(m,cp,n,cut);
}
