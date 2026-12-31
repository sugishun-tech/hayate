#ifndef HAYATE_PRECISION_H
#define HAYATE_PRECISION_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct hp_model hp_model;
/* The mapped file must not be modified or truncated while open. */
hp_model *hp_load(const char *path);
/* UD short units use the predicted boundaries without JUMAN heuristics. */
int hp_short_units(const hp_model *m);
void hp_prefault(const hp_model *m);
void hp_destroy(hp_model *m);
/* cp and cut are disjoint arrays of n elements. No whitespace splitting here.
   On success cut[i] marks a boundary AFTER scalar i, cut[n-1] = 1. */
int hp_predict(const hp_model *m,const uint32_t *cp,size_t n,uint8_t *cut);
/* Also return signed pre-threshold scores. A positive score denotes a
   boundary. The mandatory end of a run is assigned INT32_MAX. */
int hp_predict_scored(const hp_model *m,const uint32_t *cp,size_t n,
                      uint8_t *cut,int32_t *scores);
#ifdef __cplusplus
}
#endif
#endif
