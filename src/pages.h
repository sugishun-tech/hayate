#ifndef HY_PAGES_H
#define HY_PAGES_H
#include <stddef.h>
#include <unistd.h>

/* Read one byte per mapped page. Unlike a readahead hint this also faults
   in the page table entries. No locking or guarantee against eviction. */
static inline void hy_touch_pages(const void *base, size_t bytes) {
    long page=sysconf(_SC_PAGESIZE);
    size_t step=page>0?(size_t)page:4096;
    const volatile unsigned char *p=base;
    for (size_t i=0;i<bytes;i+=step) (void)p[i];
}
#endif
