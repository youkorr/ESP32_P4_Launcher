#include "ortho_overlay.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    enum {W=80,H=16,N=W*H};
    uint16_t g[N+2];for(int i=0;i<N+2;i++)g[i]=0x1234;
    ortho_overlay_draw(g+1,W,H,"FPS 42 CPU 72% S 159K P 25M");
    assert(g[0]==0x1234&&g[N+1]==0x1234&&g[N]==0x1234);
    int green=0;for(int i=1;i<=N;i++)green+=g[i]==0x07e0;assert(green>0);
    assert(ortho_cpu_percent(500,500,1000)==50);
    assert(ortho_cpu_percent(0,0,1000)==100);
    assert(ortho_cpu_percent(1000,1000,1000)==0);
    assert(ortho_cpu_percent(1001,1001,1000)==0);
    assert(ortho_cpu_percent(0,0,0)==-1);
    puts("Overlay bounds, glyph pixels and dual-core CPU math: OK");
}
