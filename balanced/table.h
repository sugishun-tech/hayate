#ifndef HAYATE_BAL_TABLE_H
#define HAYATE_BAL_TABLE_H
#include <stdint.h>
#include <stddef.h>
#define HB_MAGIC "HYSW0002"
#ifndef HB_BITS
#define HB_BITS 20
#endif
#ifndef HB_MAX
#define HB_MAX 4
#endif
enum { HB_U=65536, HB_B=1<<HB_BITS, HB_TYPES=1<<18,
       HB_ROWS=HB_U+(HB_MAX-1)*HB_B };
typedef struct { int8_t w[6]; uint16_t sig; } hb_row;
typedef struct hb_disk {
    char magic[8];
    uint32_t dimensions[6];
    uint8_t script[65536];
    int16_t bias[HB_TYPES];
    int16_t lex[32768];
    hb_row row[HB_ROWS];
} hb_disk;
static inline uint32_t hb_hash(const uint32_t *p,unsigned len) {
    uint32_t h=p[0]*2654435761u+p[1]*2246822519u;
    if (len>=3) h+=p[-1]*3266489917u;
    if (len>=4) h+=p[-2]*668265263u;
    return h;
}
static inline uint32_t hb_id(unsigned len,uint32_t h){
    return HB_U+(len-2)*HB_B+(h>>(32-HB_BITS));
}
static inline uint32_t hb_type(const hb_disk *m,uint32_t c) {
    return m->script[c&65535u];
}
#endif
