/* Host test: compare packed converter byte-for-byte with scalar reference. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../apps/common/v1compat/ortho_palette.h"

int main(void)
{
    uint16_t lut[256];
    uint8_t src[324];
    _Alignas(4) uint16_t out[326], expected[326];
    uint32_t rng = 0x12345678;
    for (unsigned round = 0; round < 8; ++round) {
        for (unsigned i = 0; i < 256; ++i) {
            rng = rng * 1664525u + 1013904223u;
            lut[i] = (uint16_t)(rng >> 16);
        }
        for (unsigned i = 0; i < sizeof(src); ++i) {
            rng = rng * 1664525u + 1013904223u;
            src[i] = (uint8_t)(rng >> 24);
        }
        for (unsigned off = 0; off < 2; ++off) {
            for (unsigned so = 0; so < 4; ++so) {
                for (unsigned n = 0; n <= 320; ++n) {
                    memset(out, 0xA5, sizeof(out));
                    memcpy(expected, out, sizeof(out));
                    for (unsigned i = 0; i < n; ++i)
                        expected[off + i] = lut[src[so + i]];
                    ortho_palette_row(out + off, src + so, n, lut);
                    assert(memcmp(out, expected, sizeof(out)) == 0);
                }
            }
        }
    }
    puts("Ortho palette: 20544 cases passed (including alignment and tails)");
    return 0;
}
