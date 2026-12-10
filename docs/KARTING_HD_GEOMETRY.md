# Space Karting — true HD and rounded geometry
All variants use Gil's original pinned engine, no SDK texture override or previous post-AA. Identical deterministic 2400-frame race and original physics.
| App | 3D viewport | Geometry |
|---|---|---|
| Karting BASE | 320x240 | Original |
| Karting ROUND | 320x240 | 24-sided hull, 16-sided pods, smoother normals, longer near LOD, subtler wall colour variation |
| Karting HD | 640x480 | Original |
| Karting HD ROUND | 640x480 | Round changes |
HD uses an 800x480 direct RGB565 compositor surface; the engine actually rasterizes 640x480, not an upscaled low-res render. HUD remains logical 400x240 and is overlaid at 2x; its changed pixels are detected by comparing against sampled scene pixels, so an occasional same-colour HUD pixel can be missed. This is an automatic benchmark, not an interactive release. Two HD compositor surfaces require about 1.54 MB, plus 192 KB logical HUD buffer and increased renderer scratch. HD can cost substantially more raster time; no FPS guarantee.
ROUND preserves original per-part palette, collision geometry and track topology; softer wall shading does not remove all intentional rocky facets. Triangle counts may differ; compare simulation hash (tick and RNG only in this experiment), not old hashes. CSV and status: spacekarting_hd_{base,round,hd,hdround}.csv and corresponding _status.txt. Copy SDcard/apps to SD, no firmware flash. Compare visuals before FPS. Main, SDK 0.1 and earlier branches unchanged.
