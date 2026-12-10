#include <assert.h>
#include "quality_aa.h"
int main(void)
{
    uint16_t p[7][9], old[7][9];
    for(int y=0;y<7;++y)for(int x=0;x<9;++x)p[y][x]=x<7?(x+y<6?0xffff:0):0x1234;
    memcpy(old,p,sizeof p);
    quality_aa(&p[0][0],7,7,9);
    assert(p[3][3]!=old[3][3]);
    assert(p[1][1]==old[1][1]);
    for(int y=0;y<7;++y)for(int x=0;x<9;++x)
        if(x==0||x>=6||y==0||y==6)assert(p[y][x]==old[y][x]);
    for(int y=0;y<7;++y)for(int x=0;x<9;++x)p[y][x]=x<3?0xffff:0;
    memcpy(old,p,sizeof p);quality_aa(&p[0][0],7,7,9);assert(!memcmp(old,p,sizeof p));
    p[3][5]=0xffff;memcpy(old,p,sizeof p);quality_aa(&p[0][0],7,7,9);assert(!memcmp(old,p,sizeof p));
    return 0;
}
