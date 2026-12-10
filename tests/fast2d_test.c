#include "e3d_dither_span.h"
#include "p4g_2d.h"
#include <assert.h>
#include <string.h>
enum {W=19,H=11,S=41,N=65};
static uint16_t pack(int32_t r,int32_t g,int32_t b,int t)
{
    r+=t<<15;g+=t<<14;b+=t<<15;
    if(r>P4G_CMAX)r=P4G_CMAX;
    if(g>P4G_CMAX)g=P4G_CMAX;
    if(b>P4G_CMAX)b=P4G_CMAX;
    return (uint16_t)(((r>>8)&0xf800)|((g>>13)&0x7e0)|(b>>19));
}
static void spans(void)
{
    uint32_t seed=123;
    const uint8_t bayer[]={3,11,1,9};
    for(int k=0;k<3000;k++){
        int n=8+k%57,xs=k&3,floor=k&1;
        int32_t z[N],refz[N];uint16_t a[N],b[N];uint8_t st[N],rst[N];
        for(int i=0;i<N;i++){seed=1664525u*seed+1013904223u;z[i]=refz[i]=(int32_t)(seed>>2);a[i]=b[i]=(uint16_t)seed;st[i]=rst[i]=2;}
        int32_t r=(100+k%30)*65536,g=(160+k%22)*65536,bv=80*65536;
        int32_t dr=(k%3-1)*30000,dg=(k%5-2)*13000,db=-19000,w=400000000,dw=-2220000;
        assert(p4g_dither_span(a,z,floor?st:NULL,n,w,dw,r,g,bv,dr,dg,db,bayer,xs));
        for(int i=0;i<n;i++,w+=dw,r+=dr,g+=dg,bv+=db)if(floor||w>refz[i]){refz[i]=w;b[i]=pack(r,g,bv,bayer[(xs+i)&3]);if(floor)rst[i]=1;}
        assert(!memcmp(a,b,sizeof a)&&!memcmp(z,refz,sizeof z)&&!memcmp(st,rst,sizeof st));
    }
    assert(!p4g_dither_room(255*65536,0,8));
    assert(!p4g_dither_room(10*65536,-65536,20));
    assert(!p4g_dither_room(10*65536,INT32_MAX,64));
}
static void hud(void)
{
    uint16_t a[S*2*H],b[S*2*H];
    for(int i=0;i<S*2*H;i++)a[i]=b[i]=(uint16_t)(i*127);
    p4g_fill2x(a,S,W,H,-3,2,12,20,0xf81f);
    p4g_shade2x(a,S,W,H,1,-2,18,8,5);
    for(int y=0;y<2*H;y++)for(int x=0;x<2*W;x++){
        if(x<18&&y>=4)b[y*S+x]=0xf81f;
        if(x>=2&&x<36&&y<16)b[y*S+x]=(uint16_t)p4g_shade2(b[y*S+x],5);
    }
    assert(!memcmp(a,b,sizeof a));
}
int main(void){spans();hud();return 0;}
