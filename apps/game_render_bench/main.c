/* R4 sprite crossover microbenchmark: identical opaque/keyed RGB565 output,
 * no scaling, no depth test. PPA errors/mismatches invalidate that result.
 * Time only sprite calls; accepted frame rate includes background + submit.
 * No modification of game physics or renderer. */
#include "papp/papp.h"
#include "oge_papp.h"
#include "ortho_fps_hud.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>

PAPP_MANIFEST(.id = "youkorr.game_render_bench", .name = "Game Render Bench", .version = "0.1.0", .main_stack = 16384);

enum { W=400, H=240, MAX_S=96, FRAMES=120, SPRITES=4 };
#define KEY 0xf81f
#define BG 0x2104

static const int sx[SPRITES] = {16,120,224,288};
static const int sy[SPRITES] = {16,120,16,120};
static const int sizes[] = {8,16,32,64,96};
static void make_sprite(uint16_t *src, int n) {
    for (int y=0;y<n;++y) for (int x=0;x<n;++x)
        src[y*n+x] = ((x+y)&3)==0 ? KEY : ((x^y)&1 ? 0x07e0 : 0xffff);
}
static void cpu_sprite(uint16_t *dst, int stride, const uint16_t *src, int n, int ox, int oy) {
    for (int y=0;y<n;++y) for (int x=0;x<n;++x) {
        uint16_t v=src[y*n+x];
        if (v!=KEY) dst[(oy+y)*stride+ox+x]=v;
    }
}
static void background(uint16_t *dst, int stride) {
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) dst[y*stride+x]=BG;
}
static unsigned validate(const uint16_t *dst,int stride,const uint16_t *src,int n) {
    unsigned mismatches=0;
    for(int y=0;y<H;++y) for(int x=0;x<W;++x) {
        uint16_t expected=BG;
        for(int k=0;k<SPRITES;++k) {
            int dx=x-sx[k],dy=y-sy[k];
            if(dx>=0 && dy>=0 && dx<n && dy<n) {
                uint16_t v=src[dy*n+dx];
                if(v!=KEY) expected=v;
            }
        }
        if(dst[y*stride+x]!=expected) ++mismatches;
    }
    return mismatches;
}
static int draw(oge_papp *p,const uint16_t *src,int n,bool hw) {
    for(int k=0;k<SPRITES;++k) {
        if(hw) {
            papp_blit_t b={.pixels=src,.w=n,.h=n,.format=PAPP_BLIT_RGB565,
                .flags=PAPP_BLIT_COLORKEY,.x=sx[k],.y=sy[k],.key=KEY,
                .scale_x=256,.scale_y=256};
            int r=oge_papp_sprite(p,&b);
            if(r!=PAPP_E_OK) return r;
        } else cpu_sprite(p->target.pixels,p->target.stride,src,n,sx[k],sy[k]);
    }
    return PAPP_E_OK;
}
static bool phase(oge_papp *p,uint16_t *src,int n,bool hw,FILE *csv) {
    make_sprite(src,n);
    if(!oge_begin(&p->target)) return false;
    background(p->target.pixels,p->target.stride);
    int rc=draw(p,src,n,hw);
    unsigned bad=rc==0 ? validate(p->target.pixels,p->target.stride,src,n) : 0;
    oge_cancel(&p->target); /* no ownership transferred; overwrite on next begin */
    if(rc || bad) {
        papp_log("oge_bench: %s %dx%d INVALID rc=%d mismatches=%u\n",hw?"PPA":"CPU",n,n,rc,bad);
        if(csv) fprintf(csv,"%s,%d,0,0,0,%d,%u,0,0\n",hw?"PPA":"CPU",n,rc,bad);
        return true;
    }
    int64_t total_sprite=0,max_sprite=0,begin=papp_time_us();
    unsigned frames=0, fps=0;
    int64_t interval=begin; unsigned interval_frames=0;
    for(int i=0;i<FRAMES && !papp_exit_requested();++i) {
        if(!oge_begin(&p->target)) {rc=-1;break;}
        background(p->target.pixels,p->target.stride);
        int64_t t0=papp_time_us();
        rc=draw(p,src,n,hw);
        int64_t dt=papp_time_us()-t0;
        if(rc){oge_cancel(&p->target);break;}
        ortho_draw_fps(p->target.pixels,p->target.stride,W,H,fps,fps>0);
        rc=oge_end(&p->target);
        if(rc)break;
        total_sprite+=dt;
        if(dt>max_sprite)max_sprite=dt;
        ++frames;++interval_frames;
        int64_t now=papp_time_us();
        if(now-interval>=1000000) {
            fps=(unsigned)((uint64_t)interval_frames*1000000u/(uint64_t)(now-interval));
            interval=now;interval_frames=0;
        }
    }
    int64_t elapsed=papp_time_us()-begin;
    double avg=frames?(double)total_sprite/(frames*SPRITES):0;
    double rate=elapsed>0?(double)frames*1000000.0/elapsed:0;
    size_t sram=papp_mem_free_size(PAPP_MEM_FAST), psram=papp_mem_free_size(PAPP_MEM_LARGE);
    papp_log("oge_bench: %s %dx%d frames=%u sprite_us=%.2f batch_max_us=%ld accepted_fps=%.2f rc=%d mismatches=%u SRAM=%u PSRAM=%u\n",
        hw?"PPA":"CPU",n,n,frames,avg,(long)max_sprite,rate,rc,bad,(unsigned)sram,(unsigned)psram);
    if(csv) {
        fprintf(csv,"%s,%d,%u,%.3f,%.3f,%d,%u,%u,%u\n",hw?"PPA":"CPU",n,frames,avg,rate,rc,bad,(unsigned)sram,(unsigned)psram);
        fflush(csv);
    }
    return !papp_exit_requested();
}
int main(int argc,char **argv) {
    (void)argc;(void)argv;
    oge_papp p={0};
    uint16_t *src=papp_alloc(MAX_S*MAX_S*sizeof(uint16_t),PAPP_MEM_LARGE|PAPP_MEM_DMA,64);
    if(!src || !oge_papp_open(&p,W,H,PAPP_SCALE_FIT_ASPECT)) {
        papp_log("oge_bench: allocation failed\n");
        if(src)papp_free(src);
        return 1;
    }
    FILE *csv=fopen("/sd/game_render_r4.csv","w");
    if(csv)fprintf(csv,"mode,size,frames,mean_sprite_us,accepted_fps,rc,mismatches,sram_free,psram_free\n");
    papp_log("oge_bench: 400x240, 4 keyed RGB565 sprites/frame, CPU vs blocking PPA; accepted FPS not scanout\n");
    for(unsigned i=0;i<sizeof(sizes)/sizeof(sizes[0]) && !papp_exit_requested();++i) {
        if(!phase(&p,src,sizes[i],false,csv))break;
        if(!phase(&p,src,sizes[i],true,csv))break;
    }
    if(csv)fclose(csv);
    oge_papp_close(&p);
    papp_free(src);
    papp_log("oge_bench: complete; see /sd/game_render_r4.csv if SD write succeeded\n");
    return 0;
}
