/* Memory-only 2D RGB565 helpers: logical coordinates, 2x physical raster.
 * No framebuffer sample/expand pass; shade each original HD pixel.
 * No PAPP or ESP-IDF dependency. Caller owns the target and its stride. */
#pragma once
#include <stdint.h>
#include <stddef.h>
typedef uint32_t p4g_u32_alias __attribute__((may_alias));
static inline uint32_t p4g_shade2(uint32_t v,int keep)
{
    uint32_t o=0;
    if(keep&4)o+=(v>>1)&0x7bef7befu;
    if(keep&2)o+=(v>>2)&0x39e739e7u;
    if(keep&1)o+=(v>>3)&0x18e318e3u;
    return o;
}
static inline void p4g_fill2x(uint16_t *p,int stride,int w,int h,int x,int y,int rw,int rh,uint16_t c)
{
    if(rw<=0||rh<=0||stride<2*w)return;
    int x1=x+rw,y1=y+rh;
    if(x<0)x=0;if(y<0)y=0;
    if(x1>w)x1=w;if(y1>h)y1=h;
    if(x>=x1||y>=y1)return;
    uint32_t c2=c|((uint32_t)c<<16);
    for(int j=2*y;j<2*y1;j++){
        uint16_t *r=p+(size_t)j*stride+2*x;
        int n=2*(x1-x);
        if((uintptr_t)r&3){for(int i=0;i<n;i++)r[i]=c;}
        else{p4g_u32_alias *q=(p4g_u32_alias *)(void *)r;for(int i=0;i<n/2;i++)q[i]=c2;}
    }
}
static inline void p4g_shade2x(uint16_t *p,int stride,int w,int h,int x,int y,int x1,int y1,int keep)
{
    if(keep>=8||stride<2*w)return;
    if(x<0)x=0;if(y<0)y=0;
    if(x1>w)x1=w;if(y1>h)y1=h;
    if(x>=x1||y>=y1)return;
    for(int j=2*y;j<2*y1;j++){
        uint16_t *r=p+(size_t)j*stride+2*x;
        int n=2*(x1-x);
        if((uintptr_t)r&3){for(int i=0;i<n;i++)r[i]=(uint16_t)p4g_shade2(r[i],keep);}
        else{p4g_u32_alias *q=(p4g_u32_alias *)(void *)r;for(int i=0;i<n/2;i++)q[i]=p4g_shade2(q[i],keep);}
    }
}
