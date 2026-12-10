#!/usr/bin/env python3
"""SDK 0.7 cached triangle setup and exact fast HUD/fog; full HD, original palette."""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path
from prepare_karting_sdk import ROOT, REV, replace, prepare, benchmark, rev

def rounded(kart,gfx,track,curve):
    from prepare_karting_sram import rounded as original
    kart,gfx,track=original(kart,gfx,track)
    if not curve:return kart,gfx,track
    gfx=replace(gfx,"#define RMAX_S 8","#define RMAX_S 16")
    # Keep the original nose colour on both subdivisions of its first segment.
    gfx=replace(gfx,"    b_loft(xs, ns, sec, k, rgb, cap0, cap1);",
        "    if(ns==11 && nose) for(int j=0;j<k;++j) rgb[k+j]=nose;\n    b_loft(xs, ns, sec, k, rgb, cap0, cap1);")
    kart=replace(kart,"        b_round(xs, rs, yc, 6, lod == 0 ? 48 : 24, 0.6f, d->body",
        """        float fx[11], fr[11], fy[11];
        bool smooth=lod==0 && p4g_smooth_profile(xs,rs,yc,6,fx,fr,fy,11);
        b_round(smooth?fx:xs, smooth?fr:rs, smooth?fy:yc, smooth?11:6, lod == 0 ? 48 : 24, 0.6f, d->body""")
    track=replace(track,"b_bake(kind == CK_OPEN ? 65.f : 20.f)","b_bake(kind == CK_OPEN ? 65.f : 62.f)")
    track=replace(track,"float sh = ((j0 + i) & 1) ? 0.92f : 1.04f;","float sh = ((j0 + i) & 1) ? 0.97f : 1.02f;")
    return kart,gfx,track

def highres(main,render,num,den):
    from prepare_karting_perf import highres as original
    return original(main,render,num,den)

def diagnostic(s,fast):
    from prepare_karting_sram import diagnostic as original
    s=original(s,fast)
    s=replace(s,"tris, acquire_us, overlay_us;","tris, acquire_us, overlay_us, aa_us;")
    s=replace(s,"            accum.overlay_us += overlay_us;","            accum.overlay_us += overlay_us;\n            accum.aa_us += st->t_aa_us;")
    s=replace(s,"mean_acquire_us,mean_overlay_us\\n","mean_acquire_us,mean_overlay_us,mean_aa_us\\n")
    s=replace(s,"%.2f,%lu,%lu,%lu,%lu,%.2f,%.2f\\n","%.2f,%lu,%lu,%lu,%lu,%.2f,%.2f,%.2f\\n")
    s=replace(s,"r->acquire_us/n,r->overlay_us/n);","r->acquire_us/n,r->overlay_us/n,r->aa_us/n);")
    return s

def direct_hud(main,hud):
    # All current 2D helpers and item icons use logical coordinates.
    # Menus use launcher APIs, not this pointer. No global display resolution change.
    main=replace(main,'#include "fast_hud.h"','extern void hud_hd_set_stride(int stride);')
    main=replace(main,"    uint16_t *logical = papp_alloc((size_t)W*H*sizeof(uint16_t), PAPP_MEM_LARGE, 64);\n","")
    main=replace(main,"bool ok = g_surf && e && logical;","bool ok = g_surf && e;")
    main=replace(main,"        if(logical) papp_free(logical);\n","")
    main=replace(main,"        uint16_t *px = logical;","        uint16_t *px = hd;")
    main=replace(main,"    papp_free(logical);\n","")
    main=replace(main,"        fast_hud_begin(px,hd,stride);","        hud_hd_set_stride(stride);")
    main=replace(main,"        fast_hud_end(px,hd,stride);","        hud_hd_set_stride(0);")
    # Explicitly initialise the bars even for title/lobby (original adapter
    # zeroed them, and those states leave a one-pixel gap).
    main=replace(main,"        hud_hd_set_stride(stride);","        hud_hd_set_stride(stride);\n        fill(px,0,0,VX,H,0);\n        fill(px,VR,0,W-VR,H,0);")
    hud=replace(hud,'#include "sk.h"','#include "sk.h"\n#include "p4g_2d.h"\nstatic int hud_hd_stride;\nvoid hud_hd_set_stride(int stride){hud_hd_stride=stride;}')
    hud=replace(hud,"    e3d_text(px, W, W, H, x + 1, y + 1, s, 0x0000, scale);",
        "    if(hud_hd_stride){\n        e3d_text(px,hud_hd_stride,2*W,2*H,2*(x+1),2*(y+1),s,0,2*scale);\n        e3d_text(px,hud_hd_stride,2*W,2*H,2*x,2*y,s,col,2*scale);\n        return;\n    }\n    e3d_text(px, W, W, H, x + 1, y + 1, s, 0x0000, scale);")
    hud=replace(hud,"    int x1 = x + w, y1 = y + h;",
        "    if(hud_hd_stride){p4g_fill2x(px,hud_hd_stride,W,H,x,y,w,h,col);return;}\n    int x1 = x + w, y1 = y + h;")
    hud=replace(hud,"    if (keep >= 8)\n        return;",
        "    if(hud_hd_stride){p4g_shade2x(px,hud_hd_stride,W,H,x0,y0,x1,y1,keep);return;}\n    if (keep >= 8)\n        return;")
    return main,hud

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
    source=replace(source,"++bench_frames >= 2400","++bench_frames >= 600")
    source=replace(source,"bench_frames==2400","bench_frames==600")
    # Geometry changes triangle counts. Hash simulation only, not raster output.
    source=replace(source,"            bench_hash=(bench_hash ^ (uint32_t)st->tris_drawn)*16777619u;","            /* triangle count is recorded in CSV, not simulation hash */")
    files=[game/"kart.c",game/"gfx.c",game/"track.c"]
    orig=[p.read_text() for p in files]
    curved=rounded(*orig,False)
    smooth=rounded(*orig,True)
    render=(game/"render.c").read_text()
    hud=(game/"hud.c").read_text()
    shutil.copyfile(ROOT/"include/p4g_2d.h",game/"p4g_2d.h")
    build_source=(game/"build.py").read_text()
    shutil.copyfile(ROOT/"tests/karting/scaled_hud.h",game/"scaled_hud.h")
    shutil.copyfile(ROOT/"tests/karting/fast_hud.h",game/"fast_hud.h")
    shutil.copyfile(ROOT/"include/p4g_quality.h",game/"p4g_quality.h")
    shutil.copytree(ROOT/"e3d",e/"e3d",dirs_exist_ok=True)
    env=dict(os.environ,PAPP_LAUNCHER=str(launcher))
    engine_file=e/"e3d/src/e3d_render.c"
    engine_source=engine_file.read_text()
    for variant,label,cache,fast2d in (
        ("ref","07 REF",False,False),
        ("cache","07 CACHE",True,False),
        ("fast","07 FAST",False,True),
        ("all","07 ALL",True,True)):
        th,chunks=8,8
        colors=False
        direct=opt=fast=curve=dither=True
        aa=0
        simd=False
        integer=False
        num,den=2,1
        engine=replace(engine_source,"#define TILE_H  16",f"#define TILE_H  {th}")
        engine=replace(engine,"#define P4G_FAST_QUALITY 1",f"#define P4G_FAST_QUALITY {int(opt)}")
        engine=replace(engine,"#define E3D_SRAM_CHUNKS 8",f"#define E3D_SRAM_CHUNKS {chunks}")
        engine_file.write_text(engine)
        geo=True
        name="spacekarting_sdk07_"+variant
        for p,data in zip(files,smooth if curve else curved):p.write_text(data)
        s,rs=highres(source,render,num,den)
        s=diagnostic(s,fast)
        s=replace(s,"overlay_us, aa_us;","overlay_us, aa_us, aa_seam_us;")
        s=replace(s,"            accum.aa_us += st->t_aa_us;","            accum.aa_us += st->t_aa_us;\n            accum.aa_seam_us += st->t_aa_seam_us;")
        s=replace(s,"mean_overlay_us,mean_aa_us\\n","mean_overlay_us,mean_aa_us,mean_aa_seam_us\\n")
        s=replace(s,"%.2f,%lu,%lu,%lu,%lu,%.2f,%.2f,%.2f\\n","%.2f,%lu,%lu,%lu,%lu,%.2f,%.2f,%.2f,%.2f\\n")
        s=replace(s,"r->overlay_us/n,r->aa_us/n);","r->overlay_us/n,r->aa_us/n,r->aa_seam_us/n);")
        s=replace(s,"overlay_us, aa_us, aa_seam_us;","overlay_us, aa_us, aa_seam_us, simd_pixels;")
        s=replace(s,"            accum.aa_seam_us += st->t_aa_seam_us;","            accum.aa_seam_us += st->t_aa_seam_us;\n            accum.simd_pixels += st->simd_pixels;")
        s=replace(s,"mean_aa_seam_us\\n","mean_aa_seam_us,mean_simd_pixels\\n")
        s=replace(s,"%.2f,%lu,%lu,%lu,%lu,%.2f,%.2f,%.2f,%.2f\\n","%.2f,%lu,%lu,%lu,%lu,%.2f,%.2f,%.2f,%.2f,%.2f\\n")
        s=replace(s,"r->aa_seam_us/n);","r->aa_seam_us/n,r->simd_pixels/n);")
        if integer:s=replace(s,"PAPP_SCALE_FIT_ASPECT","PAPP_SCALE_INTEGER")
        s=replace(s,"    unsigned bench_frames = 0;","    unsigned bench_frames = 0;\n    uint32_t peak_chunks=0,peak_chunks_sram=0;\n    uint64_t setup_hits=0,setup_misses=0;\n    unsigned setup_workers=0;")
        s=replace(s,"            accum.simd_pixels += st->simd_pixels;","            accum.simd_pixels += st->simd_pixels;\n            if(st->prim_chunks>peak_chunks){peak_chunks=st->prim_chunks;peak_chunks_sram=st->prim_chunks_sram;}\n            setup_hits+=st->setup_hits;setup_misses+=st->setup_misses;setup_workers=st->setup_workers;")
        s=replace(s,"        fclose(status_file);",
            '        fprintf(status_file,"simd=%s\\naa_mode=%d\\naa_seam_bytes=%lu\\nraster_kernel=%s\\nprim_chunks=%lu\\nprim_chunks_sram=%lu\\n",e3d_simd_name(),e3d_aa_mode(e),(unsigned long)e3d_aa_seam_bytes(e),e3d_raster_kernel(e),(unsigned long)peak_chunks,(unsigned long)peak_chunks_sram);\n        fprintf(status_file,"setup_hits=%llu\\nsetup_misses=%llu\\nsetup_workers=%u\\n",(unsigned long long)setup_hits,(unsigned long long)setup_misses,setup_workers);\n        fclose(status_file);')
        rs=replace(rs,"    par->fog_keep_bg = true;",f"    par->fog_keep_bg = true;\n    par->dither = {str(dither).lower()};\n    par->aa = {aa};\n    par->simd_raster = {str(simd).lower()};\n    par->fast_dither = {str(colors).lower()};\n    par->cache_setup = {str(cache).lower()};\n    par->fast_fog = {str(fast2d).lower()};")
        if geo:
            rs=replace(rs,"ahead < 110.f","ahead < 160.f")
        s=s.replace("spacekarting_r5",name).replace("Space Karting R5","Karting "+label)
        hs=hud
        if direct:s,hs=direct_hud(s,hs)
        if fast2d:
            hs=hs.replace("e3d_text(px,hud_hd_stride,","e3d_text_fast(px,hud_hd_stride,")
            # Race HUD covers both bars completely, so avoid painting them twice.
            s=replace(s,"        fill(px,0,0,VX,H,0);\n        fill(px,VR,0,W-VR,H,0);",
                "        if(g_icon||g_state==ST_TITLE||g_state==ST_LOBBY){fill(px,0,0,VX,H,0);fill(px,VR,0,W-VR,H,0);}")
        (game/"hud.c").write_text(hs)
        (game/"main.c").write_text(s)
        (game/"render.c").write_text(rs)
        (game/"build.py").write_text(replace(build_source,'"spacekarting"','"'+name+'"'))
        subprocess.run([sys.executable,str(game/"build.py")],env=env,check=True)
        out=e/"build"/name
        dest=ROOT/"build/karting-sdk07/SDcard/apps"/name
        dest.mkdir(parents=True,exist_ok=True)
        shutil.copy2(out/(name+".papp"),dest)
        shutil.copy2(out/"icon.png",dest)
        print("Built "+name,flush=True)

if __name__=="__main__":main()
