# R8 Space Karting automatic benchmarks

Three autonomous variants, same seed, track 0, four AI karts, 2400 active frames, two simulation ticks per rendered frame. Audio enabled; no controller required. Same firmware and resolution (320x240 3D within 400x240 RGB565); keep Bluetooth dongle attached. BASE uses R6 OPT, DEPTH adds signed 32-bit PIE/xESPV vector depth comparison and max, RGB adds vector RGB565 shifts and masks. Long Gouraud spans only, aligned depth blocks; scalar prefix/tail and other raster modes unchanged. No extra framebuffers. Band size and geometry unchanged pending separate validation.

Host frame comparison checks scalar fallback. Each optimized app requires a 256-case on-chip depth/color self-test; unsupported or failed kernels exit instead of claiming acceleration. BASE status 1 only means reference ready. Cumulative actual SIMD span/pixel counts are written on normal exit. No gain guaranteed. Fixed simulation time is intentionally distinct from measured real processing time.

Copy SDcard/apps folders and launch BASE, DEPTH, RGB separately. Send three spacekarting_r8_{base,depth,rgb}.csv and three corresponding _status.txt files from SD root. Check status and timestamps: old CSVs may remain after failed tests; valid optimized tests need status 1 and positive vector counts. No writes in measured loops. No flash.
