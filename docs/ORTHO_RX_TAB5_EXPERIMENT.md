# Experimental Launcher Tab5 / Ortho RX

Base Launcher v0.41.1 plus standalone NetBench. Only the M5Stack Tab5
is targeted. The original Launcher and Portall repositories are unchanged.

CI prepares two independent checkouts, both ESP-IDF 6.1.1 and the exact
same Hosted 3.1.0 fork revision 696e5b9f62ef0acc851f42d7d782afbccc50943b.
Both use SDIO slot 1, 4 bits, 40 MHz, the original Tab5 pins and a
Tab5-only active-high reset fix in the disposable Hosted checkout.
Reference uses the legacy RX path, scheduler affinity and existing
allocator. Ortho uses single-copy RX, core 0 affinity and SRAM preference.
Both have streaming mode, two staging slots and diagnostics disabled.
These are experimental builds, not validated firmware. Existing LVGL and
other component versions are initially retained; IDF 6 compatibility
may need additional changes. No C6 firmware is built or flashed here.

Both experimental profiles temporarily exclude the vendored IDF 5.5 camera
stack and board_camera.c (camera capture and camera recording unavailable).
The Launcher already supplies weak unsupported-camera BSP functions.
Camera sources remain intact in Git; only the disposable build is changed.
This isolates networking from the unrelated camera HAL/GDMA migration.
It is not a full-feature replacement for the official Launcher.

Do not flash until compilation succeeds and the build is reviewed.
Back up the current firmware/configuration and SD card, and keep the
official v0.41.1 full image for rollback. Use the same PAPP NetBench
v0.1.2 in both variants, same UI mode and SRAM setting, same network,
repeat the same 64 KiB/256 KiB/1 MiB tests three times. Report RTT,
RX/TX, memory, timeout counts and any boot/network errors. The full
image can change the partition/boot state; validate the flash layout
and device revision first. Never update the C6 as part of this test.
No inference about performance is warranted until hardware measurements.

## Runtime RX verification

Both comparison profiles now compile the pinned transport telemetry and link directly to `portall_ortho_rx_snapshot`. The launcher starts a low-priority 2 s sampler after `home_start`, reporting the compiled engine, affinity, SDIO clock, staging masks, interval logical wire bytes, direct packet/byte counts, fallback counts, and DMA heap. Read `ortho_diag` with `python papp_dev.py log --seconds 60` over USB while running LAN NetBench in another terminal. Engine=1 with increasing direct_pkts proves the eligible single-copy path is running; engine=0 should have zero direct counters. A zero SRAM mask is not proof of disabled single-copy. SDIO_rx includes transport overhead and averages over the sample interval, including idle time. Driver read/drain/wifi timing reports are independent and are not CPU load. Diagnostics add timing/atomic/log overhead; compare only equally instrumented builds. Keep bus speed, TCP settings and all current profile flags unchanged. No C6 update.

## Guition V6 comparison

All new profiles use the exact driver pinned by the Guition ESPHome V6 wrapper, commit a6589d3ae5d36affa0c9eb171c0c752a031c8dbd. Reference disables single-copy, ACK batching, chaining, lazy-clear; affinity 0, staging 2, original allocator. Ortho preserves the earlier profile (single-copy, core0, SRAM preference, staging 2; new optimizations disabled). Ortho-v6 matches the Guition wrapper defaults: split affinity (2), three slots, SRAM preference, single-copy, ACK batching, chained reads 4 and lazy-clear. All have diagnostics enabled, including the additional read/chained counters. All use 40 MHz. No TCP tuning or Wi-Fi buffer changes yet, so the comparison isolates the transport profile. Older builds remain available from previous runs. This reproduces the current Guition engine configuration, not a verified full historical sdkconfig or a guarantee of matching throughput. No display, touch, C6 firmware or main branch changes.
