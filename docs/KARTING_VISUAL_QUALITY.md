# Space Karting visual quality experiment

Four deterministic PAPP benchmarks, all based on Gil's original pinned engine and mesh palette. No use of the SDK preview renderer, no planar texture override. Identical direct RGB565 surfaces, original geometry, HUD, game workload and audio request.

| App | Change |
|---|---|
| Karting BASE | Original lighting, no AA |
| Karting AA | Conservative RGB565 corner post-AA only |
| Karting SATIN | Kart-only specular strength multiplied by 0.65 |
| Karting AA + SATIN | Both independent changes |

AA runs after e3d_end and before the 2D HUD; it uses three original scanlines (1920 bytes) and only blends diagonal high-contrast corners. It is not MSAA, does not fix low-poly geometry or guarantee improved appearance. Satin retains every original per-triangle colour, normal, texture-free shading and mesh. It softens white highlights on ordinary karts, including both scalar and batched lighting; hit flashes, wireframe, scenery and shadows are unchanged.

Copy SDcard/apps to SD, no firmware flash. Run each app on the same board/settings. They drive an identical automatic race (2400 frames) then exit. CSV and status names are spacekarting_quality_{base,aa,satin,both}.csv and corresponding _status.txt. mean_aa_us isolates postprocess cost; other timings and hashes follow KARTING_SDK_AB.md. The workload hash is not an image checksum. Compare the same camera/scene visually first; 30–40 FPS is acceptable if quality is better. Geometry tessellation and smooth normals are deliberately not changed, so any remaining polygon facets can be addressed independently later. No changes to main, the SDK 0.1 branch or Gil's repository.
