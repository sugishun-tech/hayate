#define _POSIX_C_SOURCE 200809L
#include "balanced.h"
#include "table.h"
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../src/pages.h"
#if defined(__SSE2__) && !defined(HY_SCALAR)
#include <immintrin.h>
#endif
struct hb_model {
    const hb_disk *disk;
    uint64_t unigram[HB_U];
    int32_t bias[HB_TYPES],lex[32768];
};

hb_model *hb_load(const char *path) {
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    if (fd<0) return NULL;
    struct stat st;
    if (fstat(fd,&st) || st.st_size!=(off_t)sizeof(hb_disk) || !S_ISREG(st.st_mode)) {
        close(fd); return NULL;
    }
    const hb_disk *d=mmap(NULL,sizeof *d,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    if (d==MAP_FAILED) return NULL;
    if (memcmp(d->magic,HB_MAGIC,8) || d->dimensions[0]!=HB_ROWS ||
        d->dimensions[1]!=HB_TYPES) {
        munmap((void *)d,sizeof *d);
        return NULL;
    }
    hb_model *m=malloc(sizeof *m);
    if (!m) { munmap((void *)d,sizeof *d); return NULL; }
    m->disk=d;
    /* Prepack the character class into unused signature bits, and
       sign-extend short table entries for bounded 32-bit gathers. */
    for (size_t i=0;i<HB_U;i++) {
        if (d->script[i]>7) { hb_destroy(m); return NULL; }
        uint64_t row=0;
        memcpy(&row,d->row[i].w,6);
        m->unigram[i]=row|((uint64_t)d->script[i]<<48);
    }
    for (size_t i=0;i<HB_TYPES;i++) m->bias[i]=d->bias[i];
    for (size_t i=0;i<32768;i++) m->lex[i]=d->lex[i];
    return m;
}
void hb_prefault(const hb_model *m) {
    if (m) hy_touch_pages(m->disk,sizeof *m->disk);
}
void hb_destroy(hb_model *m) {
    if (m) { munmap((void *)m->disk,sizeof *m->disk); free(m); }
}

void hb_scalar(const hb_model *m,const uint32_t *cp,size_t n,uint8_t *cut) {
    for (size_t b=1;b<n;b++) {
        const uint32_t *x=cp+b-3;
        int sum=0;
        unsigned id=0,mask=0;
        for (int j=0;j<6;j++) {
            id=(id*8+hb_type(m->disk,x[j]))&(HB_TYPES-1);
            sum+=m->disk->row[x[j]&65535].w[5-j];
            for (unsigned len=2;len<=HB_MAX;len++){
                uint32_t h=hb_hash(x+j,len);
                hb_row row=m->disk->row[hb_id(len,h)];
                if (((h^row.sig)&32767)==0) {
                    sum+=row.w[5-j];
                    mask|=(unsigned)(row.sig>>15)<<(3*(5-j)+len-2);
                }
            }
        }
        cut[b-1]=(uint8_t)(sum+m->disk->bias[id]+m->disk->lex[mask&32767]>0);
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
    memcpy(&v,m->disk->row+hb_id(len,h),8);
    return v&-(uint64_t)((((v>>48)^h)&32767)==0);
}
__attribute__((target("sse4.1")))
static void packed(const hb_model *m,const uint32_t *cp,size_t n,uint8_t *cut) {
    __m128i s=_mm_setzero_si128();
    uint32_t t=0,mask=0;
    const uint32_t *x=cp-2;
    for (size_t i=0;i<n+4;i++) {
        uint32_t c=x[i];
        uint64_t p=m->unigram[c&65535];
        uint64_t q=slot(m,hb_hash(x+i,2),2);
        uint64_t r=slot(m,hb_hash(x+i,3),3);
        uint64_t u=slot(m,hb_hash(x+i,4),4);
        s=_mm_add_epi16(s,_mm_add_epi16(_mm_add_epi16(expand(p),expand(q)),_mm_add_epi16(expand(r),expand(u))));
        t=(t*8+(p>>48))&(HB_TYPES-1);
        mask=(mask*8+(q>>63)+((r>>63)<<1)+((u>>63)<<2))&32767;
        if (i>=5) cut[i-5]=(uint8_t)((int16_t)_mm_extract_epi16(s,0)+m->bias[t]+m->lex[mask]>0);
        s=_mm_srli_si128(_mm_slli_si128(s,4),6);
    }
    cut[n-1]=1;
}

/* Evaluate eight neighboring positions together. Four zero code points on
   either side suffice, including the masked loads in the last iteration.
   Scalar, SSE and AVX use the same hash, signature test and signed weights. */
#define HB_WIDE __attribute__((target("avx512f,avx512bw,avx512dq,avx512vl,avx2")))
HB_WIDE static inline __m512i gather(const hb_model *m,__m256i h,int length) {
    const hb_row *base=m->disk->row+HB_U+(length-2)*HB_B;
    __m512i rows=_mm512_i32gather_epi64(_mm256_srli_epi32(h,32-HB_BITS),base,8);
    __m512i check=_mm512_xor_si512(_mm512_srli_epi64(rows,48),_mm512_cvtepu32_epi64(h));
    return _mm512_maskz_mov_epi64(_mm512_testn_epi64_mask(check,_mm512_set1_epi64(32767)),rows);
}
HB_WIDE static inline __m512i add4(__m512i a,__m512i b,__m512i c,__m512i d) {
    return _mm512_add_epi16(_mm512_add_epi16(a,b),_mm512_add_epi16(c,d));
}
HB_WIDE static inline __m512i odd_bytes(__m512i r) { return _mm512_srai_epi16(r,8); }
HB_WIDE static inline __m512i even_bytes(__m512i r) { return odd_bytes(_mm512_slli_epi16(r,8)); }
HB_WIDE static void wide(const hb_model *m,const uint32_t *cp,size_t n,uint8_t *cut) {
    if (n<10) { packed(m,cp,n,cut); return; }
    __m512i last_odd=_mm512_setzero_si512(), last_pair=_mm512_setzero_si512();
    __m512i last_one=_mm512_setzero_si512(), last_two=_mm512_setzero_si512();
    for (size_t i=0;i<n+4;i+=8) {
        const uint32_t *x=cp-2+i;
        __mmask8 load=(n+4-i>=8)?255:(1u<<(n+4-i))-1;
        __m256i a=_mm256_maskz_loadu_epi32(load,x-2);
        __m256i b=_mm256_maskz_loadu_epi32(load,x-1);
        __m256i c=_mm256_maskz_loadu_epi32(load,x);
        __m256i d=_mm256_maskz_loadu_epi32(load,x+1);
        __m256i key=_mm256_and_si256(c,_mm256_set1_epi32(65535));
        __m256i h2=_mm256_add_epi32(_mm256_mullo_epi32(c,_mm256_set1_epi32(2654435761u)),_mm256_mullo_epi32(d,_mm256_set1_epi32(2246822519u)));
        __m256i h3=_mm256_add_epi32(h2,_mm256_mullo_epi32(b,_mm256_set1_epi32(3266489917u)));
        __m256i h4=_mm256_add_epi32(h3,_mm256_mullo_epi32(a,_mm256_set1_epi32(668265263u)));
        __m512i p=_mm512_i32gather_epi64(key,m->unigram,8);
        __m512i q=gather(m,h2,2),r=gather(m,h3,3),u=gather(m,h4,4);
        /* In each lane store the script and dictionary mask 32 bits
           apart. Three parallel shifts form six consecutive octal digits. */
        __m512i one=_mm512_srli_epi64(p,48);
        one=_mm512_mask_or_epi64(one,_mm512_movepi64_mask(q),one,_mm512_set1_epi64(1LL<<32));
        one=_mm512_mask_or_epi64(one,_mm512_movepi64_mask(r),one,_mm512_set1_epi64(2LL<<32));
        one=_mm512_mask_or_epi64(one,_mm512_movepi64_mask(u),one,_mm512_set1_epi64(4LL<<32));
        __m512i two=_mm512_or_si512(one,_mm512_slli_epi64(_mm512_alignr_epi64(one,last_one,7),3));
        __m512i four=_mm512_or_si512(two,_mm512_slli_epi64(_mm512_alignr_epi64(two,last_two,6),6));
        __m512i six=_mm512_or_si512(four,_mm512_slli_epi64(_mm512_alignr_epi64(two,last_two,4),12));
        last_one=one;
        last_two=two;
        __m256i ti=_mm512_cvtepi64_epi32(six);
        __m256i li=_mm256_and_si256(_mm512_cvtepi64_epi32(_mm512_srli_epi64(six,32)),_mm256_set1_epi32(32767));
        __m256i ts=_mm256_i32gather_epi32(m->bias,ti,4);
        __m256i ls=_mm256_i32gather_epi32(m->lex,li,4);
        /* Sum along diagonals. Pair w[0] here with w[1] one position
           back, likewise for w[2..5]. The three pairs contribute at
           displacements 0, 2 and 4. The top 16 bits are never scored. */
        __m512i odd=add4(odd_bytes(p),odd_bytes(q),odd_bytes(r),odd_bytes(u));
        __m512i even=add4(even_bytes(p),even_bytes(q),even_bytes(r),even_bytes(u));
        __m512i pair=_mm512_add_epi16(even,_mm512_alignr_epi64(odd,last_odd,7));
        last_odd=odd;
        __m512i score=_mm512_add_epi16(pair,_mm512_srli_epi64(_mm512_alignr_epi64(pair,last_pair,6),16));
        score=_mm512_add_epi16(score,_mm512_srli_epi64(_mm512_alignr_epi64(pair,last_pair,4),32));
        last_pair=pair;
        __m256i acc=_mm256_cvtepi16_epi32(_mm512_cvtepi64_epi16(score));
        acc=_mm256_add_epi32(acc,ts);
        acc=_mm256_add_epi32(acc,ls);
        __m128i out=_mm256_cvtepi32_epi8(_mm256_srli_epi32(_mm256_cmpgt_epi32(acc,_mm256_setzero_si256()),31));
        /* Five rows prime the window. The first vector yields three
           scores. The final, mandatory cut is outside the scored range. */
        if (i) _mm_mask_storeu_epi8(cut+i-5,load,out);
        else _mm_mask_storeu_epi8(cut,7,_mm_srli_si128(out,5));
    }
    cut[n-1]=1;
}
#endif
hb_kernel hb_select(void) {
#if defined(__SSE2__) && !defined(HY_SCALAR)
    if (__builtin_cpu_supports("avx2") && __builtin_cpu_supports("avx512f") &&
        __builtin_cpu_supports("avx512dq") && __builtin_cpu_supports("avx512vl") &&
        __builtin_cpu_supports("avx512bw")) return wide;
    if (__builtin_cpu_supports("sse4.1")) return packed;
#endif
    return hb_scalar;
}
void hb_predict(const hb_model *m,const uint32_t *cp,size_t n,uint8_t *cut) {
    if (n) hb_select()(m,cp,n,cut);
}
