#!/usr/bin/env python3
"""Build R13 UV metal demonstrator and deterministic host previews."""
import os
import struct
import subprocess
import sys
import zlib
from pathlib import Path
from prepare_spacekarting_r5 import ROOT, REV

def icon(path):
    def chunk(t,b):
        return struct.pack(">I",len(b))+t+b+struct.pack(">I",zlib.crc32(t+b)&0xffffffff)
    data=bytearray()
    for y in range(64):
        data.append(0)
        for x in range(64):
            c=(16,25,42)
            if abs(x-32)<max(1,(y-12)//2) and 12<y<52:c=(28,200,232)
            if y>45 and abs(x-32)<10:c=(246,174,42)
            data.extend(c)
    path.write_bytes(b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",64,64,8,2,0,0,0))+chunk(b"IDAT",zlib.compress(data))+chunk(b"IEND",b""))

def main():
    e=Path(sys.argv[1]).resolve()
    assert subprocess.check_output(["git","-C",str(e),"rev-parse","HEAD"],text=True).strip()==REV
    os.environ["PAPP_LAUNCHER"]=str(ROOT)
    sys.path.insert(0,str(e/"examples/papp"))
    import papp_common as p
    from patch_e3d_r13_uv import patch
    patch(e)
    game=ROOT/"apps/experimental/neon_circuit_r13"
    code=game/"main.c"
    inc=e/"e3d/include";src=e/"e3d/src"
    common=ROOT/"apps/common"
    previews=e/"r13_previews";previews.mkdir()
    for width in (400,480):
        subprocess.run(["gcc","-O2","-DE3D_HOST","-DR13_HOST","-DR13_W="+str(width),"-I"+str(inc),"-I"+str(src),str(code),*p.engine_sources(),"-lm","-o","/tmp/r13-host"],check=True)
        subprocess.run(["/tmp/r13-host",str(previews)],check=True)
    sdk=p._sdk()
    assets=e/"r13_assets";assets.mkdir()
    icon(assets/"icon.png");(assets/"version.txt").write_text("0.1.0\n")
    for variant,width,fast in (("400",400,1),("480",480,1),("ref480",480,0)):
        name="neon_r13_"+variant
        out=e/"build"/name
        sdk.build(name,[str(code),*p.engine_sources()],includes=[str(inc),str(src),str(common/"game_engine"),str(common/"v1compat")],
                  libc=True,out_dir=str(out),app_cflags=["-O2","-Wextra","-Wno-unused-parameter","-DR13_W="+str(width),"-DR13_FAST_MAP="+str(fast)],
                  per_file_cflags=p.engine_cflags(),icon_dir=str(assets),version_dir=str(assets))

if __name__=="__main__":
    main()
