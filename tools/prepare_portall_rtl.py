#!/usr/bin/env python3
"""Build a read-only HCI patch table from the exact Portall source revision."""
import importlib.util
from pathlib import Path
from urllib.request import urlopen
import hashlib

ROOT = Path(__file__).resolve().parents[1]
PIN = "984875d736d05520939db851ec3ad5da73e5d021"
BASE = f"https://raw.githubusercontent.com/youkorr/esphome_esp-video/{PIN}/"
work = ROOT / "build" / "ortho_rtl"
work.mkdir(parents=True, exist_ok=True)
def get(path):
    data = urlopen(BASE + path, timeout=60).read()
    target = work / Path(path).name
    target.write_bytes(data)
    print(path, len(data), hashlib.sha256(data).hexdigest())
    return target
parser = get("tools/rtlfw.py")
spec = importlib.util.spec_from_file_location("rtlfw", parser)
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
prefix = "components/portall_bt/firmware/"
fw = get(prefix + "rtl8761bu_fw.bin")
cfg = get(prefix + "rtl8761bu_config.bin")
get(prefix + "LICENCE.rtlwifi_firmware.txt")
get(prefix + "README.md")
patches, version, lmp, project = mod.images(fw.read_bytes(), cfg.read_bytes())
assert lmp == 0x8761 and project == 14 and version == 0xdfc6d922
assert patches and all(0 <= rom <= 255 and len(data) > 4 for rom, data in patches.items())
lines = ["/* Generated from Portall at " + PIN + "; retain Realtek licence. */",
         "typedef struct { unsigned rom; const uint8_t *data; size_t size; } ortho_rtl_image_t;"]
for rom, data in sorted(patches.items()):
    print("RTL8761BU ROM", rom, "bytes", len(data))
    lines += [f"static const uint8_t ortho_rtl_rom_{rom}[] = {{"] + [
        ",".join(f"0x{x:02x}" for x in data[i:i+24]) + "," for i in range(0,len(data),24)
    ] + ["};"]
lines += ["static const ortho_rtl_image_t ortho_rtl_images[] = {"] + [
    f"{{{rom}, ortho_rtl_rom_{rom}, sizeof(ortho_rtl_rom_{rom})}}," for rom in sorted(patches)
] + ["};"]
(ROOT / "components/lx_loader/ortho_rtl8761bu_generated.h").write_text("\n".join(lines)+"\n")
