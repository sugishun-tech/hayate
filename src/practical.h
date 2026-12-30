#ifndef HAYATE_PRACTICAL_H
#define HAYATE_PRACTICAL_H
#include "../tags/tags.h"

/* Fold kana in the segmenter's private copy only. offset[n] is the
   exclusive end of the original run. */
size_t hy_fold_run(uint32_t *cp,uint32_t *offset,size_t n);
size_t hy_alternate(const char *s,size_t n,char *out,size_t capacity);
void hy_reconsider(const ht_model *tags,const char *text,const uint32_t *offset,
                   const int32_t *scores,size_t n,uint8_t *cut);
void hy_repetitions(const ht_model *tags,const char *text,const uint32_t *offset,
                    const uint32_t *cp,size_t n,uint8_t *cut);
#endif
