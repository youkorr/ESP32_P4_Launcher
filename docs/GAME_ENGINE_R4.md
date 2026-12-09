# Ortho Game Engine — R4 experimental integration

This is a proposal for the future shared repository, not a new 3D renderer. Base: the successful R2 FPS HUD PAPP branch. Firmware and ABI unchanged; keep the R1 or R3 Launcher already on the device. e3d source pinned to 208b41b2b46eb959c2e98f264c6b53ae3e537464. Credits: Michael Blostien (original engine), Gil Tal (ESP32-P4 adaptation and Space Karting). No changes to Gil's repository, a3d or main.

## Interface
- `oge_target.h`: plain C RGB565 frame ownership: begin/acquire, direct pixel pointer + stride, optional checked synchronous strip copy, end/submit. One frame producer; workers can copy disjoint tiles while the target remains active and must join before submission. No memory allocation inside the generic interface. Backend acquire is a borrow, not a mutex lock requiring release. Cancel abandons the writable borrow without submitting. No writes after end. Future backends must uphold these contracts.
- `oge_papp.h`: two-buffer PAPP target and blocking PPA sprite call, explicit open/close; no direct access to hardware registers. Single surface. Close drains the existing compositor. Complete all CPU drawing before PPA operations.
- e3d demonstration: Space Karting R4, new app ID and save directory. Original game simulation, effects, rendering resolution and network unchanged. The PAPP-specific menu snapshot reads the last submitted surface before the next acquire; this is the existing R2 compositor's read-only lifetime guarantee, not a portable target guarantee. Do not retain writable pointers after end. No sprites added to the 3D scene yet.
- a3d: future adapter can use synchronous strip copies into the RGB565 target. This API does not yet build a3d or add textures/skeletal animation to e3d.

## Hardware trials tonight
Copy only the two new app folders from the artifact's SDcard/apps directory into /sd/apps. R4 can coexist with R2 Space Karting Ortho. Keep the same firmware, track, pilot, rivals, sound and controller state when comparing them. Check menu, title, gameplay, exit and restart. R4 logs accepted FPS (not scanout) and presentation times. Keep R2 as a fallback.

Game Render Bench performs CPU and blocking PPA trials for 8, 16, 32, 64 and 96 pixel square sprites, four keyed RGB565 sprites per frame, 120 frames per phase. It first verifies the entire RGB565 surface against an independently computed reference. No scaling, no ARGB8888 alpha, no depth test. An error or mismatch invalidates the phase; no silent software fallback. Measure mean sprite call time and accepted FPS; totals include presentation for FPS only. Compare equally completed, error-free phases. The first call is warmed by validation. Benchmark exits automatically. Retrieve /sd/game_render_r4.csv and serial logs. This is a microbenchmark, not a predicted game FPS gain. For future tests, benchmark scaled and alpha sprites and test interference with concurrent rendering/audio.

Host tests check target lifecycle, tile stride, rectangle bounds, submit errors and cancellation. CI builds the two new PAPPs and original e3d reference. No firmware is built. No automatic hardware correctness or performance claim.
