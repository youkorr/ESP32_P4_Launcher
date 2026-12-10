/* Experimental corner AA for native RGB565. Run once after e3d_end,
 * before 2D HUD. Three immutable source rows; no framebuffer copy.
 * Not MSAA: conservative postprocess, no depth/geometry changes. */
#pragma once
#include <stdint.h>
#include <string.h>
#define P4G_AA_MAX_W 640
static inline unsigned p4g_aa_diff(uint16_t a, uint16_t b)
{
    int r=(int)(a>>11)-(int)(b>>11);
    int g=(int)((a>>6)&31)-(int)((b>>6)&31);
    int bl=(int)(a&31)-(int)(b&31);
    unsigned ar=(unsigned)(r<0?-r:r), ag=(unsigned)(g<0?-g:g), ab=(unsigned)(bl<0?-bl:bl);
    unsigned m=ar>ag?ar:ag;
    return m>ab?m:ab;
}
static inline uint16_t p4g_aa_blend(uint16_t c,uint16_t a,uint16_t b)
{
    unsigned r=(6u*(c>>11)+(a>>11)+(b>>11)+4u)>>3;
    unsigned g=(6u*((c>>5)&63u)+((a>>5)&63u)+((b>>5)&63u)+4u)>>3;
    unsigned bl=(6u*(c&31u)+(a&31u)+(b&31u)+4u)>>3;
    return (uint16_t)((r<<11)|(g<<5)|bl);
}
static inline void p4g_aa(uint16_t *pixels,int w,int h,int stride)
{
    if(!pixels||w<3||w>P4G_AA_MAX_W||h<3||stride<w)return;
    /* Single caller, after renderer workers have joined; static scratch is not reentrant. */
    static uint16_t rows[3][P4G_AA_MAX_W];
    memcpy(rows[0],pixels,(size_t)w*sizeof(uint16_t));
    memcpy(rows[1],pixels+stride,(size_t)w*sizeof(uint16_t));
    for(int y=1;y<h-1;++y){
        uint16_t *n=rows[(y-1)%3],*c=rows[y%3],*s=rows[(y+1)%3];
        memcpy(s,pixels+(size_t)(y+1)*stride,(size_t)w*sizeof(uint16_t));
        uint16_t *out=pixels+(size_t)y*stride;
        for(int x=1;x<w-1;++x){
            uint16_t p=c[x],u=n[x],d=s[x],l=c[x-1],r=c[x+1];
            if(u==d||l==r)continue;
            unsigned du=p4g_aa_diff(p,u),dd=p4g_aa_diff(p,d);
            unsigned dl=p4g_aa_diff(p,l),dr=p4g_aa_diff(p,r);
            /* Only two adjacent high-contrast neighbours and two
             * centre-like neighbours: do not blur straight edges or dots. */
            if(du>=9&&dl>=9&&dd<=4&&dr<=4&&p4g_aa_diff(u,l)<=4)
                out[x]=p4g_aa_blend(p,u,l);
            else if(du>=9&&dr>=9&&dd<=4&&dl<=4&&p4g_aa_diff(u,r)<=4)
                out[x]=p4g_aa_blend(p,u,r);
            else if(dd>=9&&dl>=9&&du<=4&&dr<=4&&p4g_aa_diff(d,l)<=4)
                out[x]=p4g_aa_blend(p,d,l);
            else if(dd>=9&&dr>=9&&du<=4&&dl<=4&&p4g_aa_diff(d,r)<=4)
                out[x]=p4g_aa_blend(p,d,r);
        }
    }
}
