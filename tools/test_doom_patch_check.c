#include <assert.h>
#include <string.h>
#include "doom_patch_check.h"
int main(void) {
    uint8_t p[]={1,0,2,0,0,0,0,0,12,0,0,0,0,2,0,42,43,0,255};
    doom_patch_error_t e;
    assert(doom_patch_check(p,sizeof p,1,&e));
    assert(!doom_patch_check(p,7,1,&e));
    assert(!doom_patch_check(p,sizeof p-1,1,&e));
    p[8]=255; assert(!doom_patch_check(p,sizeof p,1,&e)); p[8]=12;
    p[13]=255; assert(!doom_patch_check(p,sizeof p,1,&e)); p[13]=2;
    p[12]=1; assert(!doom_patch_check(p,sizeof p,1,&e));
    assert(doom_patch_check(p,sizeof p,0,&e));
    p[0]=255; p[1]=255; assert(!doom_patch_check(p,sizeof p,1,&e));
    return 0;
}
