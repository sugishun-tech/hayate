#ifndef HAYATE_SWIFT_H
#define HAYATE_SWIFT_H
#include <stdint.h>
#include <stddef.h>
typedef struct hs_model hs_model;
hs_model *hs_load(const char *);
void hs_prefault(const hs_model *m);
typedef void (*hs_kernel)(const hs_model *,const uint32_t *,size_t,uint8_t *);
hs_kernel hs_select(void);
void hs_destroy(hs_model *);
/* cp must have four accessible zero entries before and after n symbols. */
void hs_predict(const hs_model *, const uint32_t *cp, size_t n, uint8_t *cut);
void hs_scalar(const hs_model *, const uint32_t *cp, size_t n, uint8_t *cut);
#endif
