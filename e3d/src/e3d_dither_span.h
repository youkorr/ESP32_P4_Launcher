/* Exact fast path for a bounded RGB565 Bayer span.
 * Inspired by Claude-assisted e3d_quality a5e09cf: no per-pixel clamp
 * when the original span cannot saturate; unroll a complete Bayer period.
 * Unlike a triangle-wide heuristic, the bound is on the actual span. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define P4G_CMAX (255*65536)
static inline bool p4g_dither_room(int32_t c,int32_t d,int n)
{
    if(n<=0)return false;
    int64_t end=(int64_t)c+(int64_t)d*(n-1);
    return c>=0&&c<=P4G_CMAX-8*65536&&end>=0&&end<=P4G_CMAX-8*65536;
}
static inline uint16_t p4g_pack565_dn(int32_t r,int32_t g,int32_t b,int t)
{
    r+=t<<15;g+=t<<14;b+=t<<15;
    return (uint16_t)(((r>>8)&0xf800)|((g>>13)&0x07e0)|(b>>19));
}
static inline bool p4g_dither_span(uint16_t *fb,int32_t *z,uint8_t *st,int n,
    int32_t w,int32_t dw,int32_t r,int32_t g,int32_t b,int32_t dr,int32_t dg,int32_t db,
    const uint8_t *bt,int xs)
{
    if(n<8||!p4g_dither_room(r,dr,n)||!p4g_dither_room(g,dg,n)||!p4g_dither_room(b,db,n))return false;
    const int t0=bt[xs&3],t1=bt[(xs+1)&3],t2=bt[(xs+2)&3],t3=bt[(xs+3)&3];
    int i=0;
#define P4G_STEP() (w+=dw,r+=dr,g+=dg,b+=db,++i)
#define P4G_FLOOR(T) do{z[i]=w;st[i]=1;fb[i]=p4g_pack565_dn(r,g,b,(T));P4G_STEP();}while(0)
#define P4G_DEPTH(T) do{if(w>z[i]){z[i]=w;fb[i]=p4g_pack565_dn(r,g,b,(T));}P4G_STEP();}while(0)
    if(st){
        for(;i+4<=n;){P4G_FLOOR(t0);P4G_FLOOR(t1);P4G_FLOOR(t2);P4G_FLOOR(t3);}
        for(;i<n;){P4G_FLOOR(bt[(xs+i)&3]);}
    }else{
        for(;i+4<=n;){P4G_DEPTH(t0);P4G_DEPTH(t1);P4G_DEPTH(t2);P4G_DEPTH(t3);}
        for(;i<n;){P4G_DEPTH(bt[(xs+i)&3]);}
    }
#undef P4G_DEPTH
#undef P4G_FLOOR
#undef P4G_STEP
    return true;
}
