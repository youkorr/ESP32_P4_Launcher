# Neon Circuit R12 — industrial visual experiment
Independent experimental branch; no changes to upstream or main. Copy SDcard/apps to SD, launch INDUSTRIAL 400 and INDUSTRIAL 480. Both run 1800 scripted frames and exit. CSV: /sd/neon_r12_400.csv and /sd/neon_r12_480.csv.

## Visual changes
Original 424-triangle spacecraft (144 hull, 64 canopy, 192 four nacelles, 24 cannon), elongated fuselage, dark slate metallic-inspired face colors, smoked glass-inspired canopy, small separate emissive engine cores. These are vertex-lit colors, not physical metallic or transparent materials. Camera raised to y=0.65 and pitched down 7 degrees. Banking animation up to 17 degrees. Torus, laser and scripted explosions retained from R11.1. No proprietary assets or reference image pixels included.

Eight-sided corridor with four sloped chamfers, opaque observation-panel artwork, warm deck channels and ceiling truss patterns; narrow cyan strips with local subpixel coverage. Straight corridor (not curved), procedural baked textures, no true windows or dynamic shadows. Five 64x64 materials, eight lighting levels, four mip levels; 425 KiB atlas. Static camera allows a packed ray lookup map (375 KiB at 400x240, 540 KiB at 480x288) built once. Atlas and lookup use large-memory PAPP allocations; extra memory traffic may affect FPS. No full-screen AA. Existing e3d/PPA submission path unchanged.

## Tests
Host checks mesh count, composed model matrix, visible geometry, and padded stride guards on twelve frames at both resolutions. Previews are real host renderer PPM outputs, not screenshots from target. Visual quality, performance and memory on ESP32-P4 still require measurement. Compare with R11.1, not a controlled renderer-only A/B because scene and camera changed.
