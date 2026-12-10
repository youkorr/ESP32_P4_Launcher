#include "e3d.h"
#include <assert.h>
#include <string.h>
int main(void){
    enum{W=127,H=79,S=135};
    uint16_t a[S*H],b[S*H];
    e3d_t *e=e3d_create(W,H,1);assert(e);
    e3d_params *p=e3d_params_get(e);
    e3d_mesh *m=e3d_mesh_sphere(1.f,24,16,157,113,67);assert(m);
    e3d_mesh *floor=e3d_mesh_floor(3.f,-12.f,25.f,12.f,-1.f,1,0x998877,0x776655);assert(floor);
    e3d_object o,ground;e3d_object_init(&o,m);e3d_object_init(&ground,floor);
    ground.flags=E3D_FLOOR|E3D_DOUBLE_SIDED;
    e3d_move(&o.m,5,0,0);
    p->shadows=false;p->dither=true;
    unsigned hits=0,prepared=0;
    for(int k=0;k<4;k++){
        p->fog_density=k==0?0.f:k==1?.02f:k==2?.5f:20.f;
        p->fog_rgb565=0x9abc;p->fog_keep_bg=k&1;
        for(int i=0;i<S*H;i++)a[i]=b[i]=0x1234;
        p->cache_setup=false;p->fast_fog=false;p->precompute_setup=false;p->constant_spans=false;
        e3d_begin(e,a,S);e3d_draw(e,&ground);e3d_draw(e,&o);e3d_end(e);
        p->cache_setup=true;p->fast_fog=true;
        e3d_begin(e,b,S);e3d_draw(e,&ground);e3d_draw(e,&o);e3d_end(e);
        hits+=e3d_get_stats(e)->setup_hits;
        assert(e3d_get_stats(e)->setup_workers==1);
        assert(!memcmp(a,b,sizeof a));
        for(int y=0;y<H;y++)for(int x=W;x<S;x++)assert(b[y*S+x]==0x1234);
        for(int i=0;i<S*H;i++)b[i]=0x1234;
        p->cache_setup=false;p->precompute_setup=true;p->constant_spans=true;
        e3d_begin(e,b,S);e3d_draw(e,&ground);e3d_draw(e,&o);e3d_end(e);
        prepared+=e3d_get_stats(e)->prepared_uses;
        assert(!memcmp(a,b,sizeof a));
        e3d_move(&o.m,5,.1f*k,.2f*k);
    }
    assert(hits>0);
    assert(prepared>0);
    for(int scale=1;scale<=8;scale++){
        for(int i=0;i<S*H;i++)a[i]=b[i]=(uint16_t)i;
        e3d_text(a,S,W,H,-7,-3,"Aa 0123!?",-1,scale);
        e3d_text_fast(b,S,W,H,-7,-3,"Aa 0123!?",-1,scale);
        e3d_text(a,S,W,H,W-13,H-8,"Edge",0x4567,scale);
        e3d_text_fast(b,S,W,H,W-13,H-8,"Edge",0x4567,scale);
        assert(!memcmp(a,b,sizeof a));
    }
    e3d_mesh_free(m);e3d_mesh_free(floor);e3d_destroy(e);
    return 0;
}
