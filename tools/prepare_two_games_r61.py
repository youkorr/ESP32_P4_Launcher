#!/usr/bin/env python3
"""Build matched baseline/optimized PAPPs for three e3d games. Disposable checkout."""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from prepare_spacekarting_r5 import REV, ROOT, replace, region

def run(*args, **kw):
    subprocess.run(args, check=True, **kw)

def adapt(game, g):
    p = game / "main.c"
    s = p.read_text()
    s = replace(s, '#include <sys/stat.h>', '#include <sys/stat.h>\n#include "oge_papp.h"\n#include "oge_game_profile.h"\n#include "ortho_fps_hud.h"')
    s = replace(s, "static papp_sem_t *g_pres_go, *g_pres_done;\nstatic const uint16_t *volatile g_pres_buf;", """static oge_papp g_present;
static const uint16_t *g_last_frame;""")
    s, n = re.subn(r"static int presenter_main\(void \*arg\)\n\{.*?\n\}\n", "", s, count=1, flags=re.S)
    assert n == 1
    s = replace(s, "    papp_sem_take(g_pres_done, PAPP_WAIT_FOREVER);   /* nothing is being presented now */\n", "")
    s = replace(s, "    gm_ctx_t c = { g_surf, W, H, g_pres_buf, gm_click };", """    uint16_t *bg = g_last_frame ? papp_alloc(sizeof(uint16_t)*W*H, PAPP_MEM_LARGE, 64) : NULL;
    if (bg) memcpy(bg, g_last_frame, sizeof(uint16_t)*W*H);
    g_last_frame = NULL;
    gm_ctx_t c = { g_surf, W, H, bg, gm_click };""")
    s = replace(s, "    papp_sem_give(g_pres_done);\n    papp_input_flush();", "    if (bg) papp_free(bg);\n    papp_input_flush();")
    s = region(s, "    papp_surface_cfg_t cfg = { .width = W,", "    e3d_t *e = e3d_create", """    if (oge_papp_open(&g_present, W, H, PAPP_SCALE_FIT_ASPECT))
        g_surf = g_present.surface;
""")
    s = replace(s, "    bool ok = pres && e && b_init();", "    bool ok = g_surf && e && b_init();")
    if g == "gorgewing":
        s = replace(s, """        if (pres) {
            g_pres_buf = NULL;
            papp_sem_give(g_pres_go);
            papp_thread_join(pres, PAPP_WAIT_FOREVER, NULL);
        }
""", "")
        s = replace(s, "        if (e)\n            e3d_destroy(e);\n        return 1;", "        if (e)\n            e3d_destroy(e);\n        oge_papp_close(&g_present);\n        return 1;")
    else:
        s = replace(s, '        papp_log("dustline: out of memory\\n");\n        return 1;', '        papp_log("dustline: out of memory\\n");\n        if (e) e3d_destroy(e);\n        oge_papp_close(&g_present);\n        return 1;')
    s = replace(s, "    int cur = 0, frames = 0", "    oge_profile profile = {0};\n    oge_profile_init(&profile);\n    int64_t measured_us = 0;\n    int frames = 0")
    s = replace(s, "        uint16_t *px = fb[cur];", """        if (!oge_begin(&g_present.target)) break;
        if (g_present.target.stride != W) { oge_cancel(&g_present.target); break; }
        uint16_t *px = g_present.target.pixels;""")
    # Same FPS HUD on both variants; no change to simulation or original settings.
    s = replace(s, """        int64_t t5 = papp_time_us();
        papp_sem_take(g_pres_done, PAPP_WAIT_FOREVER);
        tm_wait = papp_time_us() - t5;
        g_pres_buf = px;
        papp_sem_give(g_pres_go);
        cur ^= 1;""", """        if (!g_icon) ortho_draw_fps(px, W, W, H, (unsigned)fps, fps > 0);
        int64_t t5 = papp_time_us();
        int rc = oge_end(&g_present.target);
        int64_t end = papp_time_us();
        tm_wait = end - t5;
        oge_profile_add(&profile, """ + ("g_state == ST_RACE" if g == "dustline" else "playing") + """,
            e3d_get_stats(e), now,t1,t2,t3,t4,t5,end,rc);
        g_last_frame = rc == 0 ? px : NULL;
        if (""" + ("g_state == ST_RACE" if g == "dustline" else "playing") + """)
            measured_us += end - now;
        if (rc || measured_us >= 60000000) {
            papp_log("R6.1: exit rc=%d measured_us=%ld\\n",rc,(long)measured_us);
            break;
        }""")
    s = replace(s, """    papp_sem_take(g_pres_done, 1000);
    g_pres_buf = NULL;
    papp_sem_give(g_pres_go);
    papp_thread_join(pres, PAPP_WAIT_FOREVER, NULL);
""", "")
    s = replace(s, """    papp_sem_destroy(g_pres_go);
    papp_sem_destroy(g_pres_done);
    papp_free(fb[0]);
    papp_free(fb[1]);
    papp_disp_surface_destroy(g_surf);""", """    oge_papp_close(&g_present);
    papp_log("R6.1: surface closed\\n");""")
    # Persist the profile before any audio join, mesh or surface teardown.
    s = replace(s, "    if (aud) {\n        g_snd_quit = true;", """    oge_profile_save(&profile, "/sd/OGE_VARIANT.csv");
    papp_log("R6.1: profile save attempted; stopping audio\\n");
    if (aud) {
        g_snd_quit = true;""")
    s = replace(s, "    e3d_destroy(e);\n    free_", "    papp_log(\"R6.1: audio cleanup complete; destroying e3d\\n\");\n    e3d_destroy(e);\n    free_")
    for sym in ("g_pres_done","g_pres_go","g_pres_buf","presenter_main","fb[cur]"):
        if sym in s: raise RuntimeError(f"{g}: leftover {sym}")
    return s

def fix_menu(path):
    s = path.read_text()
    s = replace(s, """    uint16_t *px = papp_alloc(sizeof(uint16_t) * (size_t)(c->w * c->h), PAPP_MEM_LARGE | PAPP_MEM_DMA, 64);
    if (!px)
        return -1;
""", "")
    s = replace(s, """            gm_draw(c, px, title, rows, n, sel);
            papp_disp_present_ext(c->surf, px);
            dirty = false;""", """            int stride = 0;
            uint16_t *px = papp_disp_lock(c->surf, &stride);
            if (!px || stride != c->w) {
                papp_log("R6.1: menu lock failed\\n");
                break;
            }
            gm_draw(c, px, title, rows, n, sel);
            if (papp_disp_present(c->surf) != 0) {
                papp_log("R6.1: menu present failed\\n");
                break;
            }
            dirty = false;""")
    s = replace(s, "    papp_free(px);\n    papp_input_flush();", "    papp_input_flush();")
    path.write_text(s)

def optimize(s):
    # Existing SIMD copy already handles alignment and length; all other
    # layouts retain the original memcpy fallback. No new vector encoding.
    s = replace(s, "            memcpy(e->fb + y * e->stride, tl->c + (y - y0) * W, sizeof(uint16_t) * (size_t)W);",
                   "            copy_block(e->fb + y * e->stride, tl->c + (y - y0) * W, sizeof(uint16_t) * (size_t)W);")
    # One immutable fog colour table per frame, shared by both band workers.
    s = replace(s, "    float fog_zk;", "    uint32_t fog_part[33];\n    float fog_zk;")
    s = replace(s, """    uint32_t fc = e->par.fog_rgb565;
    fc = (fc | (fc << 16)) & 0x07E0F81Fu;
    uint32_t fpart[33];                                 /* the fog's share, by factor */
    for (int f = 0; f <= 32; f++)
        fpart[f] = fc * (uint32_t)(32 - f);""", "    const uint32_t *fpart = e->fog_part;")
    s = replace(s, "        uint32_t c = cp[i];\n        c = (c | (c << 16))", """        if (f == 32) continue; /* exact identity */
        if (f == 0) { cp[i] = e->par.fog_rgb565; continue; }
        uint32_t c = cp[i];
        c = (c | (c << 16))""")
    s = replace(s, """    if (e->par.fog_density > 0.f)
        fog_table(e);
    run(e, 1);""", """    if (e->par.fog_density > 0.f) {
        fog_table(e);
        uint32_t fc = e->par.fog_rgb565;
        fc = (fc | (fc << 16)) & 0x07E0F81Fu;
        for (int f = 0; f <= 32; ++f)
            e->fog_part[f] = fc * (uint32_t)(32 - f);
    }
    run(e, 1);""")
    # Test the depth before sqrt; identical visibility and arithmetic.
    s = replace(s, """            float d = sqrtf(ddx * ddx + ddy * ddy) / R;
            int at = (y - tl->y0) * e->w + x;
            if (d >= 1.f || w < tl->z[at])
                continue;""", """            int at = (y - tl->y0) * e->w + x;
            if (w < tl->z[at]) continue;
            float d = sqrtf(ddx * ddx + ddy * ddy) / R;
            if (d >= 1.f) continue;""")
    return s

def host_frame(engine, out):
    src = engine / "e3d/src"
    exe = out.with_suffix(".exe")
    run("gcc", "-O2", "-DE3D_HOST", "-I"+str(engine/"e3d/include"), "-I"+str(src),
        str(ROOT/"tools/e3d_r6_frame_test.c"), str(src/"e3d.c"), str(src/"e3d_render.c"),
        str(src/"e3d_simd_pie.c"), str(src/"e3d_simd_espv.c"), "-lm", "-o", str(exe))
    with out.open("wb") as f: run(str(exe), stdout=f)

def main():
    engine=Path(sys.argv[1]).resolve()
    if subprocess.check_output(["git","-C",str(engine),"rev-parse","HEAD"],text=True).strip()!=REV:
        raise RuntimeError("Unexpected e3d revision")
    if subprocess.check_output(["git","-C",str(engine),"status","--porcelain"],text=True).strip():
        raise RuntimeError("Use a clean disposable checkout")
    env=dict(os.environ,PAPP_LAUNCHER=str(ROOT))
    # R6.1 only rebuilds the two titles with exit issues.
    fix_menu(engine / "game/common/gmenu.h")
    games={}
    for g in ("dustline","gorgewing"):
        game=engine/"game"/g
        for name in ("oge_target.h","oge_papp.h","oge_game_profile.h"):
            shutil.copyfile(ROOT/"apps/common/game_engine"/name,game/name)
        shutil.copyfile(ROOT/"apps/common/v1compat/ortho_fps_hud.h",game/"ortho_fps_hud.h")
        s=(game/"main.c").read_text() if g=="spacekarting" else adapt(game,g)
        b=(game/"build.py").read_text()
        games[g]=(s,b)
    renderer=engine/"e3d/src/e3d_render.c"
    original=renderer.read_text()
    optimized=optimize(original)
    out=engine/"r6_validation"
    out.mkdir()
    host_frame(engine,out/"base.rgb565")
    renderer.write_text(optimized)
    host_frame(engine,out/"opt.rgb565")
    if (out/"base.rgb565").read_bytes() != (out/"opt.rgb565").read_bytes():
        raise RuntimeError("R6 host frame differs from baseline")
    print("R6: host rendered frames and stride canaries byte identical",flush=True)
    for variant,code in (("base",original),("opt",optimized)):
        renderer.write_text(code)
        for g,(s,b) in games.items():
            name=g+"_r61_"+variant
            label={"spacekarting":"Space Karting","dustline":"Dustline","gorgewing":"Gorgewing"}[g]+" R6.1 "+variant.upper()
            game=engine/"game"/g
            if g=="spacekarting":
                s=s.replace("spacekarting_r5",name).replace("Space Karting R5",label)
                b=replace(b,'"spacekarting_r5"','"'+name+'"')
            else:
                s=replace(s,'"giltal.'+g+'"','"youkorr.'+name+'"')
                s=replace(s,'.name = "'+{"dustline":"Dustline","gorgewing":"Gorgewing"}[g]+'"','.name = "'+label+'"')
                s=replace(s,'"/sd/data/'+g+'"','"/sd/data/'+name+'"')
                s=replace(s,'/sd/OGE_VARIANT.csv','/sd/'+name+'.csv')
                b=replace(b,'"'+g+'"','"'+name+'"')
            (game/"main.c").write_text(s)
            (game/"build.py").write_text(b)
            run(sys.executable,str(game/"build.py"),env=env)
    run("git","-C",str(engine),"diff","--check")

if __name__=="__main__":
    main()
