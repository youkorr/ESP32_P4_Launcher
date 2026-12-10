# SDK 0.3 experimental combined quality
Source attribution: Claude-assisted contribution from youkorr/esphome_esp-video commit fffd959e0d62a0b0852cc6759ea0ba3ace52ebe3, e3d_quality/sdk and build_karting.py, MIT. Original engine and notices retained. Based on c72c62af566006e66a65cb56c51b1491eac9f0d8 (HD SRAM instrumentation). Integrates Bayer 4x4 RGB565 packing for Gouraud/floor, and two-core luma edge AA using existing tiles and deferred seam writes. Defaults off to retain reference output. No new SIMD implementation. API adds p4g_smooth_profile, bounded Catmull-Rom midpoints; no arbitrary mesh reconstruction. Preserve input palette and first nose segment color. Close hull 48x11, medium stays 24x6; curve test also softens tunnel shading/normals, so curve is a geometry/tunnel bundle. 
All Karting apps true 640x480 scene, 800x480 output, 8-row tiles, fast HUD, deterministic 2400 frames.
| App | Dither | AA | 48x11 near hull + tunnel smoothing |
|---|---|---|---|
| 03 REF | off | off | no |
| 03 DITHER | on | off | no |
| 03 AA | off | on | no |
| 03 CURVE | off | off | yes |
| 03 ALL | on | on | yes |
REF uses 48x6. 8 rows is an experimental choice, not proven optimal. CSV/status: spacekarting_sdk03_{ref,dither,aa,curve,all}.csv and corresponding _status.txt. mean_aa_us is included in raster, do not add twice. Compare tile_sram_mask, threads and completion. Host tests exercise single-core AA and dither and profile generation; actual dual-core equivalence and hardware FPS remain unverified. AA can soften fine lines, dithering can produce visible patterns, HUD still uses sampled-color overlay. No promise of 30 FPS. Copy SDcard/apps to SD, no firmware flash. Prior SDK branches and main untouched.
