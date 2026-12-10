/* Rational scaling of the logical HUD onto a genuinely higher-resolution
 * render target. Stride is measured in pixels and may contain padding. */
#pragma once
#include <stdint.h>
#include <stddef.h>
static inline void scaled_hud_begin(uint16_t *logical,const uint16_t *hd,int stride,int num,int den)
{
    for(int y=0;y<H;++y){
        const uint16_t *src=hd+(size_t)(y*num/den)*stride;
        uint16_t *dst=logical+(size_t)y*W;
        for(int x=0;x<VX;++x)dst[x]=0;
        for(int x=VX;x<VR;++x)dst[x]=src[x*num/den];
        for(int x=VR;x<W;++x)dst[x]=0;
    }
}
static inline void scaled_hud_end(const uint16_t *logical,uint16_t *hd,int stride,int num,int den)
{
    for(int y=0;y<H;++y){
        int y0=y*num/den,y1=(y+1)*num/den;
        const uint16_t *src=logical+(size_t)y*W;
        uint16_t *a=hd+(size_t)y0*stride;
        for(int x=0;x<W;++x){
            int x0=x*num/den;
            uint16_t c=src[x];
            if(x>=VX&&x<VR&&c==a[x0])continue;
            int x1=(x+1)*num/den;
            for(int yy=y0;yy<y1;++yy){
                uint16_t *dst=hd+(size_t)yy*stride;
                for(int xx=x0;xx<x1;++xx)dst[xx]=c;
            }
        }
    }
}
