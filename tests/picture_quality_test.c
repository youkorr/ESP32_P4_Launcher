#include "e3d.h"
#include <assert.h>
#include <string.h>
enum {W=64,H=48,S=72};
static void background(uint16_t *row,int y,int w,void *ctx)
{
    (void)ctx;
    for(int x=0;x<w;++x)row[x]=x+y<42?0xffff:0;
}
int main(void)
{
    e3d_t *e=e3d_create(W,H,1);assert(e);
    e3d_params *p=e3d_params_get(e);
    assert(!p->dither&&!p->aa);
    uint16_t a[S*H],b[S*H];
    for(int i=0;i<S*H;++i)a[i]=b[i]=0x1234;
    e3d_set_background_rows(e,background,NULL);
    e3d_begin(e,a,S);e3d_end(e);
    p->aa=1;e3d_begin(e,b,S);e3d_end(e);
    assert(memcmp(a,b,sizeof a)!=0);
    for(int y=0;y<H;++y)for(int x=0;x<S;++x)
        if(y==0||y==H-1||x==0||x>=W-1)assert(a[y*S+x]==b[y*S+x]);
    assert(e3d_get_stats(e)->t_aa_us<=e3d_get_stats(e)->t_raster_us);
    p->aa=0;e3d_set_background_rows(e,NULL,NULL);
    e3d_mesh *m=e3d_mesh_sphere(1.f,16,8,157,113,67);assert(m);
    e3d_object o;e3d_object_init(&o,m);e3d_move(&o.m,5,0,0);
    p->shadows=false;
    e3d_begin(e,a,S);e3d_draw(e,&o);e3d_end(e);
    p->dither=true;e3d_begin(e,b,S);e3d_draw(e,&o);e3d_end(e);
    assert(memcmp(a,b,sizeof a)!=0);
    e3d_mesh_free(m);e3d_destroy(e);
    return 0;
}
