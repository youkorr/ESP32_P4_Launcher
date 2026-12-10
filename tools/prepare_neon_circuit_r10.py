#!/usr/bin/env python3
"""Build original R9 quality demonstrator with pinned e3d and PAPP SDK."""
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
    game=ROOT/"apps/experimental/neon_circuit_r10"
    code=game/"main.c"
    inc=e/"e3d/include";src=e/"e3d/src"
    common=ROOT/"apps/common"
    for width in (400,480):
        subprocess.run(["gcc","-O2","-DE3D_HOST","-DR9_HOST","-DR10_W="+str(width),"-I"+str(inc),"-I"+str(src),str(code),*p.engine_sources(),"-lm","-o","/tmp/r10-host"],check=True)
        subprocess.run(["/tmp/r10-host"],check=True)
    sdk=p._sdk()
    assets=e/"r10_assets";assets.mkdir()
    icon(assets/"icon.png");(assets/"version.txt").write_text("0.1.0\n")
    for v,width in (("classic",400),("texture",400),("480",480)):
        name="neon_r10_"+v
        out=e/"build"/name
        sdk.build(name,[str(code),*p.engine_sources()],includes=[str(inc),str(src),str(common/"game_engine"),str(common/"v1compat")],
                  libc=True,out_dir=str(out),app_cflags=["-O2","-Wextra","-Wno-unused-parameter","-DR9_HD="+("0" if v=="classic" else "1"),"-DR10_W="+str(width)],
                  per_file_cflags=p.engine_cflags(),icon_dir=str(assets),version_dir=str(assets))

if __name__=="__main__":
    main()
