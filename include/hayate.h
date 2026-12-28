#ifndef HAYATE_H
#define HAYATE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct hy_model hy_model;      /* immutable, shared */
typedef struct hy_worker hy_worker;    /* private per concurrent caller */
typedef enum { HY_SEGMENT, HY_FAST, HY_EXACT, HY_FULL, HY_SEARCH, HY_POINT,
               HY_SWIFT, HY_REFINE, HY_BALANCED, HY_SWIFT_SEG, HY_REFINE_SEG, HY_BALANCED_SEG,
               HY_PRACTICAL, HY_PRACTICAL_SEG } hy_mode;
typedef enum { HY_OK, HY_INVALID, HY_UTF8, HY_NOMEM, HY_MODEL, HY_SIZE, HY_IO, HY_THREAD } hy_status;
typedef struct { uint32_t start, end, id; } hy_token;
typedef struct {
    const char *lemma, *pos, *reading, *ctype, *cform;
    int unknown;
} hy_features;
typedef struct {
    const char *data;
    size_t size;
} hy_text;
typedef struct {
    hy_token *tokens;  /* caller supplies capacity, in tokens */
    size_t capacity, count;
    int status;
} hy_output;
const char *hy_error(int status);
int hy_parse_mode(const char *name, hy_mode *mode);
int hy_open(const char *path, hy_model **out);
/* Standalone learned model. Load one or more segmenters. A non-NULL
   tag file enables full morphological output. Both practical modes require
   refine and tags (the boundary pass uses the tag lexicon). All paths local. */
int hy_open_learned(const char *swift_path, const char *refine_path,
                    const char *balanced_path, const char *tag_path, hy_model **out);
/* As above, plus a standalone user .hyd compiled without --ipa. Only
   practical modes use the extra entries. The model owns the mapping. */
int hy_open_learned_with_user(const char *swift_path, const char *refine_path,
                    const char *balanced_path, const char *tag_path,
                    const char *user_path, hy_model **out);
/* Touch all mapped model pages now, e.g. before serving requests. */
void hy_prefault(const hy_model *m);
void hy_close(hy_model *m);
hy_worker *hy_new(const hy_model *m);
void hy_free(hy_worker *w);
/* Results valid until next analyze call or worker destruction.
   Offsets are UTF-8 bytes [start,end), never into a copied string. */
int hy_analyze(hy_worker *w, const char *data, size_t bytes, hy_mode mode,
               const hy_token **tokens, size_t *count);
/* Write surfaces separated by a single space; no LF or trailing NUL.
   out must not overlap data. A buffer of 2*bytes+1 always suffices. */
int hy_wakati(hy_worker *w, const char *data, size_t bytes, hy_mode mode,
              char *out,size_t capacity,size_t *written);
int64_t hy_cost(const hy_worker *w);  /* value for exact/full/segment */
int hy_get(const hy_model *m, uint32_t id, hy_features *out);
/* Predecode a contiguous range starting at first. Stops at the first
   unavailable ID or capacity, returns the number of records written. */
size_t hy_get_range(const hy_model *m,uint32_t first,hy_features *out,size_t capacity);
/* Write count records. Same string lifetime as hy_get. */
int hy_get_many(const hy_model *m,const hy_token *tokens,size_t count,hy_features *out);
/* Optional formatted suffix for the seven-column CLI, or NULL.
   Includes the leading tab and trailing LF. */
const char *hy_suffix(const hy_model *m, uint32_t id, size_t *bytes);
/* Optional reading for an unknown kana word. HY_INVALID for non-kana.
   Supply at least surface length + 1 bytes. Ignore output on failure. */
int hy_kana_reading(const char *surface,size_t n,char *out,size_t cap);
/* Search term. Writes a NUL-terminated string; provide >= surface bytes+1. */
int hy_key_n(const char *surface, size_t bytes, char *out, size_t capacity, size_t *written);
int hy_key(const char *surface, size_t bytes, char *out, size_t capacity);
/* As hy_key_n, additionally folding half-width kana and combining voicing
   marks. The result is a search term, not a replacement for the surface. */
int hy_practical_key_n(const char *surface, size_t bytes, char *out,
                       size_t capacity, size_t *written);
/* Synchronous, order preserving. Non-overlapping output buffers required. */
int hy_batch(const hy_model *m, const hy_text *in, hy_output *out,
             size_t docs, hy_mode mode, unsigned threads);
/* Newline-delimited streaming. Pass last=1 once to flush a partial record.
   The callback must consume its borrowed arguments before returning. */
typedef struct hy_stream hy_stream;
typedef int (*hy_sink)(void *ctx, hy_text input, const hy_token *tokens, size_t count);
hy_stream *hy_stream_new(const hy_model *m, hy_mode mode, hy_sink sink, void *ctx);
int hy_feed(hy_stream *s, const char *p, size_t n, int last);
void hy_stream_free(hy_stream *s);
#ifdef __cplusplus
}
#endif
#endif
