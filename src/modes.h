#ifndef HAYATE_MODES_H
#define HAYATE_MODES_H
#include "hayate.h"
#include <stdbool.h>

/* Keep the public numeric values stable. In particular the new tagged mode
   follows the three original segmentation-only modes. */
static inline bool practical(hy_mode mode) {
    return mode==HY_PRACTICAL || mode==HY_PRACTICAL_SEG;
}
static inline bool want_tags(hy_mode mode) {
    return (mode>=HY_SWIFT && mode<=HY_BALANCED) || mode==HY_PRACTICAL;
}
static inline bool need_lexicon(hy_mode mode) {
    return want_tags(mode) || mode==HY_PRACTICAL_SEG;
}
static inline hy_mode segment_mode(hy_mode mode) {
    if (mode==HY_PRACTICAL) return HY_PRACTICAL_SEG;
    return want_tags(mode) ? (hy_mode)(mode+3) : mode;
}
#endif
