#!/usr/bin/env python3
"""Build the exact-version Store backend embedded in Ortho V5 firmware."""
import argparse
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import hashlib

ENGINE_REV = "208b41b2b46eb959c2e98f264c6b53ae3e537464"
SDK_REV = "ec099bdf9523aa03a29b72deead5ef8f5ae300e2"

def replace_once(path, old, new):
    s = path.read_text()
    if s.count(old) != 1:
        raise RuntimeError(f"Unexpected pinned source {path}: {old}")
    path.write_text(s.replace(old, new, 1))

def verify(root, rev):
    actual = subprocess.check_output(["git", "-C", str(root), "rev-parse", "HEAD"], text=True).strip()
    if actual != rev:
        raise RuntimeError(f"Expected {rev}, got {actual}")

def main():
    p = argparse.ArgumentParser()
    for arg in ("engine", "sdk", "launcher", "out"):
        p.add_argument("--"+arg, required=True, type=Path)
    p.add_argument("--profile",choices=["standard","mid","hd"],default="standard")
    a = p.parse_args()
    engine, sdk, launcher, out = [getattr(a, k).resolve() for k in ("engine", "sdk", "launcher", "out")]
    verify(engine, ENGINE_REV)
    verify(sdk, SDK_REV)
    sys.path.insert(0, str(sdk))
    spec = importlib.util.spec_from_file_location("k60e_recipe", sdk / "build_karting.py")
    recipe = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(recipe)
    out.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, PAPP_LAUNCHER=str(launcher))
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp) / "engine"
        shutil.copytree(engine, work, ignore=shutil.ignore_patterns(".git", "build"))
        game = work / "game/spacekarting"
        assert (game / "version.txt").read_text().strip() == "0.2.1"
        for part in ("include", "src"):
            shutil.rmtree(work / "e3d" / part)
            shutil.copytree(sdk / "sdk/e3d" / part, work / "e3d" / part)
        recipe.rounded(game, 16)
        recipe.lighting(game, 0.58, 0.80)
        recipe.quality(game, True)
        from ortho_kart_resolution import patch
        width,height={"standard":(400,240),"mid":(600,360),"hd":(800,480)}[a.profile]
        patch(game,width,height,replace_once)
        m = game / "main.c"
        assert '.id = "giltal.spacekarting", .name = "Space Karting"' in m.read_text()
        # Isolate experimental records/settings; preserve installed Store data.
        replace_once(m, '#define DATA_DIR "/sd/data/spacekarting"', '#define DATA_DIR "/sd/data/spacekarting_ortho"')
        replace_once(m, 'int main(int argc, char **argv)\n{', 'int main(int argc, char **argv)\n{\n    papp_log("graphics backend: ORTHO SDK 09 (built-in)\\n");')
        replace_once(m, '        int64_t t4 = papp_time_us();', '        if (!g_icon) e3d_text(px, W, W, H, 5, H-9, "ORTHO SDK 09", 0x07E0, 1);\n        int64_t t4 = papp_time_us();')
        subprocess.run([sys.executable, str(game / "build.py")], env=env, check=True)
        result = work / "build/spacekarting/spacekarting.papp"
        suffix="" if a.profile=="standard" else "_"+a.profile
        target = out / ("ortho_store_karting"+suffix+".papp")
        shutil.copy2(result, target)
        assert 0 < target.stat().st_size < 1024 * 1024
        print("Built-in giltal.spacekarting 0.2.1", target.stat().st_size,
              hashlib.sha256(target.read_bytes()).hexdigest(), flush=True)
if __name__ == "__main__":
    main()
