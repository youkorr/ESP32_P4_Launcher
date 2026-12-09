#!/usr/bin/env python3
"""Build original and R4 common-interface Space Karting from pinned upstream.
Only modify a disposable engine checkout. Keep simulation, networking and
renderer unchanged, so the first experiment isolates presentation."""
import argparse
import os
import shutil
from pathlib import Path
import subprocess
import sys

REV = "208b41b2b46eb959c2e98f264c6b53ae3e537464"
ROOT = Path(__file__).resolve().parents[1]


def replace(s, old, new):
    if s.count(old) != 1:
        raise RuntimeError(f"Unexpected source anchor: {old[:120]}")
    return s.replace(old, new, 1)


def region(s, start, end, new):
    a = s.index(start)
    b = s.index(end, a)
    return s[:a] + new + s[b:]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("engine", type=Path)
    args = parser.parse_args()
    engine = args.engine.resolve()
    if subprocess.check_output(["git", "-C", str(engine), "rev-parse", "HEAD"], text=True).strip() != REV:
        raise RuntimeError("Unexpected e3d revision")
    if subprocess.check_output(["git", "-C", str(engine), "status", "--porcelain", "--untracked-files=no"], text=True).strip():
        raise RuntimeError("Use a clean disposable e3d checkout")
    env = dict(os.environ, PAPP_LAUNCHER=str(ROOT))
    game = engine / "game/spacekarting"
    subprocess.run([sys.executable, str(game / "build.py")], env=env, check=True)
    path = game / "main.c"
    s = path.read_text(encoding="utf-8")
    shutil.copyfile(ROOT / "apps/common/v1compat/ortho_fps_hud.h", game / "ortho_fps_hud.h")
    for name in ("oge_target.h", "oge_papp.h"):
        shutil.copyfile(ROOT / "apps/common/game_engine" / name, game / name)
    s = replace(s, "#include <sys/stat.h>", '#include <sys/stat.h>\n#include "ortho_fps_hud.h"\n#include "oge_papp.h"')
    s = replace(s, "static bool g_invert, g_show_fps;", "static bool g_invert, g_show_fps = true;")
    # New saved key: older fps=0 settings no longer hide the new HUD by default.
    s = replace(s, r"fps=%d\n", r"fpshud=%d\n")
    s = replace(s, '!strcmp(key, "fps")', '!strcmp(key, "fpshud")')
    s = s.replace("g_hud.show_fps = g_show_fps;", "g_hud.show_fps = false;")
    s = replace(s, '.id = "giltal.spacekarting", .name = "Space Karting"', '.id = "youkorr.spacekarting_r4", .name = "Space Karting R4"')
    s = replace(s, '#define DATA_DIR "/sd/data/spacekarting"', '#define DATA_DIR "/sd/data/spacekarting_r4"')
    # No app-owned framebuffers or presenter thread. The two compositor
    # surfaces already provide ownership transfer and async presentation.
    s = region(s, "static papp_sem_t *g_pres_go, *g_pres_done;", "static void gm_click", """static const uint16_t *g_last_frame;

""")
    # Menu draws multiple presents; snapshot once before either surface is
    # reused. Snapshot is never modified while gm_menu reads it. It is not
    # DMA input, so normal PSRAM is sufficient. No snapshot in race loop.
    s = replace(s, """    papp_sem_take(g_pres_done, PAPP_WAIT_FOREVER);
    audio_engine(0, 0, 0);
    gm_ctx_t c = { g_surf, W, H, g_pres_buf, gm_click };
    int r = gm_menu(&c, title, rows, n, 0);
    papp_sem_give(g_pres_done);""", """    audio_engine(0, 0, 0);
    uint16_t *bg = g_last_frame ? papp_alloc(sizeof(uint16_t) * W * H, PAPP_MEM_LARGE, 64) : NULL;
    if (bg) memcpy(bg, g_last_frame, sizeof(uint16_t) * W * H);
    g_last_frame = NULL;
    gm_ctx_t c = { g_surf, W, H, bg, gm_click };
    int r = gm_menu(&c, title, rows, n, 0);
    if (bg) papp_free(bg);""")
    s = replace(s, "static papp_surface_t *g_surf;", "static papp_surface_t *g_surf;\nstatic oge_papp g_present;")
    s = region(s, "    papp_surface_cfg_t cfg = { .width = W,", "    uint16_t *fb[2];", """    if (oge_papp_open(&g_present, W, H, PAPP_SCALE_FIT_ASPECT))
        g_surf = g_present.surface;
""")
    s = region(s, "    uint16_t *fb[2];", "    e3d_t *e = e3d_create", "")
    s = replace(s, "    bool ok = pres && e;", "    bool ok = g_surf && e;")
    s = replace(s, """        if (pres) {
            g_pres_buf = NULL;
            papp_sem_give(g_pres_go);
            papp_thread_join(pres, PAPP_WAIT_FOREVER, NULL);
        }
""", "")
    s = replace(s, """        if (e)
            e3d_destroy(e);
        return 1;""", """        if (e)
            e3d_destroy(e);
        oge_papp_close(&g_present);
        return 1;""")
    s = replace(s, "    int cur = 0, frames = 0;", """    int frames = 0;
    uint32_t direct_frames = 0, direct_errors = 0, hud_frames = 0;
    unsigned hud_fps = 0;
    bool hud_valid = false;
    int64_t hud_start = 0;
    int64_t direct_present_us = 0, direct_max_us = 0;
    int64_t direct_log = papp_time_us();
    papp_log("spacekarting_r4: direct RGB565 compositor surfaces, 400x240, two buffers\\n");""")
    s = replace(s, "        uint16_t *px = fb[cur];", """        if (!oge_begin(&g_present.target)) break;
        int stride = g_present.target.stride;
        uint16_t *px = g_present.target.pixels;
        if (stride != W) {
            papp_log("spacekarting_r4: unexpected surface stride %d\\n", stride);
            break;
        }""")
    s = replace(s, """        papp_sem_take(g_pres_done, PAPP_WAIT_FOREVER);
        g_pres_buf = px;
        papp_sem_give(g_pres_go);
        cur ^= 1;""", """        if (g_show_fps && !g_icon) ortho_draw_fps(px, W, W, H, hud_fps, hud_valid);
        int64_t p0 = papp_time_us();
        int pr = oge_end(&g_present.target);
        int64_t p1 = papp_time_us();
        int64_t cost = p1 - p0;
        direct_present_us += cost;
        if (cost > direct_max_us) direct_max_us = cost;
        if (pr == 0) {
            g_last_frame = px;
            ++direct_frames;
            if (!hud_start) hud_start = p1;
            else ++hud_frames;
            if (p1 - hud_start >= 1000000) {
                hud_fps = (unsigned)((uint64_t)hud_frames * 1000000u / (uint64_t)(p1 - hud_start));
                hud_valid = true;
                hud_frames = 0;
                hud_start = p1;
            }
        } else {
            g_last_frame = NULL;
            ++direct_errors;
        }
        if (p1 - direct_log >= 5000000) {
            unsigned n = direct_frames + direct_errors;
            papp_log("spacekarting_r4: accepted_fps %.2f errors %lu present_avg_us %ld present_max_us %ld\\n",
                     (double)direct_frames * 1000000.0 / (double)(p1 - direct_log),
                     (unsigned long)direct_errors,
                     (long)(n ? direct_present_us / n : 0), (long)direct_max_us);
            direct_frames = direct_errors = 0;
            direct_present_us = direct_max_us = 0;
            direct_log = p1;
        }
        if (pr != 0) break;""")
    s = replace(s, """    papp_sem_take(g_pres_done, 1000);
    g_pres_buf = NULL;
    papp_sem_give(g_pres_go);
    papp_thread_join(pres, PAPP_WAIT_FOREVER, NULL);
""", "")
    s = replace(s, """    papp_sem_destroy(g_pres_go);
    papp_sem_destroy(g_pres_done);
    papp_free(fb[0]);
    papp_free(fb[1]);
""", "")
    s = replace(s, "    papp_disp_surface_destroy(g_surf);", "    oge_papp_close(&g_present);")
    for symbol in ("g_pres_done", "g_pres_go", "g_pres_buf", "presenter_main", "fb[cur]"):
        if symbol in s:
            raise RuntimeError(f"Unremoved presenter symbol: {symbol}")
    path.write_text(s, encoding="utf-8")
    build = game / "build.py"
    build.write_text(replace(build.read_text(encoding="utf-8"),
                             'papp_common.build("spacekarting", HERE, SOURCES)',
                             'papp_common.build("spacekarting_r4", HERE, SOURCES)'),
                     encoding="utf-8")
    subprocess.run([sys.executable, str(build)], env=env, check=True)
    subprocess.run(["git", "-C", str(engine), "diff", "--check"], check=True)


if __name__ == "__main__":
    main()
