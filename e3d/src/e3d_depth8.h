/* Exact signed 2.30 depth comparison, with no precision reduction.
 * Shared scalar oracle for the startup test and host tests. */
#pragma once
#include <stdint.h>
#include <stddef.h>

typedef void (*p4g_depth8_fn)(int32_t *z, const int32_t *candidate,
                              uint32_t *mask, int floor);
static inline void p4g_depth8_c(int32_t *z,const int32_t *candidate,uint32_t *mask,int floor)
{
    for(int i=0;i<8;i++){
        int pass=floor||candidate[i]>z[i];
        mask[i]=pass?UINT32_MAX:0;
        if(pass)z[i]=candidate[i];
    }
}
static inline int p4g_depth8_check(p4g_depth8_fn fn)
{
    if(!fn)return 0;
    int32_t z[8] __attribute__((aligned(16)));
    int32_t ref[8] __attribute__((aligned(16)));
    int32_t w[8] __attribute__((aligned(16)));
    uint32_t m[8] __attribute__((aligned(16))),r[8] __attribute__((aligned(16)));
    uint32_t seed=0x9e3779b9u;
    for(int test=0;test<256;test++){
        for(int i=0;i<8;i++){
            seed=seed*1664525u+1013904223u;
            z[i]=ref[i]=(int32_t)seed;
            seed=seed*1664525u+1013904223u;
            w[i]=(i==0||test%7==0)?z[i]:(int32_t)seed;
            if(test%13==0)w[i]=i&1?INT32_MIN:INT32_MAX;
        }
        int floor=(test%5)==0;
        p4g_depth8_c(ref,w,r,floor);fn(z,w,m,floor);
        for(int i=0;i<8;i++)if(z[i]!=ref[i]||m[i]!=r[i])return 0;
    }
    return 1;
}
