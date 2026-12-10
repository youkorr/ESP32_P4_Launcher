/* R5: separate isolated sprite latency from contention with display scaling.
 * Compare equivalent unscaled keyed RGB565 output; no change to firmware. */
#include "papp/papp.h"
#include "oge_papp.h"
#include "ortho_fps_hud.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
PAPP_MANIFEST(.id="youkorr.game_render_bench_r5", .name="Game Render Bench R5",
              .version="0.2.0", .main_stack=16384);
enum { W=400,H=240,MAX_S=224,FRAMES=120,SPRITES=4 };
#define KEY 0xf81f
#define BG 0x2104
static const int sx[]={16,120,224,288},sy[]={16,120,16,120};
static const int sizes[]={8,16,32,64,96,128,160,192,224};
enum {CPU,SIMD,PPA};
static const char *names[]={"CPU","SIMD","PPA"};
typedef void (*simd_fn)(uint16_t *,const uint16_t *,size_t);
void oge_key_pie(uint16_t *,const uint16_t *,size_t);
void oge_key_espv(uint16_t *,const uint16_t *,size_t);
static simd_fn simd;
static int xpos(int k,int n){return sx[k]<=W-n?sx[k]:(W-n)&~7;}
static int ypos(int k,int n){return sy[k]<=H-n?sy[k]:H-n;}
static void make_sprite(uint16_t *src,int n,int seed) {
    for(int y=0;y<n;++y)for(int x=0;x<n;++x)
        src[y*n+x]=((x+y+seed)&3)==0?KEY:((x^y^seed)&1?0x07e0:0xffff);
}
static void background(uint16_t *dst,int stride,int seed) {
    uint16_t v=seed&1?BG:0x4208;
    for(int y=0;y<H;++y)for(int x=0;x<W;++x)dst[y*stride+x]=v;
}
static void cpu_row(uint16_t *d,const uint16_t *s,int n) {
    for(int x=0;x<n;++x)if(s[x]!=KEY)d[x]=s[x];
}
static int draw_one(oge_papp *p,const uint16_t *src,int n,int k,int mode) {
    int ox=xpos(k,n),oy=ypos(k,n),stride=p->target.stride;
    uint16_t *dst=p->target.pixels;
    if(mode==PPA) {
        papp_blit_t b={.pixels=src,.w=n,.h=n,.format=PAPP_BLIT_RGB565,
          .flags=PAPP_BLIT_COLORKEY,.x=ox,.y=oy,.key=KEY,.scale_x=256,.scale_y=256};
        return oge_papp_sprite(p,&b);
    }
    for(int y=0;y<n;++y) {
        uint16_t *d=dst+(oy+y)*stride+ox;
        const uint16_t *s=src+y*n;
        if(mode==SIMD) {
            if(((uintptr_t)d|(uintptr_t)s)&15u || n%8) return -1;
            simd(d,s,(size_t)n);
        } else cpu_row(d,s,n);
    }
    return 0;
}
static unsigned validate(const uint16_t *dst,int stride,const uint16_t *src,int n,int seed) {
    unsigned bad=0;
    for(int y=0;y<H;++y)for(int x=0;x<W;++x) {
        uint16_t expected=seed&1?BG:0x4208;
        for(int k=0;k<SPRITES;++k) {
            int dx=x-xpos(k,n),dy=y-ypos(k,n);
            if(dx>=0&&dy>=0&&dx<n&&dy<n) {
                uint16_t v=src[dy*n+dx];if(v!=KEY)expected=v;
            }
        }
        if(dst[y*stride+x]!=expected)++bad;
    }
    return bad;
}
static bool phase(oge_papp *p,uint16_t *src,int n,int mode,bool live,FILE *csv,int rev) {
    unsigned frames=0,bad=0;
    int rc=0;
    int64_t first_us=0,rest_us=0,max_us=0,submit_us=0,elapsed=0;
    /* Two initial patterns, and last frame validation. Never time the check. */
    for(int seed=0;seed<2;++seed) {
        make_sprite(src,n,seed);
        if(!oge_begin(&p->target)){rc=-1;break;}
        background(p->target.pixels,p->target.stride,seed);
        for(int k=0;k<SPRITES&&!rc;++k)rc=draw_one(p,src,n,k,mode);
        if(!rc)bad+=validate(p->target.pixels,p->target.stride,src,n,seed);
        oge_cancel(&p->target);
        if(rc||bad)break;
    }
    make_sprite(src,n,1);
    int64_t begin=papp_time_us();
    if(!rc&&!bad)for(int i=0;i<FRAMES&&!papp_exit_requested();++i) {
        if(!oge_begin(&p->target)){rc=-1;break;}
        background(p->target.pixels,p->target.stride,i);
        int64_t f=0,r=0,m=0;
        for(int k=0;k<SPRITES;++k) {
            int64_t t0=papp_time_us();
            rc=draw_one(p,src,n,k,mode);
            int64_t dt=papp_time_us()-t0;
            if(k==0)f=dt;else r+=dt;
            if(dt>m)m=dt;
            if(rc)break;
        }
        if(!rc&&i==FRAMES-1)bad+=validate(p->target.pixels,p->target.stride,src,n,i);
        if(rc||bad){oge_cancel(&p->target);break;}
        if(live) {
            int64_t t0=papp_time_us();
            rc=oge_end(&p->target);
            submit_us+=papp_time_us()-t0;
        }else oge_cancel(&p->target);
        if(rc)break;
        first_us+=f;rest_us+=r;if(m>max_us)max_us=m;++frames;
        /* No long unbroken CPU loop starving system tasks. Outside timed calls. */
        if(!live && (i&15)==15)papp_delay_ms(1);
    }
    elapsed=papp_time_us()-begin;
    double avg=frames?(double)(first_us+rest_us)/(frames*SPRITES):0;
    double first=frames?(double)first_us/frames:0;
    double rest=frames?(double)rest_us/(frames*(SPRITES-1)):0;
    double rate=live&&elapsed>0?(double)frames*1000000.0/elapsed:0;
    unsigned sram=(unsigned)papp_mem_free_size(PAPP_MEM_FAST),dma=(unsigned)papp_mem_free_size(PAPP_MEM_FAST|PAPP_MEM_DMA),psram=(unsigned)papp_mem_free_size(PAPP_MEM_LARGE);
    papp_log("r5: %s %s %d frames=%u mean=%.2f first=%.2f rest=%.2f fps=%.2f rc=%d bad=%u\n",
        live?"live":"isolated",names[mode],n,frames,avg,first,rest,rate,rc,bad);
    if(csv) {
        fprintf(csv,"%s,%s,%d,%u,%.3f,%.3f,%.3f,%ld,%.3f,%.3f,%d,%u,%u,%u,%u,%d\n",
          live?"live":"isolated",names[mode],n,frames,avg,first,rest,(long)max_us,
          frames?(double)submit_us/frames:0,rate,rc,bad,sram,dma,psram,rev);
        fflush(csv);
    }
    return !papp_exit_requested();
}
int main(int argc,char **argv) {
    (void)argc;(void)argv;
    int rev=papp_chip_rev();
    if(rev>=300)simd=oge_key_espv;
    else if(rev>=100&&rev<200)simd=oge_key_pie;
    /* Unknown silicon: no SIMD execution. */
    FILE *csv=fopen("/sd/game_render_r5.csv","w");
    if(csv)fprintf(csv,"scenario,mode,size,frames,mean_sprite_us,first_sprite_us,rest_sprite_us,max_sprite_us,mean_submit_us,accepted_fps,rc,mismatches,sram_free,dma_sram_free,psram_free,chip_rev\n");
    uint16_t *src=papp_alloc(MAX_S*MAX_S*sizeof(uint16_t),PAPP_MEM_LARGE|PAPP_MEM_DMA,64);
    if(!src){if(csv)fclose(csv);return 1;}
    bool ok=true;
    for(int live=0;live<2&&ok&&!papp_exit_requested();++live) {
        oge_papp p={0};
        /* Fresh surface for each scenario: isolated never calls present.
         * Closing the live surface drains its pending scaling operation. */
        if(!oge_papp_open(&p,W,H,PAPP_SCALE_FIT_ASPECT)){ok=false;break;}
        for(unsigned i=0;i<sizeof(sizes)/sizeof(sizes[0])&&ok;++i)
            for(int mode=CPU;mode<=PPA&&ok;++mode) {
                if(mode==SIMD&&!simd)continue;
                ok=phase(&p,src,sizes[i],mode,live!=0,csv,rev);
            }
        oge_papp_close(&p);
    }
    papp_free(src);
    if(csv)fclose(csv);
    papp_log("r5: %s; /sd/game_render_r5.csv; SIMD rev=%d\n",ok?"complete":"stopped",rev);
    return 0;
}
