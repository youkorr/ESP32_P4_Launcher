#!/usr/bin/env python3
"""SDK 0.2 true-resolution and geometry experiments; no texture override."""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path
from prepare_karting_sdk import ROOT, REV, replace, prepare, benchmark, rev

def rounded(kart,gfx,track):
    # Reuse the SDK's profile generator rather than duplicating tessellation.
    gfx=replace(gfx,'#include "sk.h"','#include "sk.h"\n#include "p4g_quality.h"')
    gfx=replace(gfx,"#define RMAX_K 10","#define RMAX_K P4G_QUALITY_MAX_SEGMENTS")
    a=gfx.index("    float sec[RMAX_S * RMAX_K][2];")
    b=gfx.index("    b_loft(xs, ns, sec, k, rgb, cap0, cap1);",a)
    gfx=gfx[:a]+"""    /* Mesh building is serial, never in the render loop. */
    static float sec[RMAX_S * RMAX_K][2];
    static uint32_t rgb[RMAX_S * RMAX_K];
    if (!p4g_round_profile(xs, rs, yc, (unsigned)ns, (unsigned)k, squash,
                          top, bot, nose, sec, rgb, RMAX_S * RMAX_K))
        return;
"""+gfx[b:]
    kart=replace(kart,'#include "sk.h"','#include "sk.h"\n#include "p4g_quality.h"')
    kart=replace(kart,"m_kart[MAX_KARTS][2]","m_kart[MAX_KARTS][3]")
    kart=replace(kart,"const driver_def_t *d, bool far)","const driver_def_t *d, int lod)")
    kart=replace(kart,"    if (far) {","    if (lod == 1) {")
    kart=replace(kart,"b_round(xs, rs, yc, 6, 8, 0.6f","b_round(xs, rs, yc, 6, lod == 0 ? 48 : 24, 0.6f")
    # Unique full anchor: do not accidentally modify the flame.
    kart=replace(kart,"b_round(xs, rs, yc, 3, 6, 1.f, d->dark","b_round(xs, rs, yc, 3, lod == 0 ? 24 : 12, 1.f, d->dark")
    kart=replace(kart,"b_round(xs, rs, yc, 2, 6, 1.f, 0x505458","b_round(xs, rs, yc, 2, lod == 0 ? 24 : 12, 1.f, 0x505458")
    kart=replace(kart,"0.3f, 8, 5, d->helmet","0.3f, lod == 0 ? 24 : 12, lod == 0 ? 16 : 8, d->helmet")
    kart=replace(kart,"return b_bake(35.f);","return b_bake(60.f);")
    if kart.count("l < 2; l++")!=2:raise RuntimeError("Unexpected LOD loops")
    kart=kart.replace("l < 2; l++","l < 3; l++")
    kart=replace(kart,"make_kart(&k_drivers[i], l != 0)","make_kart(&k_drivers[i], l)")
    kart=replace(kart,"        draw_obj(e, m_kart[k->kind][near ? 0 : 1], &m, col,",
        """        float sx, sy, dep;
        unsigned sides = render_project(o, &sx, &sy, &dep) ?
            p4g_round_lod(FOCAL * 1.3f / dep, 48) : 8;
        int lod = !near ? 1 : sides >= 48 ? 0 : sides >= 12 ? 2 : 1;
        draw_obj(e, m_kart[k->kind][lod], &m, col,""")
    track=replace(track,"0.92f + 0.12f * (hn(j0 + i * step, rows[k] + 20, s)","0.985f + 0.03f * (hn(j0 + i * step, rows[k] + 20, s)")
    track=replace(track,"b_bake(kind == CK_OPEN ? 48.f : 20.f)","b_bake(kind == CK_OPEN ? 65.f : 20.f)")
    track=replace(track,"#define NEAR_D 96.f","#define NEAR_D 144.f")
    return kart,gfx,track

def highres(main,render,num,den):
    # Shared 0.2 implementation, then parameterize its generated source.
    from prepare_karting_sdk02 import highres as original_hd
    main,render=original_hd(main,render)
    w=f"({num}*W/{den})"
    h=f"({num}*H/{den})"
    vw=f"({num}*VW/{den})"
    vx=f"({num}*VX/{den})"
    focal=f"({num}.f*FOCAL/{den}.f)"
    main=replace(main,'#include "hd_hud.h"','#include "scaled_hud.h"')
    main=replace(main,"p4g_papp_open(&g_present, 2*W, 2*H,",
                 f"p4g_papp_open(&g_present, {w}, {h},")
    main=replace(main,"e3d_create(2*VW, 2*H, 2)",f"e3d_create({vw}, {h}, 2)")
    main=replace(main,"if (stride != 2*W)",f"if (stride < {w})")
    main=replace(main,"e3d_begin(e, hd + 2*VX, 2*W);",f"e3d_begin(e, hd + {vx}, stride);")
    main=replace(main,"hd_hud_begin(px,hd);",f"scaled_hud_begin(px,hd,stride,{num},{den});")
    main=replace(main,"hd_hud_end(px,hd);",f"scaled_hud_end(px,hd,stride,{num},{den});")
    main=replace(main,"800x480",f"{400*num//den}x{240*num//den}")
    render=replace(render,"static uint16_t s_col[2*VW];",f"static uint16_t s_col[{vw}];")
    render=replace(render,"static uint16_t s_sky[2*H], s_mesa_c[2*H];",f"static uint16_t s_sky[{h}], s_mesa_c[{h}];")
    render=replace(render,"H - 2*FOCAL * tanf",f"{h} * 0.5f - {focal} * tanf")
    render=replace(render,"y < 2*H; y++",f"y < {h}; y++")
    render=replace(render,"/ 44.f",f"/ (22.f*{num}/{den})")
    render=replace(render,"x < 2*VW; x++",f"x < {vw}; x++")
    render=replace(render,"VW) / (2*FOCAL)",f"{vw} * 0.5f) / {focal}")
    render=replace(render,"if (up > 40)",f"if (up > 20*{num}/{den})")
    render=replace(render,"2*s_far[s_col[x]] >= up",f"{num}*s_far[s_col[x]] >= {den}*up")
    render=replace(render,"e3d_set_focal(e, 2*FOCAL);",f"e3d_set_focal(e, {focal});")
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
    shutil.copyfile(ROOT/"tests/karting/scaled_hud.h",game/"scaled_hud.h")
    shutil.copyfile(ROOT/"include/p4g_quality.h",game/"p4g_quality.h")
    shutil.copytree(ROOT/"e3d",e/"e3d",dirs_exist_ok=True)
    env=dict(os.environ,PAPP_LAUNCHER=str(launcher))
    for variant,label,num,den in (("480","480 ROUND48",3,2),("512","512 ROUND48",8,5),("640","640 ROUND48",2,1)):
        geo=True
        name="spacekarting_perf_"+variant
        for p,data in zip(files,curved if geo else orig):p.write_text(data)
        s,rs=highres(source,render,num,den)
        if geo:
            rs=replace(rs,"ahead < 110.f","ahead < 160.f")
        s=s.replace("spacekarting_r5",name).replace("Space Karting R5","Karting "+label)
        (game/"main.c").write_text(s)
        (game/"render.c").write_text(rs)
        (game/"build.py").write_text(replace(build_source,'"spacekarting"','"'+name+'"'))
        subprocess.run([sys.executable,str(game/"build.py")],env=env,check=True)
        out=e/"build"/name
        dest=ROOT/"build/karting-perf/SDcard/apps"/name
        dest.mkdir(parents=True,exist_ok=True)
        shutil.copy2(out/(name+".papp"),dest)
        shutil.copy2(out/"icon.png",dest)
        print("Built "+name,flush=True)

if __name__=="__main__":main()
