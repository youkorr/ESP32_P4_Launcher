/* ESP32-P4 3D SDK 0.2 experimental quality helpers. C99, no allocations.
 * Generate known round profiles, not arbitrary subdivision of flat triangles. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <math.h>
#define P4G_QUALITY_MAX_SEGMENTS 64
#define P4G_QUALITY_PI 3.14159265358979323846f
/* Choose a tier using projected radius in pixels. max_segments is a hard cap. */
static inline unsigned p4g_round_lod(float radius_px,unsigned max_segments)
{
    unsigned n=radius_px>=48.f?64:radius_px>=20.f?48:radius_px>=8.f?24:radius_px>=3.f?12:8;
    if(max_segments<8)return 0;
    if(n>max_segments)n=max_segments;
    return n&~1u;
}
/* xs, radii, centres: ns stations along X, with Y vertical, Z lateral.
 * Output sec is Z,Y pairs. Preserve original top/bottom/nose RGB24 exactly.
 * Caller owns buffers; no allocations or per-frame tessellation. */
static inline bool p4g_round_profile(const float *xs,const float *r,const float *yc,
    unsigned ns,unsigned sides,float squash,uint32_t top,uint32_t bottom,uint32_t nose,
    float (*sec)[2],uint32_t *colors,size_t capacity)
{
    if(!xs||!r||!yc||!sec||!colors||ns<2||sides<4||sides>64||(sides&1u)||
       ns>capacity/sides||!isfinite(squash)||squash<=0)return false;
    for(unsigned i=0;i<ns;++i)
        if(!isfinite(xs[i])||!isfinite(r[i])||!isfinite(yc[i])||r[i]<0||
           (i&&((xs[1]>xs[0])?xs[i]<=xs[i-1]:xs[i]>=xs[i-1])))return false;
    for(unsigned j=0;j<sides;++j){
        float a=2.f*P4G_QUALITY_PI*(float)j/(float)sides;
        float z=cosf(a),y=sinf(a)*squash;
        for(unsigned i=0;i<ns;++i){
            sec[i*sides+j][0]=r[i]*z;
            sec[i*sides+j][1]=yc[i]+r[i]*y;
            colors[i*sides+j]=(i==0&&nose)?nose:j<sides/2?top:bottom;
        }
    }
    return true;
}
/* A resolution recommendation only. Recreate targets BETWEEN scenes;
 * never reallocate a renderer or a DMA buffer while it is in flight.
 * Caller supplies smoothed frame time and total available memory budget. */
static inline unsigned p4g_resolution_scale(unsigned current,unsigned frame_us,
    unsigned budget_us,size_t free_bytes,size_t hd_extra_bytes)
{
    if(!budget_us)return 1;
    if(current==2)
        return (uint64_t)frame_us*100u>(uint64_t)budget_us*115u?1:2;
    return free_bytes>=hd_extra_bytes&&(uint64_t)frame_us*100u<(uint64_t)budget_us*45u?2:1;
}
