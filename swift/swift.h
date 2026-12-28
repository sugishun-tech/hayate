#ifndef HAYATE_SWIFT_H
#define HAYATE_SWIFT_H
#include <stdint.h>
#include <stddef.h>
typedef struct hs_model hs_model;
hs_model *hs_load(const char *);
void hs_destroy(hs_model *);
/* cp must have four accessible zero entries before and after n symbols. */
void hs_predict(const hs_model *, const uint32_t *cp, size_t n, uint8_t *cut);
void hs_scalar(const hs_model *, const uint32_t *cp, size_t n, uint8_t *cut);
#endif
