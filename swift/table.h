#ifndef HAYATE_TABLE_H
#define HAYATE_TABLE_H
#include <stdint.h>
#include <stddef.h>
#define HS_MAGIC "HYSW0001"
enum { HS_U=1<<14, HS_B=1<<17, HS_T=1<<17, HS_TYPES=1<<18,
       HS_ROWS=HS_U+HS_B+HS_T };
typedef struct { int8_t w[8]; } hs_row;
struct hs_model {
    char magic[8];
    uint32_t dimensions[6];
    uint8_t script[65536];
    int16_t bias[HS_TYPES];
    hs_row row[HS_ROWS];
};
/* Explicit collisions implement parameter sharing, never word identity. */
static inline uint32_t hs_one(uint32_t c) { return (c*2654435761u)>>(32-14); }
static inline uint32_t hs_two(uint32_t a,uint32_t b) {
    return HS_U + ((a*2246822519u+b*3266489917u)>>(32-17));
}
static inline uint32_t hs_three(uint32_t a,uint32_t b,uint32_t c) {
    return HS_U+HS_B+((a*374761393u+b*668265263u+c*2654435761u)>>(32-17));
}
static inline uint32_t hs_type(const hs_model *m,uint32_t c) {
    return m->script[c&65535u];
}
#endif
