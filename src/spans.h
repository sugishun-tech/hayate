#ifndef HAYATE_SPANS_H
#define HAYATE_SPANS_H
#include <stddef.h>
#include <stdint.h>

/* Preserve interiors when applying optional user-dictionary entries. */
enum { HY_LOCKED=2 };
/* Refine an existing segmentation of one whitespace-free run. cut[i] is
   1 for a boundary, 0 or HY_LOCKED otherwise. No sentinel and no changes to the source. */
void hy_protect_spans(const uint32_t *cp, size_t n, uint8_t *cut);
#endif
