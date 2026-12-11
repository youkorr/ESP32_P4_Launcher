"""Check both packed manifests match the existing V6 paired backend contract."""
import pathlib, struct, sys
root = pathlib.Path(sys.argv[1])
def manifest(p):
    data = p.read_bytes()
    h = struct.unpack_from("<IHHIIIIIIIIIIII8x", data)
    assert h[2] == 64
    offset = 64 + h[9]
    magic, sdk, ident, name, ver = struct.unpack_from("<II32s32s16s", data, offset)
    assert magic == 0x464e414d
    return data, (ident.split(b"\0")[0], ver.split(b"\0")[0])
a, ma = manifest(root/"doom.papp")
b, mb = manifest(root/"doom.papp.ortho")
assert ma == mb == (b"game.doom", b"1.0.2"), (ma, mb)
assert a != b
print("Game Graphics paired manifests valid:", ma, len(a), len(b))
