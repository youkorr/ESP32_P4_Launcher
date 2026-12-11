#!/usr/bin/env python3
"""Build a single visible Space Karting A/B app with mutually exclusive payloads."""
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
    a = p.parse_args()
    engine, sdk, launcher, out = [getattr(a, k).resolve() for k in ("engine", "sdk", "launcher", "out")]
    verify(engine, ENGINE_REV)
    verify(sdk, SDK_REV)
    sys.path.insert(0, str(sdk))
    spec = importlib.util.spec_from_file_location("k60e_recipe", sdk / "build_karting.py")
    recipe = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(recipe)
    dest = out / "SDcard/apps/spacekarting_ab"
    dest.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, PAPP_LAUNCHER=str(launcher))
    for enabled in (False, True):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp) / "engine"
            shutil.copytree(engine, work, ignore=shutil.ignore_patterns(".git", "build"))
            game = work / "game/spacekarting"
            if enabled:
                for part in ("include", "src"):
                    shutil.rmtree(work / "e3d" / part)
                    shutil.copytree(sdk / "sdk/e3d" / part, work / "e3d" / part)
                recipe.rounded(game, 16)
                recipe.lighting(game, 0.58, 0.80)
                recipe.quality(game, True)
            m = game / "main.c"
            replace_once(m, '.id = "giltal.spacekarting", .name = "Space Karting"', '.id = "mallow.spacekarting.ab", .name = "Space Karting A/B"')
            replace_once(m, '#define DATA_DIR "/sd/data/spacekarting"', '#define DATA_DIR "/sd/data/spacekarting_ab"')
            label = "ORTHO SDK 09" if enabled else "GIL ORIGINAL"
            replace_once(m, 'int main(int argc, char **argv)\n{', 'int main(int argc, char **argv)\n{\n    papp_log("graphics backend: '+label+'\\n");')
            replace_once(m, '        int64_t t4 = papp_time_us();', '        if (!g_icon) e3d_text(px, W, W, H, 5, H-9, "'+label+'", '+('0x07E0' if enabled else '0xFFFF')+', 1);\n        int64_t t4 = papp_time_us();')
            (game / "version.txt").write_text("1.0.0\n")
            replace_once(game / "build.py", 'papp_common.build("spacekarting"', 'papp_common.build("spacekarting_ab"')
            subprocess.run([sys.executable, str(game / "build.py")], env=env, check=True)
            result = work / "build/spacekarting_ab/spacekarting_ab.papp"
            target = dest / ("spacekarting_ab.papp.ortho" if enabled else "spacekarting_ab.papp")
            shutil.copy2(result, target)
            if not enabled:
                shutil.copy2(game / "icon.png", dest / "icon.png")
            shutil.copy2(result.with_suffix(".elf"), out / ("spacekarting_ortho.elf" if enabled else "spacekarting_gil.elf"))
            print(label, hashlib.sha256(target.read_bytes()).hexdigest(), flush=True)
    ref = dest / "spacekarting_ab.papp"
    opt = dest / "spacekarting_ab.papp.ortho"
    assert ref.stat().st_size and opt.stat().st_size and ref.read_bytes() != opt.read_bytes()
    (out / "BUILD_REVISIONS.txt").write_text(f"Gil {ENGINE_REV}\nSDK09 {SDK_REV}\n")
    shutil.copy2(Path(__file__).resolve().parents[1] / "docs/ORTHO_GRAPHICS_CONTROL.md", out)
    print("One visible app, two distinct renderer payloads.")
if __name__ == "__main__":
    main()
