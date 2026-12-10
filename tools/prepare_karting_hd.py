#!/usr/bin/env python3
"""Independent true-resolution and geometry experiments on the original engine."""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path
from prepare_karting_sdk import ROOT, REV, replace, prepare, benchmark, rev

def rounded(kart,gfx,track):
    # All original mesh colour roles and collision dimensions remain.
    gfx=replace(gfx,"#define RMAX_K 10","#define RMAX_K 24")
    kart=replace(kart,"b_round(xs, rs, yc, 6, 8, 0.6f","b_round(xs, rs, yc, 6, 24, 0.6f")
    kart=replace(kart,"b_round(xs, rs, yc, 3, 6, 1.f","b_round(xs, rs, yc, 3, 16, 1.f")
    kart=replace(kart,"b_round(xs, rs, yc, 2, 6, 1.f","b_round(xs, rs, yc, 2, 16, 1.f")
    kart=replace(kart,"0.3f, 8, 5, d->helmet","0.3f, 16, 10, d->helmet")
    kart=replace(kart,"return b_bake(35.f);","return b_bake(52.f);")
    # Retain low-detail distant karts but extend the range of the round model.
    # Canyon: retain original seam positions and collision geometry.
    # Reduce per-quad brightness jumps and use smoother normals on open walls.
    track=replace(track,"0.92f + 0.12f * (hn(j0 + i * step, rows[k] + 20, s)","0.98f + 0.04f * (hn(j0 + i * step, rows[k] + 20, s)")
    track=replace(track,"b_bake(kind == CK_OPEN ? 48.f : 20.f)","b_bake(kind == CK_OPEN ? 65.f : 20.f)")
    track=replace(track,"#define NEAR_D 96.f","#define NEAR_D 144.f")
    return kart,gfx,track

def highres(main,render):
    main=replace(main,'#include "p4g_papp.h"','#include "p4g_papp.h"\n#include "hd_hud.h"')
    main=replace(main,"p4g_papp_open(&g_present, W, H,","p4g_papp_open(&g_present, 2*W, 2*H,")
    main=replace(main,"    e3d_t *e = e3d_create(VW, H, 2);","    uint16_t *logical = papp_alloc((size_t)W*H*sizeof(uint16_t), PAPP_MEM_LARGE, 64);\n    e3d_t *e = e3d_create(2*VW, 2*H, 2);")
    main=replace(main,"bool ok = g_surf && e;","bool ok = g_surf && e && logical;")
    main=replace(main,"        p4g_papp_close(&g_present);\n        return 1;","        p4g_papp_close(&g_present);\n        if(logical) papp_free(logical);\n        return 1;")
    main=replace(main,"        uint16_t *px = g_present.target.pixels;","        uint16_t *hd = g_present.target.pixels;\n        uint16_t *px = logical;")
    main=replace(main,"if (stride != W)","if (stride != 2*W)")
    main=replace(main,"e3d_begin(e, px + VX, W);","e3d_begin(e, hd + 2*VX, 2*W);")
    main=replace(main,"        int64_t t3 = papp_time_us();","        int64_t t3 = papp_time_us();\n        hd_hud_begin(px,hd);")
    main=replace(main,"        int64_t p0 = papp_time_us();","        hd_hud_end(px,hd);\n        int64_t p0 = papp_time_us();")
    # Match the success path separately from the indented error path.
    main=replace(main,"\n    p4g_papp_close(&g_present);","\n    p4g_papp_close(&g_present);\n    papp_free(logical);")
    main=replace(main,"direct RGB565 compositor surfaces, 400x240","direct RGB565 compositor surfaces, 800x480")
    # Only the 3D camera/background is scaled. HUD projection stays logical.
    render=replace(render,"static uint16_t s_col[VW];","static uint16_t s_col[2*VW];")
    render=replace(render,"static uint16_t s_sky[H], s_mesa_c[H];","static uint16_t s_sky[2*H], s_mesa_c[2*H];")
    render=replace(render,"H * 0.5f - FOCAL * tanf","H - 2*FOCAL * tanf")
    render=replace(render,"y < H; y++","y < 2*H; y++")
    render=replace(render,"/ 22.f","/ 44.f")
    render=replace(render,"x < VW; x++","x < 2*VW; x++")
    render=replace(render,"VW * 0.5f) / FOCAL","VW) / (2*FOCAL)")
    render=replace(render,"if (up > 20)","if (up > 40)")
    render=replace(render,"s_far[s_col[x]] >= up","2*s_far[s_col[x]] >= up")
    render=replace(render,"e3d_set_focal(e, FOCAL);","e3d_set_focal(e, 2*FOCAL);")
    return main,render

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("--engine",type=Path,required=True)
    parser.add_argument("--launcher",type=Path,required=True)
    args=parser.parse_args()
    e=args.engine.resolve()
    launcher=args.launcher.resolve()
    if rev(e)!=REV:raise RuntimeError("Unexpected upstream engine revision")
    if rev(launcher)!=(ROOT/"reference/LAUNCHER_SDK_REVISION.txt").read_text().strip():raise RuntimeError("Unexpected Launcher SDK revision")
    if subprocess.check_output(["git","-C",str(e),"status","--porcelain"],text=True).strip():raise RuntimeError("Use a clean disposable e3d checkout")
    game=e/"game/spacekarting"
    source=benchmark(prepare(game))
    # Geometry changes triangle counts. Hash simulation only, not raster output.
    source=replace(source,"            bench_hash=(bench_hash ^ (uint32_t)st->tris_drawn)*16777619u;","            /* triangle count is recorded in CSV, not simulation hash */")
    files=[game/"kart.c",game/"gfx.c",game/"track.c"]
    orig=[p.read_text() for p in files]
    curved=rounded(*orig)
    render=(game/"render.c").read_text()
    build_source=(game/"build.py").read_text()
    shutil.copyfile(ROOT/"tests/karting/hd_hud.h",game/"hd_hud.h")
    env=dict(os.environ,PAPP_LAUNCHER=str(launcher))
    for variant,label,hd,geo in (("base","BASE",False,False),("round","ROUND",False,True),
                                 ("hd","HD",True,False),("hdround","HD ROUND",True,True)):
        name="spacekarting_hd_"+variant
        for p,data in zip(files,curved if geo else orig):p.write_text(data)
        s,rs=highres(source,render) if hd else (source,render)
        if geo:
            rs=replace(rs,"ahead < 110.f","ahead < 160.f")
        s=s.replace("spacekarting_r5",name).replace("Space Karting R5","Karting "+label)
        (game/"main.c").write_text(s)
        (game/"render.c").write_text(rs)
        (game/"build.py").write_text(replace(build_source,'"spacekarting"','"'+name+'"'))
        subprocess.run([sys.executable,str(game/"build.py")],env=env,check=True)
        out=e/"build"/name
        dest=ROOT/"build/karting-hd/SDcard/apps"/name
        dest.mkdir(parents=True,exist_ok=True)
        shutil.copy2(out/(name+".papp"),dest)
        shutil.copy2(out/"icon.png",dest)
        print("Built "+name,flush=True)

if __name__=="__main__":main()
