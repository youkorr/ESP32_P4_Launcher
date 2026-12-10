/* Deterministic host comparison of actual e3d RGB565 frames. */
#include "e3d.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
enum { W=320,H=240 };
static void sky(uint16_t *row,int y,int w,void *ctx) {
    (void)ctx;
    for(int x=0;x<w;++x)row[x]=(uint16_t)((x*17+y*29)^0x1234);
}
int main(void) {
    e3d_mesh *sphere=e3d_mesh_sphere(1.f,16,12,240,100,30);
    e3d_mesh *floor=e3d_mesh_floor(0,-12,30,12,-2,8,0x446633,0x335544);
    assert(sphere&&floor);
    for(int layout=0;layout<3;++layout) {
        const int stride=layout==0?W:layout==1?400:407, offset=layout?40:0;
        uint16_t *fb=malloc((size_t)stride*H*2);
        assert(fb);
        e3d_t *e=e3d_create(W,H,1);assert(e);
        e3d_params *p=e3d_params_get(e);
        p->shadows=true;p->shadow_y=-2.f;p->shadow_dark=.55f;
        e3d_set_focal(e,180.f);
        e3d_set_background_rows(e,sky,NULL);
        e3d_light *light=e3d_light_get(e);
        light->pos[0]=6.f;light->pos[1]=5.f;light->pos[2]=1.f;
        light->r=light->g=light->b=255;
        for(int frame=0;frame<24;++frame) {
            for(int i=0;i<stride*H;++i)fb[i]=0xdead;
            p->fog_density=frame%4==0?0.f:frame%4==1?.02f:frame%4==2?.4f:3.f;
            p->fog_keep_bg=(frame&1)!=0;
            p->fog_rgb565=(uint16_t)(0x1234+frame*2701);
            e3d_camera *cam=e3d_cam(e);
            cam->pos[1]=.5f;cam->heading=(float)(frame%5-2)*3.f;cam->pitch=-3.f;
            e3d_object ground,obj;
            e3d_object_init(&ground,floor);ground.flags=E3D_FLOOR|E3D_DOUBLE_SIDED;
            e3d_object_init(&obj,sphere);e3d_move(&obj.m,5.f+frame*.12f,0.f,.2f);
            if(frame%3==0)obj.flags|=E3D_FLAT;
            if(frame%3==1)obj.flags|=E3D_WIRE;
            e3d_begin(e,fb+offset,stride);
            e3d_draw(e,&ground);e3d_draw(e,&obj);e3d_draw_light(e);
            e3d_end(e);
            assert(e3d_get_stats(e)->tris_drawn>0);
            for(int y=0;y<H;++y) {
                for(int x=0;x<offset;++x)assert(fb[y*stride+x]==0xdead);
                for(int x=offset+W;x<stride;++x)assert(fb[y*stride+x]==0xdead);
            }
            assert(fwrite(fb,sizeof(uint16_t),(size_t)stride*H,stdout)==(size_t)stride*H);
        }
        e3d_destroy(e);free(fb);
    }
    e3d_mesh_free(sphere);e3d_mesh_free(floor);
    return 0;
}
