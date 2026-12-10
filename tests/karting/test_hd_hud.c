#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#define W 6
#define H 3
#define VX 1
#define VR 5
#include "hd_hud.h"
int main(void){
    uint16_t hd[4*W*H],logical[W*H];
    for(unsigned i=0;i<4*W*H;++i)hd[i]=(uint16_t)(i+1);
    hd_hud_begin(logical,hd);
    assert(logical[0]==0&&logical[1]==3);
    logical[2]=0xffff;
    uint16_t untouched=hd[3];
    hd_hud_end(logical,hd);
    assert(hd[3]==untouched);
    assert(hd[4]==0xffff&&hd[5]==0xffff&&hd[2*W+4]==0xffff&&hd[2*W+5]==0xffff);
    assert(hd[0]==0&&hd[1]==0&&hd[2*W]==0&&hd[2*W+1]==0);
    return 0;
}
