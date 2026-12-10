/* R9 original futuristic tunnel racing demo. No WipEout assets or code.
 * e3d geometry over analytic perspective-mapped tunnel surfaces.
 * Same deterministic scene in CLASSIC and HD; no controller required.
 */
#include "e3d.h"
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#ifndef R9_HOST
#include "oge_papp.h"
#include "ortho_fps_hud.h"
#endif
#ifndef R10_W
#define R10_W 400
#endif
#define W R10_W
#define H (W*3/5)
#define F (W*11/20)
#define Q 256
#define FRAMES 1800

typedef struct {
    int pos, camera_z, frame;
    int wall_depth[W], wall_side[W];
    bool hd;
    uint16_t *atlas;
} tunnel_t;

static int clampi(int v,int lo,int hi){return v<lo?lo:v>hi?hi:v;}
static uint16_t rgb(int r,int g,int b){
    return (uint16_t)(((clampi(r,0,255)&248)<<8)|((clampi(g,0,255)&252)<<3)|(clampi(b,0,255)>>3));
}
static uint16_t shade(uint16_t c,int a){
    return (uint16_t)(((((c>>11)&31)*a/256)<<11)|((((c>>5)&63)*a/256)<<5)|((c&31)*a/256));
}
static int pattern(int x,int y){return (int)(((uint32_t)x*1664525u^(uint32_t)y*2246822519u)>>27);}
/* 3 materials, 8 fog/light levels, 4 mip levels. 130560 RGB565 texels.
 * Build once; no random per-pixel shading or full-screen postprocess.
 * UV repeats every 4 world units, mip chosen from projected footprint.
 */
enum { LEVELS=8, MIP_TEXELS=5440, ATLAS_SIZE=3*LEVELS*MIP_TEXELS };
static const int mip_offset[4]={0,4096,5120,5376};
static uint16_t material(int mat,int x,int y){
    int n=pattern(x,y)-15;
    int r=mat==0?50:mat==1?38:63,g=r+8,b=r+18;
    bool seam=(x%32<2 || y%16<2);
    if(seam){r-=20;g-=20;b-=20;}
    else{r+=n/3;g+=n/3;b+=n/3;}
    if(mat==0 && y>=29 && y<=34 && x<38){r=180;g=190;b=197;}
    if(mat==1 && x<3){r=110;g=30;b=25;}
    if(mat==2 && (y<3 || y>60)){r=16;g=150;b=205;}
    if(mat==2 && x<12 && y>15 && y<48){
        bool stripe=((x+y)/4)&1;r=stripe?190:26;g=stripe?145:26;b=stripe?24:30;
    }
    return rgb(r,g,b);
}
static uint16_t avg4(uint16_t a,uint16_t b,uint16_t c,uint16_t d){
    unsigned r=(a>>11)+(b>>11)+(c>>11)+(d>>11);
    unsigned g=((a>>5)&63)+((b>>5)&63)+((c>>5)&63)+((d>>5)&63);
    unsigned bl=(a&31)+(b&31)+(c&31)+(d&31);
    return (uint16_t)(((r+2)/4<<11)|((g+2)/4<<5)|((bl+2)/4));
}
static void init_atlas(uint16_t *atlas){
    for(int m=0;m<3;++m)for(int l=0;l<LEVELS;++l){
        uint16_t *p=atlas+(m*LEVELS+l)*MIP_TEXELS;
        for(int y=0;y<64;++y)for(int x=0;x<64;++x)
            p[y*64+x]=shade(material(m,x,y),64+l*27);
        for(int level=1;level<4;++level){
            int n=64>>level,prev=n*2;
            uint16_t *src=p+mip_offset[level-1],*dst=p+mip_offset[level];
            for(int y=0;y<n;++y)for(int x=0;x<n;++x){
                int j=2*y*prev+2*x;
                dst[y*n+x]=avg4(src[j],src[j+1],src[j+prev],src[j+prev+1]);
            }
        }
    }
}
/* Perspective UV on analytic tunnel planes, not arbitrary 3D mesh UV.
 * For near frontal surfaces use full mip, for distant grazing surfaces
 * select conservative lower frequencies. No framebuffer-wide filter.
 */
static void texture_row(uint16_t *row,int y,int w,const tunnel_t *t){
    int dy=y-H/2;
    int pd=dy==0?1000000:((dy>0?2*Q:3*Q)*F)/abs(dy);
    int floor_step=pd<100*Q?pd:0;
    int vx=t->camera_z*F-(W/2)*floor_step;
    for(int x=0;x<w;++x,vx+=floor_step){
        bool plane=pd<t->wall_depth[x];
        int depth=plane?pd:t->wall_depth[x];
        if(depth>100*Q){row[x]=rgb(9,15,28);continue;}
        int u=t->pos+depth;
        int v=plane?vx/F:dy*depth/F;
        int mat=plane?(dy>0?0:1):2;
        int l=clampi(7-depth/(16*Q),0,7);
        /* For depth d, perspective changes rapidly near the vanishing
         * point. Mips suppress distant repeating texture shimmer. */
        int mip=depth>32*Q?3:depth>16*Q?2:depth>8*Q?1:0;
        int n=64>>mip,shift=4+mip;
        unsigned ux=((unsigned)u>>shift)&(n-1);
        unsigned vy=((unsigned)(mat==0?v+512:v)>>shift)&(n-1);
        row[x]=t->atlas[(mat*LEVELS+l)*MIP_TEXELS+mip_offset[mip]+vy*n+ux];
    }
}
static void prepare(tunnel_t *t,int frame,bool hd){
    t->frame=frame; t->hd=hd; t->pos=frame*100;
    t->camera_z=(int)(sinf(frame*.018f)*Q*1.25f);
    for(int x=0;x<W;++x){
        int dx=x-W/2;
        t->wall_side[x]=dx>=0?1:-1;
        t->wall_depth[x]=dx==0?1000000:((5*Q-t->wall_side[x]*t->camera_z)*F)/abs(dx);
    }
}
static void tunnel_row(uint16_t *row,int y,int w,void *arg){
    const tunnel_t *t=arg;
    if(t->hd && t->atlas){texture_row(row,y,w,t);return;}
    int dy=y-H/2;
    int pd=dy==0?1000000:((dy>0?2*Q:3*Q)*F)/abs(dy);
    for(int x=0;x<w;++x){
        bool plane=pd<t->wall_depth[x];
        int depth=plane?pd:t->wall_depth[x];
        if(depth>100*Q){row[x]=rgb(9,15,28);continue;}
        int u=t->pos+depth;
        int v=plane?t->camera_z+(x-W/2)*depth/F:dy*depth/F;
        bool floor=plane&&dy>0;
        bool ceil=plane&&!floor;
        int lane=abs(v);
        int panel=(u>>10)&1;
        int cross=(u&1023);
        int base= floor?40:ceil?31:48;
        int r=base,g=base+7,b=base+17;
        if(floor){
            if(lane>4*Q+Q/2){r=10;g=118;b=148;}
            else if(lane<23 && (u&1023)<540){r=177;g=185;b=190;}
            else if(cross<55){r=18;g=24;b=36;}
        } else if(ceil) {
            if(cross<30){r=112;g=29;b=27;}
            if(abs(v)>3*Q&&abs(v)<3*Q+60){r=21;g=148;b=189;}
        } else {
            if(abs(v-110)<32 || abs(v+390)<24){r=20;g=155;b=211;}
            else if(cross<200){
                bool stripe=(((u+v*2)>>6)&1)!=0;
                r=stripe?190:29;g=stripe?148:28;b=stripe?25:32;
            }
        }
        if(t->hd){
            int noise=pattern(u>>5,v>>5)-15;
            int seam=((u&255)<9||(v&255)<9)?-10:0;
            int detail=noise/2+seam+panel*4;
            if(r<100&&g<100){r+=detail;g+=detail;b+=detail;}
            /* Local emissive halo on floor and ceiling beside strips. */
            if(floor&&lane>4*Q&&lane<=4*Q+Q/2){
                int glow=(lane-4*Q)/4;g+=glow;b+=glow;
            }
        }
        int attenuation=clampi(256-depth/100,32,256);
        row[x]=shade(rgb(r,g,b),attenuation);
    }
}

static e3d_mesh *ship(void){
    static const float pos[][3]={
        {2.6f,0,0},{-1.6f,0,-1.7f},{-1.6f,0,1.7f},
        {-1.9f,-.35f,-.8f},{-1.9f,-.35f,.8f},{-.6f,.68f,0},{.4f,-.42f,0}
    };
    static const unsigned char faces[][3]={
        {0,1,5},{0,5,2},{1,3,5},{2,5,4},{3,4,5},{0,6,1},{0,2,6},{1,6,3},{2,4,6},{3,6,4}
    };
    e3d_mesh *m=e3d_mesh_create(7,10);if(!m)return NULL;
    memcpy(m->pos,pos,sizeof(pos));
    for(int i=0;i<10;++i){
        e3d_tri *tr=&m->tris[i];
        for(int k=0;k<3;++k)tr->v[k]=faces[i][k];
        tr->r=i==4?25: i&1?38:200;tr->g=i==4?210:i&1?130:189;tr->b=i==4?255: i&1?204:64;
    }
    e3d_mesh_finish(m,35.f);return m;
}
static void configure(e3d_t *e,tunnel_t *t){
    e3d_set_focal(e,F);
    e3d_params *p=e3d_params_get(e);
    p->ambient=.55f;p->diffuse=.75f;p->specular=.8f;p->shininess=24;
    p->shadows=false;p->fog_density=.025f;p->fog_keep_bg=true;p->fog_rgb565=rgb(9,15,28);
    e3d_set_background_rows(e,tunnel_row,t);
}
static void scene(e3d_t *e,e3d_mesh *mesh,tunnel_t *t,uint16_t *px,int stride,int frame,bool hd,uint16_t *scratch){
    prepare(t,frame,hd);
    e3d_camera *cam=e3d_cam(e);
    cam->pos[0]=0;cam->pos[1]=0;cam->pos[2]=(float)t->camera_z/Q;
    cam->heading=cam->pitch=cam->tilt=0;
    e3d_light *light=e3d_light_get(e);
    light->pos[0]=6;light->pos[1]=3;light->pos[2]=-3;
    light->r=195;light->g=225;light->b=255;
    e3d_begin(e,px,stride);
    for(int i=0;i<4;++i){
        e3d_object o;e3d_object_init(&o,mesh);
        o.flags=E3D_NO_SHADOW;
        float z=sinf(frame*.023f+i*1.7f)*(i?2.7f:1.5f);
        e3d_rotate(&o.m,15*sinf(frame*.023f+i*1.7f),0,0);
        e3d_move(&o.m,7+i*10+2*sinf(frame*.015f+i),-1.f,z);
        e3d_draw(e,&o);
    }
    e3d_end(e);
    (void)scratch; /* R9 post-filter intentionally removed */
    char speed[32];snprintf(speed,sizeof(speed),"%d KPH",360+(int)(25*sinf(frame*.018f)));
    e3d_text(px,stride,W,H,8,8,"NEON CIRCUIT",0xFFFF,2);
    e3d_text(px,stride,W,H,8,26,hd?"TEXTURE  AUTO":"CLASSIC  AUTO",0x07FF,1);
    e3d_text(px,stride,W,H,W-100,H-22,speed,0xFFE0,2);
}
#ifdef R9_HOST
int main(void){
    tunnel_t t={0};e3d_t *e=e3d_create(W,H,1);e3d_mesh *m=ship();
    uint16_t *p=calloc((W+8)*H,sizeof(*p)),*s=malloc(W*6),*base=malloc(W*H*2);
    t.atlas=malloc(ATLAS_SIZE*2);
    if(!e||!m||!p||!s||!base||!t.atlas)return 2;
    init_atlas(t.atlas);
    configure(e,&t);unsigned dif=0;
    for(int frame=0;frame<120;frame+=10){
        for(int i=0;i<(W+8)*H;++i)p[i]=0x1234;
        scene(e,m,&t,p,W+8,frame,false,s);
        if(e3d_get_stats(e)->tris_drawn<=0)return 3;
        for(int y=0;y<H;++y)memcpy(base+y*W,p+y*(W+8),W*2);
        scene(e,m,&t,p,W+8,frame,true,s);
        for(int y=0;y<H;++y){
            for(int x=0;x<W;++x)dif+=p[y*(W+8)+x]!=base[y*W+x];
            for(int x=W;x<W+8;++x)if(p[y*(W+8)+x]!=0x1234)return 4;
        }
    }
    printf("R10: 12 paired frames, %u changed pixels, stride guards OK\n",dif);
    free(t.atlas);free(base);free(s);free(p);e3d_mesh_free(m);e3d_destroy(e);
    return dif>1000?0:5;
}
#else
#ifndef R9_HD
#define R9_HD 0
#endif
#if R10_W == 480
#define APP_ID "youkorr.neon_r10_480"
#define APP_NAME "Neon R10 480 TEXTURE"
#define CSV "/sd/neon_r10_480.csv"
#elif R9_HD
#define APP_ID "youkorr.neon_r10_texture"
#define APP_NAME "Neon R10 TEXTURE"
#define CSV "/sd/neon_r10_texture.csv"
#else
#define APP_ID "youkorr.neon_r10_classic"
#define APP_NAME "Neon R10 CLASSIC"
#define CSV "/sd/neon_r10_classic.csv"
#endif
PAPP_MANIFEST(.id=APP_ID,.name=APP_NAME,.version=PAPP_APP_VERSION,.main_stack=16384);
typedef struct{uint32_t n;uint64_t time,geometry,raster,present;uint32_t dma,tri;} sample_t;
int main(int argc,char **argv){
    (void)argc;(void)argv;
    oge_papp display={0};tunnel_t t={0};
    e3d_t *e=NULL;e3d_mesh *m=NULL;uint16_t *scratch=NULL;
    sample_t *samples=NULL;int rc=1,used=0;
    if(!oge_papp_open(&display,W,H,PAPP_SCALE_FIT_ASPECT))goto done;
    e=e3d_create(W,H,2);m=ship();
    if(R9_HD){t.atlas=papp_alloc(ATLAS_SIZE*2,PAPP_MEM_LARGE,64);if(!t.atlas)goto done;init_atlas(t.atlas);}
    samples=papp_alloc(60*sizeof(*samples),PAPP_MEM_LARGE,64);
    if(!e||!m||!samples)goto done;
    memset(samples,0,60*sizeof(*samples));configure(e,&t);rc=0;
    sample_t a={0};unsigned fps=0;
    for(int frame=0;frame<FRAMES&&!papp_exit_requested();++frame){
        int64_t start=papp_time_us();
        if(!oge_begin(&display.target)){rc=2;break;}
        scene(e,m,&t,display.target.pixels,display.target.stride,frame,R9_HD,scratch);
        ortho_draw_fps(display.target.pixels,display.target.stride,W,H,fps,fps>0);
        int64_t p0=papp_time_us();
        int pr=oge_end(&display.target);
        int64_t p1=papp_time_us();
        if(pr){rc=3;break;}
        const e3d_stats *st=e3d_get_stats(e);
        ++a.n;a.time+=p1-start;a.present+=p1-p0;a.geometry+=st->t_geom_us;a.raster+=st->t_raster_us;a.tri+=st->tris_drawn;
        if(a.n==60){a.dma=papp_mem_free_size(PAPP_MEM_FAST|PAPP_MEM_DMA);
            samples[used++]=a;fps=(unsigned)(a.n*1000000ull/a.time);a=(sample_t){0};}
    }
    if(a.n){a.dma=papp_mem_free_size(PAPP_MEM_FAST|PAPP_MEM_DMA);samples[used++]=a;}
    FILE *f=fopen(CSV,"w");
    if(f){
        fprintf(f,"frames,mean_frame_us,mean_geom_us,mean_raster_us,mean_present_us,mean_tris,dma_free\n");
        for(int i=0;i<used;++i){sample_t *s=&samples[i];double n=s->n;
            fprintf(f,"%lu,%.2f,%.2f,%.2f,%.2f,%.2f,%lu\n",(unsigned long)s->n,s->time/n,s->geometry/n,s->raster/n,s->present/n,s->tri/n,(unsigned long)s->dma);}
        fclose(f);
    }else{papp_log("R10: CSV open failed\n");rc=4;}
done:
    if(samples)papp_free(samples);if(t.atlas)papp_free(t.atlas);
    if(m)e3d_mesh_free(m);if(e)e3d_destroy(e);
    oge_papp_close(&display);
    return rc;
}
#endif
