# Neon Circuit R13 — experimental metal UV and backdrop lookup A/B
Original experimental fork only. No changes to main, upstream e3d, or firmware. Install SDcard/apps and run the three applications separately. Each runs 1800 scripted frames and exits. CSV files: /sd/neon_r13_400.csv, /sd/neon_r13_480.csv, /sd/neon_r13_ref480.csv. Both 480 builds use identical geometry, camera and materials; REF computes atlas address from the R12-style ray record, UV 480 uses a prepacked equivalent record. Host checks RGB565 equality over 11 scroll phases at both resolutions. Same 4 bytes per pixel, fewer arithmetic operations; no claimed PSRAM bandwidth reduction or measured speedup yet.

Ship 488 triangles: 144 hull, 64 elongated canopy, 256 stepped nacelles, 24 cannon. Original UV mode generated as a narrowly scoped patch against pinned e3d commit 208b41b2b46eb959c2e98f264c6b53ae3e537464. Dominant-axis local planar UV, perspective-correct interpolation of u/depth and v/depth, depth-tested nearest sampling from original 64x64 metal atlas, Gouraud-derived luminance. Uses the existing primitive RGB fields in an opt-in mode, keeps the 36-byte primitive layout. Canopy and dark caps retain original shading. Near/guardband-clipped triangles fall back to Gouraud; not a general mesh UV API, no bilinear/mip filtering on ship yet, no PBR or glass transparency. Other objects remain unchanged. Host compares textured and untextured identical frame and requires >=100 changed pixels, plus mesh, matrix and stride tests. Camera and corridor geometry from R12 retained; warm baked deck lighting intensified; curve and true dynamic lighting deferred. Host PPM previews are not hardware captures.

Technical references (ideas only, no external code or assets imported):
- https://valvedev.info/archives/abrash/chap68.html — Michael Abrash, Quake surface caching / prelit textures.
- https://gabrielgambetta.com/computer-graphics-from-scratch/14-textures.html — perspective-correct texture coordinates.
- https://github.com/0015/a3d — embedded tiled renderer with texture and mip support; useful future comparison.
- https://github.com/avsavushkiny/Savushkin-Jet — embedded textured software renderer, interlaced demo FPS not directly comparable.

Hardware FPS, quality, memory usage and performance effect of lookup remain unverified. Keep R12 and R11.1 as references. No project branding or sending to Gil.
