#include "e3d.h"
#include "e3d_depth8.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
int main(void)
{
    assert(p4g_depth8_check(p4g_depth8_c));
    enum{W=127,H=79,S=136};
    e3d_t *e=e3d_create(W,H,1);assert(e);
    e3d_params *p=e3d_params_get(e);
    e3d_mesh *m=e3d_mesh_sphere(1.f,24,16,157,113,67);assert(m);
    e3d_object o[2];e3d_object_init(&o[0],m);e3d_move(&o[0].m,5,0,0);
    e3d_object_init(&o[1],m);e3d_move(&o[1].m,5.5f,.2f,.3f);
    e3d_mesh *floor=e3d_mesh_floor(3.f,-12.f,25.f,12.f,-1.f,1,0x998877,0x776655);assert(floor);
    e3d_object ground;e3d_object_init(&ground,floor);ground.flags=E3D_FLOOR|E3D_DOUBLE_SIDED;
    uint16_t a[S*H],b[S*H];
    p->shadows=false;
    for(int d=0;d<2;d++){
        p->dither=d;
        for(int i=0;i<S*H;i++)a[i]=b[i]=0x1234;
        p->simd_raster=false;e3d_begin(e,a,S);
        e3d_draw(e,&ground);e3d_draw(e,&o[0]);e3d_draw(e,&o[1]);e3d_end(e);
        p->simd_raster=true;e3d_begin(e,b,S);
        e3d_draw(e,&ground);e3d_draw(e,&o[0]);e3d_draw(e,&o[1]);e3d_end(e);
        assert(e3d_get_stats(e)->simd_pixels>0);
        assert(memcmp(a,b,sizeof a)==0);
        for(int y=0;y<H;y++)for(int x=W;x<S;x++)assert(b[y*S+x]==0x1234);
    }
    e3d_mesh_free(floor);e3d_mesh_free(m);e3d_destroy(e);
    return 0;
}
