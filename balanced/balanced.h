#ifndef HAYATE_BALANCED_H
#define HAYATE_BALANCED_H
#include <stdint.h>
#include <stddef.h>
typedef struct hb_model hb_model;
hb_model *hb_load(const char *);
void hb_prefault(const hb_model *m);
typedef void (*hb_kernel)(const hb_model *,const uint32_t *,size_t,uint8_t *);
hb_kernel hb_select(void);
void hb_destroy(hb_model *);
/* cp must have four accessible zero entries before and after n symbols. */
void hb_predict(const hb_model *, const uint32_t *cp, size_t n, uint8_t *cut);
void hb_scalar(const hb_model *, const uint32_t *cp, size_t n, uint8_t *cut);
#endif
