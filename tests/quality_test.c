#include "p4g_quality.h"
#include "p4g_aa.h"
#include <assert.h>
#include <math.h>
int main(void)
{
    const float x[3]={2,1,0},r[3]={1,2,1},y[3]={0,1,0};
    float sec[3*64][2];uint32_t c[3*64];
    for(unsigned n=8;n<=64;n+=8){
        assert(p4g_round_profile(x,r,y,3,n,.6f,0xabcdef,0x123456,0x555555,sec,c,3*64));
        for(unsigned j=0;j<n;++j){
            float z=sec[n+j][0]/2.f,h=(sec[n+j][1]-1.f)/1.2f;
            assert(fabsf(z*z+h*h-1.f)<.00001f);
            assert(c[j]==0x555555);
            assert(c[n+j]==(j<n/2?0xabcdef:0x123456));
        }
    }
    assert(!p4g_round_profile(x,r,y,3,48,1,1,2,3,sec,c,100));
    assert(p4g_round_lod(30,48)==48&&p4g_round_lod(15,48)==24);
    assert(p4g_round_lod(100,64)==64&&p4g_round_lod(100,48)==48);
    assert(p4g_resolution_scale(1,10000,33333,1000000,500000)==2);
    assert(p4g_resolution_scale(2,45000,33333,1000000,500000)==1);
    float ox[5],orr[5],oy[5];
    assert(p4g_smooth_profile(x,r,y,3,ox,orr,oy,5));
    assert(!p4g_smooth_profile(x,r,y,3,ox,orr,oy,4));
    for(unsigned i=0;i<3;++i){assert(ox[2*i]==x[i]&&orr[2*i]==r[i]&&oy[2*i]==y[i]);}
    for(unsigned i=1;i<5;++i)assert(ox[i]<ox[i-1]&&orr[i]>=0);
    uint16_t p[7][9],old[7][9];
    for(int i=0;i<7;++i)for(int j=0;j<9;++j)p[i][j]=j<7?(i+j<6?0xffff:0):0x1234;
    memcpy(old,p,sizeof p);p4g_aa(&p[0][0],7,7,9);
    assert(p[3][3]!=old[3][3]&&p[1][1]==old[1][1]);
    for(int i=0;i<7;++i)for(int j=0;j<9;++j)
        if(j==0||j>=6||i==0||i==6)assert(p[i][j]==old[i][j]);
    return 0;
}
