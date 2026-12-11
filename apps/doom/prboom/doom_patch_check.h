#ifndef DOOM_PATCH_CHECK_H
#define DOOM_PATCH_CHECK_H
#include <stddef.h>
#include <stdint.h>
/* The existing renderer uses absolute 8-bit post positions, not tall-patch
 * relative deltas. Reject unsupported/malformed data before pointer math. */
typedef struct { const char *reason; unsigned column; uint32_t offset; } doom_patch_error_t;
static inline uint32_t doom_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
}
static inline int doom_patch_check(const void *data, size_t size, int strict_y, doom_patch_error_t *e) {
    const uint8_t *p = data;
    *e = (doom_patch_error_t){ "header", 0, 0 };
    if (!p || size < 8) return 0;
    unsigned w = p[0] | ((unsigned)p[1]<<8), h = p[2] | ((unsigned)p[3]<<8);
    e->reason = "dimensions";
    if (!w || !h || w > 2048 || h > 2048) return 0;
    size_t table = 8 + 4*(size_t)w;
    e->reason = "column table";
    if (table > size) return 0;
    for (unsigned x=0; x<w; ++x) {
        size_t pos = doom_le32(p+8+4*x);
        e->column=x; e->offset=(uint32_t)pos; e->reason="column offset";
        if (pos < table || pos >= size) return 0;
        unsigned posts=0;
        for (;;) {
            e->offset=(uint32_t)pos; e->reason="missing terminator";
            if (pos >= size) return 0;
            if (p[pos] == 255) break;
            e->reason="post bounds";
            if (size-pos < 4 || p[pos+1] > size-pos-4) return 0;
            e->reason="post exceeds patch height";
            if (strict_y && (unsigned)p[pos]+p[pos+1] > h) return 0;
            e->reason="too many posts";
            if (++posts > 2048) return 0;
            pos += 4+(size_t)p[pos+1];
        }
    }
    return 1;
}
#endif
