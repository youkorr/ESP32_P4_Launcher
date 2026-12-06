# Game & Watch native rendering A/B experiment

Base: giltal/ESP32_P4_Launcher@98653fc1e694b73356cfb2a4f63975d7b891d319.

## Scope

This is an app-only experiment, not an Ortho/LVGL integration. The launcher,
PAPP ABI, board drivers, dependencies and all other apps are unchanged.
The default build still uses the original render/copy path and has no added
instrumentation.

The existing Game & Watch frontend renders into a 320x240 RGB565 scratch
buffer, copies it into an owned queue slot, and submits that slot through
present_ext. In mode 2 it renders straight into the WRITING slot and publishes
READY with the original release-store. The worker claims READY with acquire
semantics and only returns it to FREE after present_ext returns. Both SM500
and SM510 renderers initialize the entire destination each time. The scratch
buffer is retained for fallback and full-queue rendering so renderer calls
and emulation/audio pacing remain unchanged. No change to queue depth or
present_ext's existing asynchronous compositor copy is attempted here.

One accepted frame avoids 153,600 bytes of memcpy payload (307,200 bytes
of nominal read plus write traffic); at an illustrative 30 accepted frames/s
that is 4.608 MB/s of payload. This is a calculation, not measured bandwidth
or a claimed FPS gain.

## Build

With the upstream ESP-IDF 5.5.6 RISC-V toolchain exported and pyelftools installed:

```sh
python apps/gw/build.py
GW_NATIVE_AB=1 python apps/gw/build.py
GW_NATIVE_AB=2 python apps/gw/build.py
```

- Mode 0: normal app, build/apps/gw/gw.papp.
- Mode 1: baseline with measurement, build/apps/gw-ab-1/gw.papp.
- Mode 2: direct-slot rendering with identical measurement,
  build/apps/gw-ab-2/gw.papp.

The two experimental builds have the same app manifest ID as the normal app.
Install one at a time in the same app location, retaining a backup of the
original. No launcher flash is required. Do not publish these to the store.

## Tab5 acceptance protocol (not yet run)

Use the same stock launcher firmware, ROM, sound level, CPU clock, display
settings, and comparable game input. Use a ROM for each supported renderer
family (SM500 and SM510), including inverted LCD if available. Compare modes
1 and 2, three runs each, alternating order, 5 minutes each and a 30 minute
endurance run. Capture the GW_AB start/exit records and launcher surface/audio
statistics. Exit normally through the game menu to obtain final counters;
keep time spent in menus comparable and brief.

Record:
- producer_us / attempts, present_call_us / present attempts, queue drops,
  errors, and accepted presents per second (not physical panel FPS);
- actual compositor FPS, PPA time and flip wait from launcher logs;
- CPU per core using an identical external/instrumented stock baseline if
  available (not provided by this app-only patch);
- free FAST/LARGE heap at start and end, and audio underruns;
- visual equivalence, correct game speed, menu/exit and repeated reloads.

Mode 2 must not increase errors, drops or underruns, cause visible corruption,
or alter emulation timing. A repeatable lower producer time and unchanged
or improved frame pacing would justify further investigation. If the gain is
within measurement noise, keep the original implementation.

The experiment does not yet test zero-copy from the app queue all the way to
PPA, triple buffering, or audio engine changes. A later separate experiment
can evaluate the existing single-buffer synchronous present_ext path against
the double-buffer async path; this requires verifying DMA allocation and
buffer lifetime and measuring the loss of overlap. No hardware results yet.
