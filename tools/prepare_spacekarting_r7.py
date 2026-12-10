#!/usr/bin/env python3
"""R7: reproducible Space Karting A/B, plus playable optimized app."""
import os
import subprocess
import sys
from pathlib import Path
from prepare_spacekarting_r5 import REV, ROOT, replace
from prepare_three_games_r6 import optimize, host_frame

def run(*a, **kw):
    subprocess.run(a, check=True, **kw)

def raster_fast(s):
    # A monotonic fixed-point channel whose quantized endpoints match
    # cannot cross an RGB565 quantization boundary inside the span.
    # No depth approximation, no changes to coverage or color interpolation.
    s = replace(s, """        if (mode == M_FLOOR) {
            uint8_t *sb = tl->s + row0 + xs;""", """        const uint16_t first = pack565(cr, cg, cb);
        const uint16_t last = pack565(cr + sr * (n - 1), cg + sg * (n - 1), cb + sb2 * (n - 1));
        if (first == last && mode != M_FLOOR) {
            for (int i = 0; i < n; i++, w += dw)
                if (w > zb[i]) {
                    zb[i] = w;
                    fb[i] = first;
                }
            continue;
        }
        if (mode == M_FLOOR) {
            uint8_t *sb = tl->s + row0 + xs;
            if (first == last) {
                for (int i = 0; i < n; i++, w += dw) {
                    zb[i] = w;
                    sb[i] = 1;
                    fb[i] = first;
                }
                continue;
            }""")
    # Skip four fully occluded pixels at once. All depth comparisons
    # are exact; a mixed block uses the original per-pixel rule.
    s = replace(s, """            for (int i = 0; i < n; i++, w += dw, cr += sr, cg += sg, cb += sb2)
                if (w > zb[i]) {
                    zb[i] = w;
                    fb[i] = pack565(cr, cg, cb);
                }""", """            int i = 0;
            for (; i + 4 <= n; i += 4) {
                int32_t w1 = w + dw, w2 = w1 + dw, w3 = w2 + dw;
                if (w <= zb[i] && w1 <= zb[i+1] && w2 <= zb[i+2] && w3 <= zb[i+3]) {
                    w = w3 + dw; cr += 4 * sr; cg += 4 * sg; cb += 4 * sb2;
                    continue;
                }
                for (int k = 0; k < 4; ++k, w += dw, cr += sr, cg += sg, cb += sb2)
                    if (w > zb[i+k]) {
                        zb[i+k] = w;
                        fb[i+k] = pack565(cr, cg, cb);
                    }
            }
            for (; i < n; i++, w += dw, cr += sr, cg += sg, cb += sb2)
                if (w > zb[i]) {
                    zb[i] = w;
                    fb[i] = pack565(cr, cg, cb);
                }""")
    return s

def benchmark(s):
    # Identical logical time per frame, identical race seed and settings.
    # Real wall times still measured by the existing profiler.
    s=replace(s,"    papp_random(&seed, sizeof(seed));","    seed = 0x3271a9b5u;")
    s=replace(s,"    srand((unsigned)papp_time_us());", """    srand(0x3271a9b5u);
    g_auto = g_race_now = true;
    g_track = 0; g_driver = 0; g_rivals = 3; g_laps = 5; g_level = 1;
    g_show_fps = true;
    nosound = false;
    g_host_need = 0; g_join_auto = false; g_icon = false; secs = 0;""")
    s=replace(s,"    int frames = 0;\n    uint32_t direct_frames","    unsigned bench_frames = 0;\n    int frames = 0;\n    uint32_t direct_frames")
    s=replace(s,"        if (dt > 0.1f)\n            dt = 0.1f;", "        dt = 2.f * TICK_DT; /* two physics ticks per rendered frame */")
    s=replace(s,"        input_t in = read_input(g_surf);","        input_t in = {0}; /* same workload; system exit still honored */")
    s=replace(s,"        if (pr != 0) break;", "        if (pr != 0 || (racing && ++bench_frames >= 2400)) break;")
    # Avoid real race record persistence in benchmark.
    s=replace(s,"            check_records();","            /* benchmark: do not update records */")
    return s

def main():
    e=Path(sys.argv[1]).resolve()
    env=dict(os.environ,PAPP_LAUNCHER=str(ROOT))
    run(sys.executable,str(ROOT/"tools/prepare_spacekarting_r5.py"),str(e))
    game=e/"game/spacekarting"
    main=game/"main.c"
    build=game/"build.py"
    source=main.read_text()
    b=build.read_text()
    renderer=e/"e3d/src/e3d_render.c"
    base=optimize(renderer.read_text())
    fast=raster_fast(base)
    out=e/"r7_validation";out.mkdir()
    renderer.write_text(base)
    host_frame(e,out/"base.rgb565")
    renderer.write_text(fast)
    host_frame(e,out/"fast.rgb565")
    if (out/"base.rgb565").read_bytes() != (out/"fast.rgb565").read_bytes():
        raise RuntimeError("R7 pixel regression")
    print("R7: host frames identical",flush=True)
    for v,code,auto in (("base",base,True),("fast",fast,True),("play",fast,False)):
        name="spacekarting_r7_"+v
        s=benchmark(source) if auto else source
        s=s.replace("spacekarting_r5",name).replace("Space Karting R5","Space Karting R7 "+v.upper())
        main.write_text(s)
        build.write_text(replace(b,'"spacekarting_r5"','"'+name+'"'))
        renderer.write_text(code)
        run(sys.executable,str(build),env=env)
    run("git","-C",str(e),"diff","--check")

if __name__=="__main__":
    main()
