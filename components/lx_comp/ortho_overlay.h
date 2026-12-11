/* SPDX-License-Identifier: MIT — tiny bounded RGB565 overlay, immutable source handled by caller. */
#pragma once
#include <stdint.h>
#include <stddef.h>
static inline unsigned ortho_glyph(char c){
    static const unsigned d[]={0x7b6f,0x2492,0x73e7,0x73cf,0x5bc9,0x79cf,0x79ef,0x7249,0x7bef,0x7bcf};
    if(c>='0'&&c<='9')return d[c-'0'];
    switch(c){case 'F':return 0x79a4;case 'P':return 0x7be4;case 'S':return 0x79cf;case 'C':return 0x7927;case 'U':return 0x5b6f;case 'R':return 0x7bed;case 'A':return 0x2bed;case 'M':return 0x5fed;case 'K':return 0x5bad;case 'H':return 0x5bed;case 'X':return 0x5aad;case '-':return 0x01c0;case ':':return 0x0410;case '%':return 0x52a5;default:return 0;}
}
static inline void ortho_overlay_draw(uint16_t *p,int w,int h,const char *text){
    if(!p||!text||w<12||h<8)return;
    const int scale=w>=600?2:1, cw=4*scale, ch=5*scale;
    if(h<ch+4)return;
    int n=0;while(text[n]&&n<(w-4)/cw)n++;
    for(int y=0;y<ch+4;y++)for(int x=0;x<n*cw+4;x++)p[(size_t)y*w+x]=0;
    for(int i=0;i<n;i++){unsigned glyph=ortho_glyph(text[i]);
        for(int y=0;y<5;y++)for(int x=0;x<3;x++)if(glyph&(1u<<(14-y*3-x)))
            for(int dy=0;dy<scale;dy++)for(int dx=0;dx<scale;dx++)
                p[(size_t)(2+y*scale+dy)*w+2+i*cw+x*scale+dx]=0x07e0;
    }
}
static inline int ortho_cpu_percent(uint32_t idle0,uint32_t idle1,uint64_t elapsed){
    if(!elapsed)return -1;
    uint64_t cap=2*elapsed,idle=(uint64_t)idle0+idle1;
    if(idle>cap)idle=cap;
    return (int)((100*(cap-idle)+cap/2)/cap);
}
