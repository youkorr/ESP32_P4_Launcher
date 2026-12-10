#!/usr/bin/env python3
"""Visual quality A/B on Gil's pinned original renderer, never the SDK preview."""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path
from prepare_karting_sdk import ROOT, REV, replace, prepare, benchmark, rev

def satin(engine, header, kart):
    # Object-local specular attenuation; use the same coefficient for both
    # scalar and batched lighting. No global mutable state or UV overrides.
    header=replace(header,"    E3D_UNLIT        = 1u << 6,","    E3D_SATIN        = 1u << 7,   /* preserve mesh palette, soften highlight */\n    E3D_UNLIT        = 1u << 6,")
    engine=replace(engine,"const float n[3], float *kd, float *ks)","const float n[3], float *kd, float *ks, float specular)")
    engine=replace(engine,"* e->par.specular;","* specular;")
    engine=replace(engine,"                                  bool back)","                                  bool back, float specular)")
    engine=replace(engine,"e->par.specular * lc[c] * 16.f","specular * lc[c] * 16.f")
    engine=replace(engine,"    bool batch = !unlit && !flat && light_object(e, g, mesh, nm, K, back);",
        "    float specular = e->par.specular * ((o->flags & E3D_SATIN) ? 0.65f : 1.f);\n    bool batch = !unlit && !flat && light_object(e, g, mesh, nm, K, back, specular);")
    engine=replace(engine,"light_terms(e, mid, fn, &kd, &ks);","light_terms(e, mid, fn, &kd, &ks, specular);")
    engine=replace(engine,"light_terms(e, g->vpos[mesh->nrm_vert[u]], wn, &kd, &ks);","light_terms(e, g->vpos[mesh->nrm_vert[u]], wn, &kd, &ks, specular);")
    kart=replace(kart,"(col >= 0 ? E3D_UNLIT : 0) | (near ? 0 : E3D_NO_SHADOW));","(col >= 0 ? E3D_UNLIT : E3D_SATIN) | (near ? 0 : E3D_NO_SHADOW));")
    return engine,header,kart

def instrument(s, enabled):
    if enabled:
        s=replace(s,'#include "p4g_papp.h"','#include "p4g_papp.h"\n#include "quality_aa.h"')
    s=replace(s,"        int64_t t3 = papp_time_us();","        int64_t t3 = papp_time_us();\n"+
        ("        quality_aa(px + VX, VW, H, W);\n" if enabled else "")+
        "        int64_t aa_us = "+("papp_time_us() - t3" if enabled else "0")+";")
    s=replace(s,"hud_us, submit_us, tris;","hud_us, submit_us, tris, aa_us;")
    s=replace(s,"accum.hud_us += t4 - t3;","accum.hud_us += t4 - t3 - aa_us;\n            accum.aa_us += aa_us;")
    s=replace(s,"dma_sram_free,psram_free\\n","dma_sram_free,psram_free,mean_aa_us\\n")
    s=replace(s,"%.2f,%lu,%lu,%lu,%lu\\n","%.2f,%lu,%lu,%lu,%lu,%.2f\\n")
    s=replace(s,"(unsigned long)r->psram);","(unsigned long)r->psram,r->aa_us/n);")
    return s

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
    files=[e/"e3d/src/e3d_render.c",e/"e3d/include/e3d.h",game/"kart.c"]
    original=[p.read_text() for p in files]
    material=satin(*original)
    build_source=(game/"build.py").read_text()
    shutil.copyfile(ROOT/"tests/karting/quality_aa.h",game/"quality_aa.h")
    env=dict(os.environ,PAPP_LAUNCHER=str(launcher))
    for variant,label,aa,mat in (("base","BASE",False,False),("aa","AA",True,False),
                                 ("satin","SATIN",False,True),("both","AA + SATIN",True,True)):
        name="spacekarting_quality_"+variant
        for p,data in zip(files,material if mat else original):p.write_text(data)
        s=instrument(source,aa)
        s=s.replace("spacekarting_r5",name).replace("Space Karting R5","Karting "+label)
        (game/"main.c").write_text(s)
        (game/"build.py").write_text(replace(build_source,'"spacekarting"','"'+name+'"'))
        subprocess.run([sys.executable,str(game/"build.py")],env=env,check=True)
        out=e/"build"/name
        dest=ROOT/"build/karting-quality/SDcard/apps"/name
        dest.mkdir(parents=True,exist_ok=True)
        shutil.copy2(out/(name+".papp"),dest)
        shutil.copy2(out/"icon.png",dest)
        print("Built "+name,flush=True)

if __name__=="__main__":main()
