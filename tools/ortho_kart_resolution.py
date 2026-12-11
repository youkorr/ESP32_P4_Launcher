"""Scale only the 3D raster; retain logical 400x240 menu/HUD/touch coordinates."""
from pathlib import Path

def patch(game, width, height, replace_once):
    if (width,height)==(400,240):
        return
    m=game/"main.c"
    r=game/"render.c"
    h=game/"sk.h"
    replace_once(h,'#define VR (VX + VW)',f'#define VR (VX + VW)\n#define ORTHO_RW {width}\n#define ORTHO_RH {height}\n#define ORTHO_VW (VW * ORTHO_RW / W)\n#define ORTHO_VX (VX * ORTHO_RW / W)')
    # Logical blocks partition the higher-resolution surface without overlaps.
    # Preserve the high-res scene wherever the original HUD did not change it.
    helper=r'''
static uint16_t *ortho_menu_dst;
static const uint16_t *ortho_menu_bg;
static int ortho_x(int x){return (x*ORTHO_RW+W-1)/W;}
static int ortho_y(int y){return (y*ORTHO_RH+H-1)/H;}
static void ortho_sample(const uint16_t *hi,uint16_t *lo){
    for(int y=0;y<H;y++)for(int x=0;x<W;x++)
        lo[y*W+x]=(x>=VX&&x<VR)?hi[ortho_y(y)*ORTHO_RW+ortho_x(x)]:0;
}
static void ortho_merge(uint16_t *hi,const uint16_t *lo,bool full){
    for(int y=0;y<H;y++){
        int y0=ortho_y(y),y1=ortho_y(y+1);
        for(int x=0;x<W;x++){
            int x0=ortho_x(x),x1=ortho_x(x+1);
            uint16_t c=lo[y*W+x];
            if(!full&&x>=VX&&x<VR&&hi[y0*ORTHO_RW+x0]==c)continue;
            for(int j=y0;j<y1;j++)for(int i=x0;i<x1;i++)hi[j*ORTHO_RW+i]=c;
        }
    }
}
static int ortho_touch(papp_surface_t *surf,papp_touch_point_t *tp,int max){
    int n=papp_disp_touch(surf,tp,max);
    for(int i=0;i<n&&i<max;i++){
        tp[i].x=tp[i].x*W/ORTHO_RW;tp[i].y=tp[i].y*H/ORTHO_RH;
    }
    return n;
}
static int ortho_menu_present(papp_surface_t *surf,const void *pixels){
    if(!ortho_menu_dst)return -1;
    ortho_merge(ortho_menu_dst,pixels,true);
    return papp_disp_present_ext(surf,ortho_menu_dst);
}
#define papp_disp_touch ortho_touch
#define papp_disp_present_ext ortho_menu_present
#include "../common/gmenu.h"
#undef papp_disp_present_ext
'''
    replace_once(m,'#include "../common/gmenu.h"',helper)
    replace_once(m,'gm_ctx_t c = { g_surf, W, H, g_pres_buf, gm_click };','gm_ctx_t c = { g_surf, W, H, ortho_menu_bg, gm_click };')
    replace_once(m,'.width = W, .height = H,','.width = ORTHO_RW, .height = ORTHO_RH,')
    replace_once(m,'fb[i] = papp_alloc(sizeof(uint16_t) * W * H,','fb[i] = papp_alloc(sizeof(uint16_t) * ORTHO_RW * ORTHO_RH,')
    replace_once(m,'    g_pres_go = papp_sem_create(0, 1);','    uint16_t *logical=papp_alloc(sizeof(uint16_t)*W*H,PAPP_MEM_LARGE,64);\n    ortho_menu_dst=fb[0];\n    g_pres_go = papp_sem_create(0, 1);')
    replace_once(m,'e3d_create(VW, H, 2)','e3d_create(ORTHO_VW, ORTHO_RH, 2)')
    replace_once(m,'bool ok = pres && e;','bool ok = pres && e && logical;')
    replace_once(m,'        if (e)\n            e3d_destroy(e);\n        return 1;','        if (e)\n            e3d_destroy(e);\n        if(logical)papp_free(logical);\n        return 1;')
    replace_once(m,'        uint16_t *px = fb[cur];','        uint16_t *outpx=fb[cur];\n        uint16_t *px=logical;')
    replace_once(m,'e3d_begin(e, px + VX, W);','e3d_begin(e, outpx + ORTHO_VX, ORTHO_RW);')
    replace_once(m,'        int64_t t3 = papp_time_us();','        ortho_sample(outpx,px);\n        int64_t t3 = papp_time_us();')
    replace_once(m,'        g_pres_buf = px;','        ortho_merge(outpx,px,false);\n        ortho_menu_dst=outpx;ortho_menu_bg=px;\n        g_pres_buf = outpx;')
    replace_once(m,'    papp_free(fb[0]);','    papp_free(logical);\n    papp_free(fb[0]);')
    replace_once(r,'    (void)ctx;\n    if (y >= s_horizon)', '    (void)ctx;\n    y=y*H/ORTHO_RH;\n    if (y >= s_horizon)')
    replace_once(r,'s_far[s_col[x]] >= up','s_far[s_col[x*VW/ORTHO_VW]] >= up')
    replace_once(r,'e3d_set_focal(e, FOCAL);','e3d_set_focal(e, FOCAL * ORTHO_RW / W);')
