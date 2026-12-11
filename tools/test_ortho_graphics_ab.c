#include "ortho_graphics_ab.h"
#include "ortho_fx.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    for(int front=0;front<3;front++)for(int retired=-1;retired<3;retired++){
        int r=ortho_pick_fb(3,front,retired,false);assert(r>=0&&r<2&&r!=front);
        int o=ortho_pick_fb(3,front,retired,true);assert(o>=0&&o<3&&o!=front&&o!=retired);
    }
    assert(ortho_pick_fb(2,0,-1,false)==1);
    assert(ortho_pick_fb(2,1,-1,false)==0);
    assert(ortho_pick_fb(2,0,1,true)==-1);
    for(unsigned v=0;v<=65535;v++)for(int mode=1;mode<=2;mode++)assert(ortho_filter_pixel(v,v,v,mode)==v);
    uint16_t row[]={0xf800,0,0xffff,0x001f,0x07e0,0x1234},orig[6];
    for(int i=0;i<6;i++)orig[i]=row[i];
    ortho_filter_row(row,5,1);
    for(int i=1;i<4;i++)assert(row[i]==ortho_filter_pixel(orig[i-1],orig[i],orig[i+1],1));
    assert(row[0]==orig[0]&&row[4]==orig[4]&&row[5]==orig[5]);
    enum { W=32,H=24,N=W*H };
    uint16_t src[N],original[N],guard[N+2],strong[N];uint16_t *out=guard+1;
    guard[0]=0xbeef;guard[N+1]=0xcafe;
    for(int k=1;k<=2;k++){
        for(int i=0;i<N;i++)src[i]=0x7bef;
        assert(ortho_fx_apply(src,out,W,H,k)==0);assert(memcmp(src,out,sizeof(src))==0);
        for(int y=0;y<H;y++)for(int x=0;x<W;x++)src[y*W+x]=x>=W/2?0xffff:0;
        assert(ortho_fx_apply(src,out,W,H,k)==0);assert(memcmp(src,out,sizeof(src))==0);
        for(int y=0;y<H;y++)for(int x=0;x<W;x++)src[y*W+x]=y==H/2?0xffff:0;
        assert(ortho_fx_apply(src,out,W,H,k)==0);
        for(int y=0;y<H;y++)for(int x=0;x<W;x++)src[y*W+x]=x>=y+3?0xffff:0;
        memcpy(original,src,sizeof(src));
        uint32_t changed=ortho_fx_apply(src,out,W,H,k);
        assert(changed>0&&changed<(uint32_t)N/4);
        assert(memcmp(src,original,sizeof(src))==0);
        assert(guard[0]==0xbeef&&guard[N+1]==0xcafe);
        for(int x=0;x<W;x++){assert(out[x]==src[x]);assert(out[(H-1)*W+x]==src[(H-1)*W+x]);}
        for(int y=0;y<H;y++){assert(out[y*W]==src[y*W]);assert(out[y*W+W-1]==src[y*W+W-1]);}
        if(k==1)memcpy(strong,out,sizeof(strong));else assert(memcmp(out,strong,sizeof(strong))!=0);
        printf("Profile %d diagonal pixels changed: %u\n",k,(unsigned)changed);
    }
    assert(ortho_fx_apply(src,out,W,H,0)==0&&memcmp(src,out,sizeof(src))==0);
    puts("A/B selector, RGB565 uniform/straight/thin lines, diagonal AA, immutable input, boundaries: OK");
}
