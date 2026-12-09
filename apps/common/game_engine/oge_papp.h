/* PAPP backend for Ortho Game Engine R4. Owns one two-buffer surface.
 * Caller must finish all CPU drawing before PPA operations; no parallel
 * PPA and CPU writes into the same target. Destruction drains compositor. */
#ifndef OGE_PAPP_H
#define OGE_PAPP_H
#include "papp/papp.h"
#include "oge_target.h"

typedef struct {
    oge_target target;
    papp_surface_t *surface;
} oge_papp;

static inline uint16_t *oge_papp_acquire(void *ctx, int *stride)
{
    return (uint16_t *)papp_disp_lock((papp_surface_t *)ctx, stride);
}
static inline int oge_papp_submit(void *ctx)
{
    return papp_disp_present((papp_surface_t *)ctx);
}
static inline bool oge_papp_open(oge_papp *p, int w, int h, uint8_t scale)
{
    static const oge_ops ops = {oge_papp_acquire, oge_papp_submit};
    if (!p || p->surface || w <= 0 || h <= 0 || w > 4096 || h > 4096)
        return false;
    papp_surface_cfg_t cfg = { .width = w, .height = h,
        .format = PAPP_PIXFMT_RGB565, .scale = scale, .buffers = 2 };
    p->surface = papp_disp_surface_create(&cfg);
    if (!p->surface) return false;
    p->target = (oge_target){ .ops = &ops, .ctx = p->surface, .w = w, .h = h };
    return true;
}
static inline int oge_papp_sprite(oge_papp *p, const papp_blit_t *b)
{
    if (!p || !p->surface || !p->target.active || !b) return -1;
    return papp_disp_blit(p->surface, b);
}
static inline void oge_papp_close(oge_papp *p)
{
    if (!p) return;
    oge_cancel(&p->target);
    if (p->surface) papp_disp_surface_destroy(p->surface);
    p->surface = NULL;
    p->target = (oge_target){0};
}
#endif
