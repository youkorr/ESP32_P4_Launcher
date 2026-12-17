#include <assert.h>
#include <stdio.h>
#include "lx_shield.h"
int main(void) {
    lx_pad_state_t s = {0};
    uint8_t p[23]={1,0,8};
    for (int i=10;i<=16;i+=2) p[i]=0x80;
    assert(lx_shield_id(0x955,0x7214));
    assert(!lx_shield_id(0x955,0x7210) && !lx_shield_id(0x1234,0x7214));
    for (size_t n=0;n<sizeof p;++n) assert(!lx_shield_decode(p,n,&s));
    for(int id=0;id<256;id++){
        p[0]=id;
        assert(lx_shield_decode(p,23,&s)==(id==1));
    }
    assert(!(s.b||s.lx||s.ly||s.rx||s.ry||s.lt||s.rt));
    p[0]=1;
    for(int i=0;i<256;++i) {
        p[3]=i;
        for(int j=0;j<=8;j++) {
            p[2]=j;
            assert(lx_shield_decode(p,23,&s));
            assert(s.b==((i&63u)|((i&192u)<<4)|lx_pad_hat(j)));
        }
    }
    p[3]=0; p[4]=1; p[17]=3;
    p[10]=0; p[11]=p[12]=255; p[14]=0x7f; p[15]=1;
    for(unsigned i=0;i<=65535;i++) {
        p[19]=i; p[20]=i>>8; p[21]=~i; p[22]=~(i>>8);
        assert(lx_shield_decode(p,23,&s));
        assert(s.lx==-32768 && s.ly==32767 && s.rx==-256 && s.ry==1);
        assert(s.lt==i && s.rt==65535-i);
        assert(s.b==(PAPP_BTN_START|PAPP_BTN_SELECT|PAPP_BTN_MISC|(i>=32768?PAPP_BTN_L2:PAPP_BTN_R2)));
    }
    puts("P2920 synthetic HID tests passed");
}
