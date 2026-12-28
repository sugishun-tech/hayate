#ifndef HAYATE_TAGS_H
#define HAYATE_TAGS_H
#include "hayate.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ht_model ht_model;
ht_model *ht_load(const char *path);
void ht_destroy(ht_model *m);
/* Caller owns UTF-8 bytes up to tokens[count-1].end. No sentinel required.
 * Offsets must be ordered. Only token IDs are overwritten. */
int ht_tag(const ht_model *m, const char *utf8, hy_token *tokens, size_t count);
int ht_get(const ht_model *m, uint32_t id, hy_features *out);
const char *ht_subpos(const ht_model *m, uint32_t id);
const char *ht_line(const ht_model *m, uint32_t id, size_t *len);
/* For unknown tokens only. Write kana as hiragana plus NUL to a separate
 * bytes+1 buffer. On failure discard output, which may be partial. */
int ht_reading(const char *surface, size_t bytes, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
