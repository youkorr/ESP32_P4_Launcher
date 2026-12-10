# SDK 0.7 preview — preserve HD quality
Based on SDK 0.6 HUD, 640x480 viewport, 800x480 work surface, 48x11 near hull, 8-row tiles, original dithering, AA off, scalar depth (PIE/ESPV lighting/copy unchanged). No geometry reduction, no lowered resolution.
- 07 REF: 06 HUD reference, all new flags off.
- 07 CACHE: optional per-worker 32-entry cache for slopes and depth/RGB gradients of multiband Gouraud/floor/flat triangles. Primitive stays 36 bytes; invalidated each frame, never shared across cores. Only allocate in internal SRAM if both existing reserve thresholds are met; fallback if unavailable. Record setup_hits/misses/workers.
- 07 FAST: skip mathematically identity and fully opaque fog blends, draw font glyphs as clipped contiguous runs, avoid duplicate black fill of race sidebars. No dithering change.
- 07 ALL: CACHE + FAST.
All benchmarks are 600 race frames with identical deterministic simulation. Mallow's earlier hardware tests were with Wi-Fi and Bluetooth disabled; audio enabled. Repeat in identical radio conditions, keep memory reserves unchanged, then validate with Wi-Fi/Bluetooth enabled separately. The app does not force radio state; operator must verify it. FPS gain is a target, not a guarantee. Host tests compare pixels, padding, fog extremes and cache hits; physical performance needs measurement.
No primitive compression or new fused SIMD shader yet: preserve depth and color precision until measured setup results. Native framebuffer switching is a separate Launcher/BSP change.
