#!/usr/bin/env python3
from pathlib import Path
import sys
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "papp-sdk/tools"))
import papp_build
papp_build.build("game_render_bench", [str(HERE / "main.c")], libc=True,
    includes=[str(ROOT / "apps/common/game_engine"), str(ROOT / "apps/common/v1compat")],
    app_cflags=["-O2"])
