/* SPDX-License-Identifier: MIT
 * Indexed game pixels -> native RGB565, no intermediate full-frame copy.
 * Packed 32-bit stores on aligned little-endian P4 rows. memcpy preserves C
 * aliasing rules; compilers can emit a word store. Scalar fallback for odd
 * destination alignment/width. Source need not be aligned.
 */
#ifndef ORTHO_PALETTE_H
#define ORTHO_PALETTE_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>

static __attribute__((always_inline)) inline void
ortho_palette_row(uint16_t *dst, const uint8_t *src, size_t width,
                  const uint16_t lut[256])
{
    size_t x = 0;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    if (((uintptr_t)dst & 3u) == 2u && width) {
        dst[0] = lut[src[0]];
        x = 1;
    }
    if (((uintptr_t)(dst + x) & 3u) == 0u) {
        for (; width - x >= 4; x += 4) {
            uint32_t a = (uint32_t)lut[src[x]] |
                         ((uint32_t)lut[src[x + 1]] << 16);
            uint32_t b = (uint32_t)lut[src[x + 2]] |
                         ((uint32_t)lut[src[x + 3]] << 16);
            memcpy(dst + x, &a, sizeof(a));
            memcpy(dst + x + 2, &b, sizeof(b));
        }
    }
#endif
    for (; x < width; ++x) dst[x] = lut[src[x]];
}
#endif
