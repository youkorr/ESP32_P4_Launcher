#include "ortho_graphics_ab.h"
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
    puts("A/B framebuffer selection, RGB565 uniform preservation, row bounds: OK");
}
