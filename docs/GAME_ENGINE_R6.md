# R6 — three-game common engine A/B

Same ESP-IDF 5.5.6 Launcher firmware and PAPP ABI as R5; no flash. Three titles from Gil Tal, pinned e3d commit 208b41b2b46eb959c2e98f264c6b53ae3e537464. Michael Blostien original e3d author. Independent IDs and saves; no upstream or main changes.

Each game has BASE and OPT versions. Both use the same direct two-buffer PAPP target, FPS display and game-specific profiling, same internal 320x240 3D viewport in 400x240 RGB565 surface. Only e3d_render.c differs. OPT changes strided tile copy to existing alignment-checked SIMD copy_block, precomputes the fog blend table once per frame (132 bytes per e3d instance), bypasses exactly identity/fully fogged pixels, checks glow depth before sqrt. No change to geometry, resolution, shadows, fog factors, game logic, controller or audio. Do not expect a guaranteed 60 FPS; gains need measurement. Host tests compare real rendered frames with fog, shadows, glow, three strides and untouched margins, but cannot exercise hardware SIMD or dual-core scheduling.

Test on Waveshare first with same cache configuration, dongle and controller:
1. Run each BASE and OPT for the same route/settings, about 60–120 seconds of actual gameplay, then exit normally. Same track/vehicle/rivals, no change to graphics/audio. Prefer repeating identical auto/demo inputs if available, otherwise comparable scenes.
2. Copy the six CSVs from SD root: spacekarting_r6_base.csv, spacekarting_r6_opt.csv, dustline_r6_base.csv, dustline_r6_opt.csv, gorgewing_r6_base.csv, gorgewing_r6_opt.csv.
3. Check geometry, effects, menus, exit and controller. FPS are accepted/game-loop timing, not optical refresh. Compare frame-weighted mean frame/geometry/raster and max frame, triangle counts and DMA memory. CSV ring is last 600 samples, written on normal exit; each new run overwrites its own file. Keep original titles and R5.
4. Save the launcher's generic game60_400x240.csv after each run if desired; the next game may overwrite it. No hardware gain claimed until measured.
