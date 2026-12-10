#include "e3d.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
enum {W=64,S=72};
static void background(uint16_t *row,int y,int w,void *ctx)
{
    unsigned seed=(unsigned)y*0x9e3779b9u+(unsigned)(uintptr_t)ctx;
    for(int x=0;x<w;++x) {
        seed=seed*1664525u+1013904223u;
        row[x]=(x+y<42)?0xffff:(x>W/2?(uint16_t)(seed>>16):0);
    }
}
static void check(int h,int use_mesh)
{
    e3d_t *e=e3d_create(W,h,1);assert(e);
    e3d_params *p=e3d_params_get(e);
    p->dither=true;p->shadows=false;p->fog_density=.03f;p->fog_keep_bg=true;
    e3d_mesh *m=e3d_mesh_sphere(1.f,16,8,157,113,67);assert(m);
    e3d_object o;e3d_object_init(&o,m);e3d_move(&o.m,5,0,0);
    uint16_t *a=malloc(S*h*2),*b=malloc(S*h*2);assert(a&&b);
    for(unsigned i=0;i<(unsigned)(S*h);++i)a[i]=b[i]=0x1234;
    e3d_set_background_rows(e,background,NULL);
    p->aa=1;e3d_begin(e,a,S);if(use_mesh)e3d_draw(e,&o);e3d_end(e);
    p->aa=2;e3d_begin(e,b,S);if(use_mesh)e3d_draw(e,&o);e3d_end(e);
    assert(e3d_aa_mode(e)==(h>=4?2:1));
    assert(memcmp(a,b,S*h*2)==0);
    for(int y=0;y<h;++y)for(int x=W;x<S;++x)assert(b[y*S+x]==0x1234);
    e3d_mesh_free(m);e3d_destroy(e);free(a);free(b);
}
int main(void)
{
    const int sizes[]={1,3,4,5,8,9,15,16,17,31,32,33,48,49};
    for(unsigned i=0;i<sizeof sizes/sizeof *sizes;++i) {
        check(sizes[i],0);
        if(sizes[i]>=16)check(sizes[i],1);
    }
    return 0;
}
