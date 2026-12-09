#!/usr/bin/env python3
"""R3 cache A/B: one changed variable, retain 64-byte cache lines."""
import argparse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument("cache", type=int, choices=[128, 256])
a = p.parse_args()
board = ROOT / "boards/waveshare_p4_7b/sdkconfig.board"
common = ROOT / "launcher/sdkconfig.defaults"
for path in (board, common):
    if any(line.startswith("CONFIG_CACHE_L2_CACHE_") for line in path.read_text().splitlines()):
        raise RuntimeError(f"Existing cache override in {path}")
with board.open("a") as out:
    out.write(f"\nCONFIG_CACHE_L2_CACHE_{a.cache}KB=y\nCONFIG_CACHE_L2_CACHE_LINE_64B=y\n")
version = ROOT / "components/lx_common/include/lx_common.h"
old = '#define LX_LAUNCHER_VERSION  "0.42.0-ortho-render-r1-7b-3fb"'
s = version.read_text()
if s.count(old) != 1:
    raise RuntimeError("Unexpected R1 version")
version.write_text(s.replace(old, f'#define LX_LAUNCHER_VERSION  "0.42.0-ortho-render-r3-l2-{a.cache}k"'))
