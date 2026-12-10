#!/usr/bin/env python3
"""R8: identical automatic Space Karting workload, three raster kernels."""
import os
import shutil
import subprocess
import sys
from pathlib import Path
from prepare_spacekarting_r5 import ROOT, replace
from prepare_three_games_r6 import optimize, host_frame
from prepare_spacekarting_r7 import benchmark

def run(*a, **kw):
    subprocess.run(a,check=True,**kw)

# Dispatch only long Gouraud spans, preserving scalar prefix/tail and
# original floor, shadow, line and flat paths. No extra per-frame buffers.
SPAN = r"""
static inline bool r8_gouraud(tile_t *tl,int32_t *z, uint16_t *c, int n,
    int32_t w,int32_t dw,int32_t r,int32_t g,int32_t b,int32_t dr,int32_t dg,int32_t db)
{
    if(n < 16 || !s_simd || !s_simd->span || !s_r8_ok) return false;
    int64_t end=(int64_t)w+(int64_t)dw*(n-1);
    if(end<INT32_MIN || end>INT32_MAX)return false;
    /* R8 logical RGB shifts require nonnegative 16.16 channels. */
    int64_t er=(int64_t)r+(int64_t)dr*(n-1);
    int64_t eg=(int64_t)g+(int64_t)dg*(n-1);
    int64_t eb=(int64_t)b+(int64_t)db*(n-1);
    if((uint32_t)r>C_MAX || (uint32_t)g>C_MAX || (uint32_t)b>C_MAX ||
       er<0 || er>C_MAX || eg<0 || eg>C_MAX || eb<0 || eb>C_MAX)return false;
    int i=0;
    for(;i<n && ((uintptr_t)(z+i)&15);++i,w+=dw,r+=dr,g+=dg,b+=db)
        if(w>z[i]){z[i]=w;c[i]=pack565(r,g,b);}
    int count=(n-i)&~3;
    if(count){
        s_simd->span(z+i,c+i,count,w,dw,r,g,b,dr,dg,db);
        ++tl->r8_spans;
        tl->r8_pixels += (uint32_t)count;
        i+=count;
        if(i==n)return true;
        w=(int32_t)((int64_t)w+(int64_t)count*dw);
        r+=count*dr;g+=count*dg;b+=count*db;
    }
    for(;i<n;++i){
        if(w>z[i]){z[i]=w;c[i]=pack565(r,g,b);}
        if(i+1<n){w+=dw;r+=dr;g+=dg;b+=db;}
    }
    return true;
}
"""

def install(e, original, rgb):
    src=e/"e3d/src"
    h=src/"e3d_simd.h"
    inc=src/"e3d_simd_kernels.inc"
    hs,ks=original
    h.write_text(replace(hs,"    void (*copy64)(void *dst, const void *src, size_t n);",
       """    void (*copy64)(void *dst, const void *src, size_t n);
    void (*span)(int32_t *,uint16_t *,int,int32_t,int32_t,int32_t,int32_t,int32_t,int32_t,int32_t,int32_t);
    bool (*span_check)(void);"""))
    if rgb:
        prefix="#define R8_VECTOR_RGB 1\n"
    else:
        prefix=""
    inc.write_text(replace(ks,"static const e3d_simd_t simd_table = { E3D_SIMD_NAME, simd_light, simd_fill64, simd_copy64 };",
        prefix+'#include "oge_r8_span.inc"\nstatic const e3d_simd_t simd_table = { E3D_SIMD_NAME, simd_light, simd_fill64, simd_copy64, r8_span, r8_span_check };'))
    shutil.copyfile(ROOT/"apps/common/game_engine/oge_r8_span.inc",src/"oge_r8_span.inc")

def renderer(s):
    s=replace(s,"    int y0, y1;\n} tile_t;","    int y0, y1;\n    uint32_t r8_spans, r8_pixels;\n} tile_t;")
    s=replace(s,"static bool s_simd_picked;","""static bool s_simd_picked;
static bool s_r8_ok;
int e3d_r8_status(void) { return s_r8_ok ? 1 : (s_simd ? -1 : 0); }
void e3d_r8_counts(const e3d_t *e,uint32_t *spans,uint32_t *pixels) {
    *spans=e->tile[0].r8_spans+e->tile[1].r8_spans;
    *pixels=e->tile[0].r8_pixels+e->tile[1].r8_pixels;
}""")
    s=replace(s,'        E3D_LOG("SIMD: %s", s_simd ? s_simd->name : "none, plain C");',
        '''        E3D_LOG("SIMD: %s", s_simd ? s_simd->name : "none, plain C");
        s_r8_ok = s_simd && s_simd->span_check && s_simd->span_check();
        E3D_LOG("R8 span self-test: %s", s_r8_ok ? "PASS" : "UNAVAILABLE/FAIL");''')
    s=replace(s,"static inline int32_t fx16(float v)",SPAN+"\nstatic inline int32_t fx16(float v)")
    s=replace(s,"""        } else {
            for (int i = 0; i < n; i++, w += dw, cr += sr, cg += sg, cb += sb2)
                if (w > zb[i]) {""","""        } else {
            if (r8_gouraud(tl,zb,fb,n,w,dw,cr,cg,cb,sr,sg,sb2)) continue;
            for (int i = 0; i < n; i++, w += dw, cr += sr, cg += sg, cb += sb2)
                if (w > zb[i]) {""")
    return s

def report(s,name,variant):
    # Status is separate from timed CSV; on unsupported chip / mismatch stop
    # rather than silently reporting C as SIMD. No writes in measured loops.
    status = "1" if variant=="base" else "e3d_r8_status()"
    if variant!="base":
        s=replace(s,'#include "e3d.h"','#include "e3d.h"\nextern int e3d_r8_status(void);\nextern void e3d_r8_counts(const e3d_t *,uint32_t *,uint32_t *);')
    s=replace(s,"    if (!nosound)\n        audio_start();",
        """    int r8_status = """+status+""";
    FILE *status_file = fopen("/sd/"""+name+"""_status.txt","w");
    if (status_file) {
        fprintf(status_file,"variant="""+variant+"""\\nstatus=%d\\nchip_rev=%d\\n",r8_status,papp_chip_rev());
        fclose(status_file);
    }
    papp_log("R8 """+variant+""": status=%d\\n",r8_status);
    if (r8_status != 1) {
        e3d_destroy(e);
        trk_free();
        kart_free_meshes();
        items_free_meshes();
        oge_papp_close(&g_present);
        return 2;
    }
    if (!nosound)
        audio_start();""")
    if variant!="base":
        s=replace(s,"    audio_stop();\n    if (profile)", """    audio_stop();
    uint32_t vector_spans=0,vector_pixels=0;
    e3d_r8_counts(e,&vector_spans,&vector_pixels);
    status_file=fopen("/sd/"""+name+"""_status.txt","a");
    if(status_file) {
        fprintf(status_file,"vector_spans=%lu\\nvector_pixels=%lu\\n",(unsigned long)vector_spans,(unsigned long)vector_pixels);
        fclose(status_file);
    }
    if (profile)""")
    return s

def main():
    e=Path(sys.argv[1]).resolve()
    env=dict(os.environ,PAPP_LAUNCHER=str(ROOT))
    run(sys.executable,str(ROOT/"tools/prepare_spacekarting_r5.py"),str(e))
    game=e/"game/spacekarting"
    main=game/"main.c"
    build=game/"build.py"
    source=benchmark(main.read_text());b=build.read_text()
    r=e/"e3d/src/e3d_render.c"
    h=e/"e3d/src/e3d_simd.h";k=e/"e3d/src/e3d_simd_kernels.inc"
    originals=(h.read_text(),k.read_text())
    base=optimize(r.read_text())
    vector=renderer(base)
    out=e/"r8_validation";out.mkdir()
    r.write_text(base)
    host_frame(e,out/"base.rgb565")
    install(e,originals,False)
    r.write_text(vector)
    host_frame(e,out/"vector.rgb565")
    if (out/"base.rgb565").read_bytes() != (out/"vector.rgb565").read_bytes():
        raise RuntimeError("R8 scalar fallback pixel regression")
    print("R8: host fallback frames identical; vector kernels require chip self-test",flush=True)
    for variant in ("base","depth","rgb"):
        name="spacekarting_r8_"+variant
        if variant=="base":
            h.write_text(originals[0]);k.write_text(originals[1]);r.write_text(base)
        else:
            install(e,originals,variant=="rgb");r.write_text(vector)
        s=report(source,name,variant)
        s=s.replace("spacekarting_r5",name).replace("Space Karting R5","Space Karting R8 "+variant.upper())
        main.write_text(s)
        build.write_text(replace(b,'"spacekarting_r5"','"'+name+'"'))
        run(sys.executable,str(build),env=env)
    run("git","-C",str(e),"diff","--check")

if __name__=="__main__":
    main()
