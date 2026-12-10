#include <assert.h>
#include <string.h>
#define W 10
#define H 10
#define VX 2
#define VR 8
#include "scaled_hud.h"
int main(void){
    const int ns[]={3,8,2},ds[]={2,5,1};
    for(int k=0;k<3;++k){
        int n=ns[k],d=ds[k],w=W*n/d,h=H*n/d,stride=w+3;
        uint16_t hd[20*23],old[20*23],logical[W*H];
        for(int i=0;i<20*23;++i)hd[i]=(uint16_t)(i+1);
        memcpy(old,hd,sizeof hd);
        scaled_hud_begin(logical,hd,stride,n,d);
        logical[3*W+4]=0xffff;
        scaled_hud_end(logical,hd,stride,n,d);
        for(int y=0;y<h;++y)for(int x=0;x<stride;++x){
            uint16_t expect=old[y*stride+x];
            if(x<VX*n/d||(x>=VR*n/d&&x<w))expect=0;
            if(y>=3*n/d&&y<4*n/d&&x>=4*n/d&&x<5*n/d)expect=0xffff;
            assert(hd[y*stride+x]==expect);
        }
    }
    return 0;
}
