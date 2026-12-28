#ifndef HAYATE_UTF8_H
#define HAYATE_UTF8_H
#include <stddef.h>
#include <stdint.h>

/* Bounded scalar decoder; no sentinel byte or padding required. */
static inline unsigned decode(const unsigned char *p, size_t n, uint32_t *cp) {
    uint32_t a=p[0];
    if (a<128) { *cp=a; return 1; }
    if (a<194 || a>244 || n<2 || (p[1]&192)!=128) return 0;
    if (a<224) { *cp=((a&31)<<6)|(p[1]&63); return 2; }
    if (n<3 || (p[2]&192)!=128) return 0;
    uint32_t b=((a&15)<<12)|((p[1]&63)<<6)|(p[2]&63);
    if (a<240) {
        if (b<2048 || (b>=0xd800 && b<=0xdfff)) return 0;
        *cp=b; return 3;
    }
    if (n<4 || (p[3]&192)!=128) return 0;
    b=(b<<6)|(p[3]&63);
    if (b<65536 || b>0x10ffff) return 0;
    *cp=b; return 4;
}
#endif
