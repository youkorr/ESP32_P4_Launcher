/* 8 RGB565 pixels per vector. Only aligned full groups are passed here.
 * Each asm block loads its own key, so no vector register state is assumed
 * across C code. The two translation units use different chip encodings. */
#include <stdint.h>
#include <stddef.h>
void OGE_SIMD_FN(uint16_t *d, const uint16_t *s, size_t count)
{
    static const uint16_t keys[8] __attribute__((aligned(16))) =
        {0xf81f,0xf81f,0xf81f,0xf81f,0xf81f,0xf81f,0xf81f,0xf81f};
    for (size_t i=0;i<count;i+=8) {
        register const uint16_t *src __asm__("a2") = s+i;
        register uint16_t *dst __asm__("a3") = d+i;
        register const uint16_t *key __asm__("a4") = keys;
        __asm__ volatile(
            "esp.vld.128.ip q0, %[s], 0\n\t"
            "esp.vld.128.ip q1, %[d], 0\n\t"
            "esp.vld.128.ip q2, %[k], 0\n\t"
            "esp.vcmp.eq.s16 q3, q0, q2\n\t"
            "esp.xorq q4, q0, q1\n\t"
            "esp.andq q4, q4, q3\n\t"
            "esp.xorq q0, q0, q4\n\t"
            "esp.vst.128.ip q0, %[d], 0"
            : [s] "+r"(src), [d] "+r"(dst), [k] "+r"(key) : : "memory");
    }
}
