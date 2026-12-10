# Space Karting — SDK preview A/B/C/D

This experiment uses the unmodified engine sources from SDK preview commit 57710a9efe0a36f800cf0acc2d83487c9090cc7b and the original e3d revision 208b41b2b46eb959c2e98f264c6b53ae3e537464. The same game source revision, official Launcher SDK, two-buffer RGB565 surface adapter, frame profiler, and compiler settings are used for all variants.

| App | Renderer | Materials |
|---|---|---|
| Karting BASE | Original e3d | Original Gouraud |
| Karting SDK PLAIN | SDK preview | Original Gouraud |
| Karting SDK NEAREST | SDK preview | Planar vertex UV, nearest, 4 supplied mip levels |
| Karting SDK BILINEAR | SDK preview | Same textures and mip levels, bilinear |

Copy build/karting/SDcard/apps to SD. No firmware flash. Each benchmark runs automatically on track 0, four AI-driven karts, same seed 0x3271a9b5, five laps, difficulty 1, two physics ticks per frame, audio requested on, 2400 measured race frames, then exits. No user settings read or records updated. Use the same board, firmware, display and radio/audio settings for all runs. System exit still supported, but an interrupted test is not a complete benchmark.

Files at SD root: spacekarting_sdk_{base,plain,nearest,bilinear}.csv and corresponding _status.txt files. CSV windows contain 60 measured race frames (last may be shorter if interrupted). The status file includes completion count, audio start, chip revision, allocation status, world tick/RNG, and rolling hash of tick/RNG/drawn triangle count per measured frame. Hash is a workload check, not a framebuffer checksum. Compare weighted FPS and timings; reject incomplete runs or mismatched workload hashes. Compare BASE vs PLAIN for the SDK overhead; PLAIN vs NEAREST for material cost; NEAREST vs BILINEAR for filter cost. Raster and geometry timings are from e3d; frame timings include game logic, rendering, HUD and accepted presentation. Not optical scan-out FPS. The original presenter is replaced in every variant by the same SDK surface adapter, so BASE is not the unchanged retail PAPP.

Kart textures are original procedural patterns, tinted by driver, with a planar X/Z mapping generated once for each mesh/LOD. No UV seam reconstruction, no texture mapping of the scenery, and no new assets from another game. SDK material lighting modulates texture with original luminance; clipping may fall back to Gouraud. Karts are the only changed graphics in textured variants. Wireframe phase, hit flashes, flame and shield retain the existing paths. This test is not a claim of higher FPS or production-quality kart UV mapping.

No changes to official repositories, main, or the validated SDK branch.
