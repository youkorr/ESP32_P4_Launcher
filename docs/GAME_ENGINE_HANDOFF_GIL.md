# Ortho / e3d game-engine experiments — handoff for Gil
Younes — 10 December 2026

## Scope and reproducibility
Experimental fork only: https://github.com/youkorr/ESP32_P4_Launcher . No changes to upstream or main. Native PAPPs, ESP-IDF 5.5.6, e3d pinned at 208b41b2b46eb959c2e98f264c6b53ae3e537464. Hardware: Waveshare ESP32-P4, chip revision 1.3, RGB565, existing launcher firmware. Direct two-buffer app surfaces use the existing PPA compositor; panel buffering is controlled separately by firmware. Space Karting viewport 320x240 within 400x240. Processing FPS is derived from frame times, not an optical scanout measurement.

## Findings worth keeping
- Direct surface adapter (R4/R5) removes private app framebuffers and presenter thread. Common ownership API: apps/common/game_engine/oge_target.h and oge_papp.h.
- R6 exact raster changes: SIMD strided row copies where aligned, precomputed fog terms, fog endpoints and depth rejection before glow sqrt. Host regression passed; not proof of target-wide pixel equivalence. Manual Space Karting: BASE 49.73 vs OPT 50.80 FPS (+2.15% observed), workload differs, so not a controlled gain.
- R7 matched 2400-frame autonomous race, fixed seed, two simulation ticks per rendered frame, mean triangles 1508.21 for both. R7 BASE (R6 OPT) 53.31 FPS / 18.76 ms; geometry 6.95 ms, raster 8.68 ms, submit 0.842 ms. R7 FAST 52.65 FPS / 19.00 ms: scalar constant-color span / occluded-block changes did not help. Keep BASE; do not merge FAST for speed.
- R8 actual 32-bit depth vector kernel and optional vector RGB565 shifts for long Gouraud spans. Separate PIE and ESPV compilation/dispatch; aligned blocks with scalar edges. On-device PIE v1.3 self-test passed for DEPTH and RGB. Each reported 1,097,037 vector spans and 28,919,204 vector pixels. R8 timing CSVs were not supplied: acceleration not demonstrated. ESPV runtime remains unverified. Host comparison covers scalar fallback only.
- R9 Neon Circuit is an original silent autonomous tunnel demo, not WipEout. User observed CLASSIC ~60 FPS, HD ~26 FPS with objectionable visible bands. HD combines procedural detail and a full-frame selective edge filter; no isolated cause established. Reject current HD filter.

## Final R10 quality experiment
Branch experimental/game60-r10-final. Three autonomous 1800-frame demos: CLASSIC 400x240, TEXTURE 400x240, TEXTURE 480x288 (same 5:3 aspect, 44% more pixels). Original analytic tunnel with perspective UV and three precomputed RGB565 materials, four mip levels, eight light/fog levels, approximately 255 KiB read-only atlas in PSRAM. No full-frame AA; e3d ships still use original mesh shading. This is texture mapping on analytic tunnel planes, not arbitrary e3d mesh UV, bilinear filtering, or a full playable game. CI and hardware results to be checked; no R10 FPS or image quality claimed here. The choice of 480x288 instead of 480x280 preserves aspect ratio and aligns width with common SIMD boundaries.

## Repositories and reproducible packages
R5: https://github.com/youkorr/ESP32_P4_Launcher/actions/runs/48447942178
R6: https://github.com/youkorr/ESP32_P4_Launcher/actions/runs/48453134180
R7: https://github.com/youkorr/ESP32_P4_Launcher/actions/runs/48459231523
R8: https://github.com/youkorr/ESP32_P4_Launcher/actions/runs/48462794852
R9: https://github.com/youkorr/ESP32_P4_Launcher/actions/runs/48463143831
R10: https://github.com/youkorr/ESP32_P4_Launcher/actions?query=branch%3Aexperimental%2Fgame60-r10-final
Branches and scripts contain sources, pinned revision and tests. Download artifacts while available. No proprietary game assets included.

## Proposed collaboration
Start from e3d baseline and keep the software renderer independent of presentation. Use SIMD where target measurements demonstrate a win; use PPA for scaling and 2D composition, not arbitrary 3D shaders. Prioritize material/UV support, perspective-correct interpolation, mipmapping, targeted geometric anti-aliasing, and controllable quality tiers. Keep physical gameplay/audio timing separate from deterministic benchmark time. Compare screenshots and frame timing with identical workload and hardware; record DMA SRAM minima. Keep new features optional and validate both silicon generations. No claim that these experiments outperform upstream Gil's renderer in a matched hardware A/B.
