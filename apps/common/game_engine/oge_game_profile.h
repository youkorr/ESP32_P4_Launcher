/* R6 shared profiling: race/gameplay only, buffered in PSRAM.
 * All timings in microseconds, sums per sample. No SD writes in gameplay. */
#ifndef OGE_GAME_PROFILE_H
#define OGE_GAME_PROFILE_H
#include "papp/papp.h"
#include "e3d.h"
#include <stdio.h>
#include <stdint.h>
enum { OGE_PROFILE_CAP=600 };
typedef struct {
    uint32_t elapsed_ms, frames, errors;
    uint64_t frame_us, geom_us, raster_us, update_us, scene_us, hud_us, submit_us, tris;
    uint32_t max_frame_us, sram, dma, psram;
} oge_sample;
typedef struct {
    oge_sample *rows, a;
    unsigned count;
    int64_t start, window;
} oge_profile;
static inline void oge_profile_init(oge_profile *p) {
    p->rows=papp_alloc(OGE_PROFILE_CAP*sizeof(*p->rows),PAPP_MEM_LARGE,64);
    p->start=p->window=papp_time_us();
}
static inline void oge_profile_flush(oge_profile *p,int64_t t) {
    if(p->rows && p->a.frames) {
        p->a.sram=papp_mem_free_size(PAPP_MEM_FAST);
        p->a.dma=papp_mem_free_size(PAPP_MEM_FAST|PAPP_MEM_DMA);
        p->a.psram=papp_mem_free_size(PAPP_MEM_LARGE);
        p->rows[p->count++%OGE_PROFILE_CAP]=p->a;
    }
    p->a=(oge_sample){0};p->window=t;
}
static inline void oge_profile_add(oge_profile *p,bool active,const e3d_stats *st,
    int64_t now,int64_t t1,int64_t t2,int64_t t3,int64_t t4,int64_t t5,int64_t end,int rc) {
    if(!p->rows)return;
    if(!active){oge_profile_flush(p,end);return;}
    oge_sample *a=&p->a;
    uint32_t frame=(uint32_t)(end-now);
    a->elapsed_ms=(uint32_t)((end-p->start)/1000);
    ++a->frames;if(rc)++a->errors;
    a->frame_us+=frame;a->geom_us+=st->t_geom_us;a->raster_us+=st->t_raster_us;
    a->update_us+=t1-now;a->scene_us+=t2-t1;a->hud_us+=t4-t3;a->submit_us+=end-t5;
    a->tris+=st->tris_drawn;
    if(frame>a->max_frame_us)a->max_frame_us=frame;
    if(end-p->window>=1000000)oge_profile_flush(p,end);
}
static inline void oge_profile_save(oge_profile *p,const char *path) {
    if(!p->rows)return;
    oge_profile_flush(p,papp_time_us());
    FILE *f=fopen(path,"w");
    if(f){
        fprintf(f,"elapsed_ms,frames,errors,mean_frame_us,mean_geom_us,mean_raster_us,mean_update_us,mean_scene_us,mean_hud_us,mean_submit_us,mean_tris,max_frame_us,sram_free,dma_sram_free,psram_free\n");
        unsigned first=p->count>OGE_PROFILE_CAP?p->count-OGE_PROFILE_CAP:0;
        for(unsigned i=first;i<p->count;++i){
            const oge_sample *r=&p->rows[i%OGE_PROFILE_CAP];double n=r->frames;
            fprintf(f,"%lu,%lu,%lu,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%lu,%lu,%lu,%lu\n",
              (unsigned long)r->elapsed_ms,(unsigned long)r->frames,(unsigned long)r->errors,
              r->frame_us/n,r->geom_us/n,r->raster_us/n,r->update_us/n,r->scene_us/n,r->hud_us/n,r->submit_us/n,r->tris/n,
              (unsigned long)r->max_frame_us,(unsigned long)r->sram,(unsigned long)r->dma,(unsigned long)r->psram);
        }
        fclose(f);
    }else papp_log("R6: profile file open failed: %s\n",path);
    papp_free(p->rows);p->rows=NULL;
}
#endif
