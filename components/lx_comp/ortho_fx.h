/* SPDX-License-Identifier: MIT
 * Source-resolution RGB565 adaptive corner AA, not geometry AA or FXAA.
 * Separate immutable source and destination; no additional frame-sized SRAM. */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
static inline int ofx_abs(int x){return x<0?-x:x;}
static inline int ofx_min(int a,int b){return a<b?a:b;}
static inline int ofx_max(int a,int b){return a>b?a:b;}
static inline int ofx_luma(uint16_t c){return (c>>11)*2+((c>>5)&63)*2+(c&31)*2;}
static inline uint16_t ofx_blend(uint16_t c,uint16_t a,uint16_t b,int profile,int x,int y){
    int w=profile==2?2:1,k=8-2*w;
    static const uint8_t round2[4]={1,5,7,3};
    int r=profile==2?round2[(x&1)|((y&1)<<1)]:4;
    int rr=(k*(c>>11)+w*((a>>11)+(b>>11))+r)>>3;
    int gg=(k*((c>>5)&63)+w*(((a>>5)&63)+((b>>5)&63))+r)>>3;
    int bb=(k*(c&31)+w*((a&31)+(b&31))+r)>>3;
    return (uint16_t)((rr<<11)|(gg<<5)|bb);
}
static inline int ofx_detail(int c,int n,int s,int w,int e){
    int d=4*c-n-s-w-e,step=d>=4?1:d<=-4?-1:0;
    int lo=ofx_min(c,ofx_min(ofx_min(n,s),ofx_min(w,e)));
    int hi=ofx_max(c,ofx_max(ofx_max(n,s),ofx_max(w,e)));
    return ofx_min(hi,ofx_max(lo,c+step));
}
static inline uint16_t ofx_sharp(uint16_t c,uint16_t n,uint16_t s,uint16_t w,uint16_t e){
    return (uint16_t)((ofx_detail(c>>11,n>>11,s>>11,w>>11,e>>11)<<11)|
    (ofx_detail((c>>5)&63,(n>>5)&63,(s>>5)&63,(w>>5)&63,(e>>5)&63)<<5)|
     ofx_detail(c&31,n&31,s&31,w&31,e&31));
}
static inline uint32_t ortho_fx_apply(const uint16_t *src,uint16_t *dst,int w,int h,int profile){
    if(!src||!dst||src==dst||w<=0||h<=0)return 0;
    size_t bytes=(size_t)w*h*2;
    if(w<3||h<3||profile<1||profile>2){memcpy(dst,src,bytes);return 0;}
    memcpy(dst,src,(size_t)w*2);
    memcpy(dst+(size_t)(h-1)*w,src+(size_t)(h-1)*w,(size_t)w*2);
    uint32_t changed=0;
    int threshold=profile==2?20:32;
    for(int y=1;y<h-1;y++){
        const uint16_t *p=src+(size_t)y*w;
        uint16_t *q=dst+(size_t)y*w;
        q[0]=p[0];q[w-1]=p[w-1];
        for(int x=1;x<w-1;x++){
            uint16_t c=p[x],n=p[x-w],s=p[x+w],a=p[x-1],b=p[x+1],out=c;
            if(n==c&&s==c&&a==c&&b==c){q[x]=c;continue;}
            int lc=ofx_luma(c),ln=ofx_luma(n),ls=ofx_luma(s),la=ofx_luma(a),lb=ofx_luma(b);
            int an=ofx_abs(ln-lc),as=ofx_abs(ls-lc),aw=ofx_abs(la-lc),ae=ofx_abs(lb-lc);
            int peak=ofx_max(ofx_max(an,as),ofx_max(aw,ae));
            /* Two adjacent neighbors across a corner, opposite pair on the
             * center side: avoid straight edges and isolated thin lines. */
            if(peak>=threshold){
                int near=peak/3,edge=ofx_max(threshold,peak*2/3);
                if(an>=edge&&aw>=edge&&as<=near&&ae<=near&&ofx_abs(ln-la)<=near)out=ofx_blend(c,n,a,profile,x,y);
                else if(an>=edge&&ae>=edge&&as<=near&&aw<=near&&ofx_abs(ln-lb)<=near)out=ofx_blend(c,n,b,profile,x,y);
                else if(as>=edge&&aw>=edge&&an<=near&&ae<=near&&ofx_abs(ls-la)<=near)out=ofx_blend(c,s,a,profile,x,y);
                else if(as>=edge&&ae>=edge&&an<=near&&aw<=near&&ofx_abs(ls-lb)<=near)out=ofx_blend(c,s,b,profile,x,y);
            }else if(profile==2&&peak>=6)out=ofx_sharp(c,n,s,a,b);
            q[x]=out;changed+=out!=c;
        }
    }
    return changed;
}
