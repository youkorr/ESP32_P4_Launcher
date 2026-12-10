#!/usr/bin/env python3
from pathlib import Path
import sys
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "papp-sdk/tools"))
import papp_build
pie = str(HERE / "simd_pie.c")
espv = str(HERE / "simd_espv.c")
papp_build.build("game_render_bench_r5", [str(HERE / "main.c"), pie, espv], libc=True,
    includes=[str(ROOT / "apps/common/game_engine")], app_cflags=["-O2"],
    per_file_cflags={pie: ["-march=rv32imafc_zicsr_zifencei_xesppie"],
                    espv: ["-march=rv32imafc_zicsr_zifencei_xespv"]})
