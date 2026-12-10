# SDK 0.5 preview: exact SIMD Z-buffer batches
Based on b13b81ad61248dea412bfe905e0e3eefaa5d238f. First raster SIMD experiment, not a fully vectorised shader. Use `par->simd_raster=true` to opt in. Same 32-bit signed reciprocal depth and strict comparison as the scalar renderer. PIE and ESPV versions use two 128-bit comparisons/max operations for eight pixels and validate depth/masks at startup against 256 scalar cases, including ties, signed extremes and floor overwrite. Scalar fallback if no supported SIMD or check fails. Short spans, unaligned prefixes and tails, textured triangles, lines and glow remain scalar. RGB565 interpolation and ordered Bayer remain scalar for exact output. No change to AA mode or HUD in the engine. Tests use scalar emulation of the block kernel on host; the actual instructions need board validation.
All variants 640x480 viewport, 800x480 surface, FIT_ASPECT, 48x11 hull, same fast HUD, 8-row tiles, deterministic 2400 frames.
- 05 REF: scalar raster, dither, no AA.
- 05 SIMD: depth8, dither, no AA.
- 05 SIMD PLAIN: depth8, no dither or AA (diagnostic).
- 05 SIMD AA: depth8, dither, tiled AA.
Inspect status raster_kernel=simd-depth8 and CSV mean_simd_pixels (candidate pixels, including overdraw, not unique displayed pixels). If it stays zero, no span kernel was used. Compare frame/raster time and output. No guaranteed speedup: staging and call overhead can outweigh depth compare savings. No firmware flash. Future work: SIMD color packing, targeted edge AA, native HD HUD, direct DSI. Main and previous branches unchanged.
