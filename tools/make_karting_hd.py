#!/usr/bin/env python3
"""Karting HD: Gil's Space Karting with its 3D view drawn at twice the size (640x480 in an 800x480
frame) and rounder karts, the HUD unchanged in layout and drawn at twice the size. MODE in the
pause menu picks HD or HD PREP 3: the same picture, triangles over two bands or over three set up
once ahead. A benchmark of the engine at 640x480 as much as a game: its log line every five seconds
says where the frame's time went.

  python3 tools/make_karting_hd.py      -> game/karting_hd, then python3 game/karting_hd/build.py
"""
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC, DST = ROOT / "game/spacekarting", ROOT / "game/karting_hd"


def edit(name, pairs):
    p = DST / name
    s = p.read_text()
    for a, b in pairs:
        n = s.count(a)
        if n != 1:
            raise SystemExit(f"{name}: {n} matches for {a!r}")
        s = s.replace(a, b)
    p.write_text(s)


def main():
    if DST.exists():
        shutil.rmtree(DST)
    shutil.copytree(SRC, DST)
    edit("sk.h", [("#define VR (VX + VW)",
                   "#define VR (VX + VW)\n"
                   "#define HD 2              /* the frame and the 3D view: HD times the layout above */\n"
                   "#define FBW (W * HD)\n#define FBH (H * HD)")])
    edit("main.c", [
        ('.id = "giltal.spacekarting", .name = "Space Karting"', '.id = "youkorr.karting_hd", .name = "Karting HD"'),
        ('#define DATA_DIR "/sd/data/spacekarting"', '#define DATA_DIR "/sd/data/karting_hd"'),
        ("papp_surface_cfg_t cfg = { .width = W, .height = H,", "papp_surface_cfg_t cfg = { .width = FBW, .height = FBH,"),
        ("fb[i] = papp_alloc(sizeof(uint16_t) * W * H,", "fb[i] = papp_alloc(sizeof(uint16_t) * FBW * FBH,"),
        ("e3d_t *e = e3d_create(VW, H, 2);", "e3d_t *e = e3d_create(VW * HD, H * HD, 2);"),
        ("e3d_begin(e, px + VX, W);", "e3d_begin(e, px + VX * HD, FBW);"),
        ("        int x = tp[i].x, y = tp[i].y;", "        int x = tp[i].x / HD, y = tp[i].y / HD;"),
        ("gm_ctx_t c = { g_surf, W, H, g_pres_buf, gm_click };", "gm_ctx_t c = { g_surf, FBW, FBH, g_pres_buf, gm_click };"),
        ("title_logo(px, W, W, H, 38, 5, logo_space,", "title_logo(px, FBW, FBW, FBH, 38 * HD, 5 * HD, logo_space,"),
        ("title_logo(px, W, W, H, 74, 5, logo_karting,", "title_logo(px, FBW, FBW, FBH, 74 * HD, 5 * HD, logo_karting,"),
        ('static const char *const k_modes[] = { "STANDARD", "HIGH FPS" };',
         'static const char *const k_modes[] = { "HD", "HD PREP 3" };'),
        
        ("        if (now - log_t >= 5000000) {\n            const e3d_stats *st = e3d_get_stats(e);",
         "        if (now - log_t >= 5000000) {\n            const e3d_stats *st = e3d_get_stats(e);\n"
         "            papp_log(\"karting_hd: mode %s, 3D %dx%d, writing out %.1f ms, tile buffers in PSRAM %d, internal RAM free %u KB (DMA %u KB)\\n\",\n"
         "                     k_modes[g_quality], VW * HD, H * HD, st->t_copy_us / 1000.0, st->tile_bufs_psram,\n"
         "                     (unsigned)(papp_mem_free_size(PAPP_MEM_FAST) / 1024),\n"
         "                     (unsigned)(papp_mem_free_size(PAPP_MEM_FAST | PAPP_MEM_DMA) / 1024));\n"
         "            papp_log(\"karting_hd: dither %s, SIMD pixels %lu, constant-colour pixels %lu\\n\", g_dither ? \"on\" : \"off\", "
         "(unsigned long)st->simd_pixels, (unsigned long)st->constant_pixels);\n"
         "            papp_log(\"karting_hd: bands of %d rows; triangles set up ahead %lu, used %lu times\\n\", e3d_tile_height(), "
         "(unsigned long)st->prepared_tris, (unsigned long)st->prepared_uses);\n"
         "            papp_log(\"karting_hd: smooth triangles: %lu triangle-band pairs, %lu rows, %lu pixels; "
         "preparing %.1f Mcycles, rows %.1f Mcycles\\n\", (unsigned long)st->prof_calls, (unsigned long)st->prof_rows, "
         "(unsigned long)st->prof_px, st->cyc_setup / 1e6, st->cyc_rows / 1e6);\n"
         "            papp_log(\"karting_hd: raster on both cores: background %.1f, triangles %.1f, writing out %.1f ms; "
         "geometry on both: objects %.1f (shadows %.1f, transform %.1f, light %.1f) ms; primitive chunks %d, %d in SRAM; "
         "HUD: boxes %.1f, shading %.1f, text %.1f ms\\n\", st->t_bg_us / 1000.0, st->t_tris_us / 1000.0, st->t_copy_us / 1000.0, "
         "st->t_geo_work_us / 1000.0, st->t_geo_shadow_us / 1000.0, st->t_geo_xform_us / 1000.0, st->t_geo_light_us / 1000.0, "
         "st->prim_chunks, st->prim_chunks_sram, hud_t_fill / 1000.0, hud_t_shade / 1000.0, hud_t_text / 1000.0);"),
        ("""    e3d_set_quality(e, g_quality ? E3D_QUALITY_FAST : E3D_QUALITY_STANDARD);
    e3d_params_get(e)->dither = g_dither;
    g_view_d = g_quality ? 330.f : 440.f;""",
         """    /* HD sets up ahead every triangle over 2 bands or more; HD PREP 3 only those over 3 or more,
       as before. Both draw the same pixels: what differs is where the setup time goes. */
    e3d_set_render_scale(e, 100);
    {
        e3d_params *par = e3d_params_get(e);
        par->prepare_bands = g_quality == 1 ? 3 : 2;
        par->profile = true;
    }
    e3d_params_get(e)->dither = g_dither;
    g_view_d = 440.f;"""),
    ])
    edit("main.c", [
        ("        int64_t t3 = papp_time_us();", "        int64_t t3 = papp_time_us();\n        hud_t_fill = hud_t_shade = hud_t_text = 0;"),
        ("#include \"sk.h\"", "#include \"sk.h\"\nextern int64_t hud_t_fill, hud_t_shade, hud_t_text;   /* HUD time, last 5 s frame */"),
    ])
    edit("render.c", [
        ("static uint16_t s_col[VW];", "static uint16_t s_col[VW * HD];"),
        ("static uint16_t s_sky[H], s_mesa_c[H];", "static uint16_t s_sky[H * HD], s_mesa_c[H * HD];"),
        ("s_horizon = (int)(H * 0.5f - FOCAL * tanf(", "s_horizon = (int)(H * HD * 0.5f - FOCAL * HD * tanf("),
        ("    for (int y = 0; y < H; y++) {\n        float u", "    for (int y = 0; y < H * HD; y++) {\n        float u"),
        ("/ 22.f, 0, 1)", "/ (22.f * HD), 0, 1)"),
        ("    for (int x = 0; x < VW; x++) {\n        float a = heading_deg + atanf(((float)x + 0.5f - VW * 0.5f) / FOCAL) * DEG;",
         "    for (int x = 0; x < VW * HD; x++) {\n        float a = heading_deg + atanf(((float)x + 0.5f - VW * HD * 0.5f) / (FOCAL * HD)) * DEG;"),
        ("if (up > 20) {", "if (up > 20 * HD) {"),
        ("row[x] = s_far[s_col[x]] >= up ? mc : sky;", "row[x] = HD * s_far[s_col[x]] >= up ? mc : sky;"),
        ("    e3d_set_focal(e, FOCAL);", "    e3d_set_focal(e, FOCAL * HD);"),
        # Codex's exact speed-ups (precomputed setup, constant spans, table fog): pixel-identical
        ("    par->fog_keep_bg = true;", "    par->fog_keep_bg = true;\n    par->precompute_setup = true;\n"
         "    par->constant_spans = true;\n    par->fast_fog = true;"),
    ])
    edit("hud.c", [
        ("void text_at(uint16_t *px, int x, int y, const char *s, uint16_t col, int scale)\n{",
         "int64_t hud_t_fill, hud_t_shade, hud_t_text;\n"
         "void text_at(uint16_t *px, int x, int y, const char *s, uint16_t col, int scale)\n{\n    int64_t t0 = papp_time_us();"),
        ("    e3d_text(px, W, W, H, x + 1, y + 1, s, 0x0000, scale);\n    e3d_text(px, W, W, H, x, y, s, col, scale);",
         "    e3d_text_fast(px, FBW, FBW, FBH, HD * x + HD, HD * y + HD, s, 0x0000, HD * scale);\n"
         "    e3d_text_fast(px, FBW, FBW, FBH, HD * x, HD * y, s, col, HD * scale);\n    hud_t_text += papp_time_us() - t0;"),
        ("""void fill(uint16_t *px, int x, int y, int w, int h, uint16_t col)
{""", """void fill(uint16_t *px, int x, int y, int w, int h, uint16_t col)
{
    int64_t t0 = papp_time_us();"""),
        ("""            r[i] = col;
    }
}""", """            r[i] = col;
    }
    hud_t_fill += papp_time_us() - t0;
}"""),
        ("""    int x1 = x + w, y1 = y + h;
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x1 > W)
        x1 = W;
    if (y1 > H)
        y1 = H;
    uint32_t c2""", """    x *= HD;
    y *= HD;
    int x1 = x + w * HD, y1 = y + h * HD;
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x1 > FBW)
        x1 = FBW;
    if (y1 > FBH)
        y1 = FBH;
    uint32_t c2"""),
        ("        uint16_t *r = px + j * W;", "        uint16_t *r = px + j * FBW;"),
        ("""    if (keep >= 8)
        return;
    if (x0 < 0)""", """    if (keep >= 8)
        return;
    int64_t t0 = papp_time_us();
    x0 *= HD;
    y0 *= HD;
    x1 *= HD;
    y1 *= HD;
    if (x0 < 0)"""),
        ("""    if (x1 > W)
        x1 = W;
    if (y1 > H)
        y1 = H;
    for (int y = y0; y < y1; y++) {
        uint16_t *r = px + y * W;""", """    if (x1 > FBW)
        x1 = FBW;
    if (y1 > FBH)
        y1 = FBH;
    for (int y = y0; y < y1; y++) {
        uint16_t *r = px + y * FBW;"""),
        ("""        if (x < x1)
            r[x] = (uint16_t)shade2(r[x], keep);
    }
}""", """        if (x < x1)
            r[x] = (uint16_t)shade2(r[x], keep);
    }
    hud_t_shade += papp_time_us() - t0;
}"""),
    ])
    # rounder karts close up: the tub, the pods and the nozzle, the helmet
    edit("gfx.c", [("#define RMAX_K 10", "#define RMAX_K 24"),
                   ("    float sec[RMAX_S * RMAX_K][2];\n    uint32_t rgb[RMAX_S * RMAX_K];",
                    "    static float sec[RMAX_S * RMAX_K][2];   /* meshes are built once, never in the loop */\n"
                    "    static uint32_t rgb[RMAX_S * RMAX_K];")])
    # three meshes a kart: 0 the round one, 1 Gil's far boxes, 2 Gil's own near one. The round one
    # only where a kart is big on the screen (each costs 1024 triangles against 394, and its
    # shadow as many again): the player's kart and a rival right beside it
    edit("kart.c", [
        ("static e3d_mesh *m_kart[MAX_KARTS][2]", "static e3d_mesh *m_kart[MAX_KARTS][3]"),
        ("static e3d_mesh *make_kart(const driver_def_t *d, bool far)", "static e3d_mesh *make_kart(const driver_def_t *d, int lod)"),
        ("    if (far) {", "    if (lod == 1) {"),
        ("b_round(xs, rs, yc, 6, 8, 0.6f, d->body", "b_round(xs, rs, yc, 6, lod ? 8 : 24, 0.6f, d->body"),
        ("b_round(xs, rs, yc, 3, 6, 1.f, d->dark,", "b_round(xs, rs, yc, 3, lod ? 6 : 16, 1.f, d->dark,"),
        ("b_round(xs, rs, yc, 2, 6, 1.f, 0x505458", "b_round(xs, rs, yc, 2, lod ? 6 : 12, 1.f, 0x505458"),
        ("0.3f, 8, 5, d->helmet", "0.3f, lod ? 8 : 12, lod ? 5 : 7, d->helmet"),
        ("            if (!(m_kart[i][l] = make_kart(&k_drivers[i], l != 0)))", "            if (!(m_kart[i][l] = make_kart(&k_drivers[i], l)))"),
        ("""        draw_obj(e, m_kart[k->kind][near ? 0 : 1], &m, col,""",
         """        float sx, sy, dep;
        int lod = !near ? 1 : render_project(o, &sx, &sy, &dep) && dep < 30.f ? 0 : 2;
        draw_obj(e, m_kart[k->kind][lod], &m, col,"""),
    ])
    p = DST / "kart.c"
    t = p.read_text()
    if t.count("l < 2; l++") != 2:
        raise SystemExit("kart.c: expected two LOD loops")
    p.write_text(t.replace("l < 2; l++", "l < 3; l++"))
    edit("build.py", [('"""Space Karting PAPP:  python game/spacekarting/build.py -> build/spacekarting/spacekarting.papp"""',
                       '"""Karting HD PAPP:  python game/karting_hd/build.py -> build/karting_hd/karting_hd.papp"""'),
                      ('papp_common.build("spacekarting", HERE, SOURCES)', 'papp_common.build("karting_hd", HERE, SOURCES)'),
                      ("import papp_common  # noqa: E402",
                       "import papp_common  # noqa: E402\n\n"
                       "# bands of 8 rows instead of 16: at 640 wide a band's colour, depth and stencil take\n"
                       "# 37 KB of internal RAM instead of 73. Measured on the board, the cost of a pixel did\n"
                       "# not change; what the freed RAM buys is more of the triangle lists kept internal\n"
                       "_flags = papp_common.engine_cflags\n"
                       "def _engine_cflags():\n"
                       "    f = _flags()\n"
                       "    f.setdefault(os.path.join(papp_common.ENGINE, 'src', 'e3d_render.c'), []).append('-DTILE_H=8')\n"
                       "    return f\n"
                       "papp_common.engine_cflags = _engine_cflags")])
    # the race HUD: side bars at the layout's size, copied doubled only where they changed
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from karting_hd_hud import hud_bars
    hud_bars(DST)
    (DST / "version.txt").write_text("0.9.1\n")
    print(DST)


if __name__ == "__main__":
    main()
