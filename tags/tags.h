#ifndef HAYATE_TAGS_H
#define HAYATE_TAGS_H
#include "hayate.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ht_model ht_model;
ht_model *ht_load(const char *path);
void ht_prefault(const ht_model *m);
void ht_destroy(ht_model *m);
/* Caller owns UTF-8 bytes up to tokens[count-1].end. No sentinel required.
 * Offsets must be ordered. Only token IDs are overwritten. */
int ht_tag(const ht_model *m, const char *utf8, hy_token *tokens, size_t count);
/* Retry only unknown surfaces, before resolving ambiguous neighbours.
   The callback returns the byte count of an alternate spelling or zero. */
typedef size_t (*ht_alias)(const char *,size_t,char *,size_t);
int ht_tag_variant(const ht_model *m,const char *utf8,hy_token *tokens,
                   size_t count,ht_alias alternate);
/* Lexical evidence for the boundary pass. 0 absent, 1 dictionary,
   2 observed in training or covered by a shared stem decision tree. */
const char *ht_base_pos(const ht_model *m,const char *s,size_t n);
int ht_evidence(const ht_model *m,const char *surface,size_t n);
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
