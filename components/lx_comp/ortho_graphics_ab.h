/* SPDX-License-Identifier: MIT
 * Ortho Graphics A/B: pure selection and RGB565 final-image filters. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
static inline int ortho_pick_fb(int count,int front,int retired,bool overlap){
    if(front<0||front>=count||count<2)return -1;
    int limit=overlap?count:2;
    for(int i=0;i<limit;i++)if(i!=front&&(!overlap||i!=retired))return i;
    return -1;
}
static inline int ortho_channel(int a,int b,int c,int max,int filter){
    int v=filter==1?(a+2*b+c+2)/4:2*b-(a+c+1)/2;
    return v<0?0:v>max?max:v;
}
static inline uint16_t ortho_filter_pixel(uint16_t a,uint16_t b,uint16_t c,int filter){
    return (uint16_t)((ortho_channel(a>>11,b>>11,c>>11,31,filter)<<11)|
       (ortho_channel((a>>5)&63,(b>>5)&63,(c>>5)&63,63,filter)<<5)|
       ortho_channel(a&31,b&31,c&31,31,filter));
}
static inline void ortho_filter_row(uint16_t *p,int n,int filter){
    if(n<3||filter<1||filter>2)return;
    uint16_t a=p[0],b=p[1];
    for(int x=1;x<n-1;x++){uint16_t c=p[x+1];p[x]=ortho_filter_pixel(a,b,c,filter);a=b;b=c;}
}
