/* HD-only 2x HUD adapter: no runtime divisions and no repeated scan of
 * unchanged border pixels. Same sampled-color semantics as scaled_hud.h. */
#pragma once
#include <stdint.h>
#include <stddef.h>
static inline void fast_hud_begin(uint16_t *logical,const uint16_t *hd,int stride)
{
    for(int y=0;y<H;++y){
        const uint16_t *src=hd+(size_t)(2*y)*stride;
        uint16_t *dst=logical+(size_t)y*W;
        for(int x=0;x<VX;++x)dst[x]=0;
        for(int x=VX;x<VR;++x)dst[x]=src[2*x];
        for(int x=VR;x<W;++x)dst[x]=0;
    }
}
static inline void fast_hud_end(const uint16_t *logical,uint16_t *hd,int stride)
{
    for(int y=0;y<H;++y){
        uint16_t *a=hd+(size_t)(2*y)*stride,*b=a+stride;
        const uint16_t *src=logical+(size_t)y*W;
        for(int x=0;x<VX;++x)a[2*x]=a[2*x+1]=b[2*x]=b[2*x+1]=src[x];
        for(int x=VX;x<VR;++x){
            uint16_t c=src[x];
            if(c!=a[2*x])a[2*x]=a[2*x+1]=b[2*x]=b[2*x+1]=c;
        }
        for(int x=VR;x<W;++x)a[2*x]=a[2*x+1]=b[2*x]=b[2*x+1]=src[x];
    }
}
