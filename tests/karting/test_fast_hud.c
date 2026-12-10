#include <assert.h>
#include <string.h>
#define W 10
#define H 10
#define VX 2
#define VR 8
#include "scaled_hud.h"
#include "fast_hud.h"
int main(void){
    enum { STRIDE=23,N=2*H*STRIDE };
    uint16_t a[N],b[N],la[W*H],lb[W*H];
    for(int i=0;i<N;++i)a[i]=(uint16_t)(i*17+1);
    memcpy(b,a,sizeof a);
    scaled_hud_begin(la,a,STRIDE,2,1);fast_hud_begin(lb,b,STRIDE);
    assert(!memcmp(la,lb,sizeof la));
    for(int i=0;i<W*H;i+=7)la[i]=lb[i]=0x1234;
    scaled_hud_end(la,a,STRIDE,2,1);fast_hud_end(lb,b,STRIDE);
    assert(!memcmp(a,b,sizeof a));
    return 0;
}
