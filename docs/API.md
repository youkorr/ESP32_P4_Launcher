# C API quick start

The public engine API is e3d/include/e3d.h. It retains e3d names and existing geometry calls. Create a renderer with e3d_create(width,height,1 or 2), create/finalize meshes with e3d_mesh_create/e3d_mesh_finish, and initialize objects with e3d_object_init. Compose matrices T*R*S explicitly; the move/scale/rotate calls each construct a matrix. Camera looks along +X, +Y up, +Z right.

```c
static const uint16_t pixels[4]={0xf800,0x07e0,0x001f,0xffff};
static const uint8_t uv[4][2]={{0,0},{255,0},{255,255},{0,255}};
e3d_material mat={.pixels={pixels},.width=2,.height=2,
                   .levels=1,.filter=E3D_FILTER_BILINEAR,.emission=0};
/* mesh is an already finalized 4-vertex mesh with white triangle colors */
e3d_object obj;
e3d_object_init(&obj,mesh);
e3d_material_set(engine,0,&mat);
e3d_object_set_material(&obj,0,uv,4);
e3d_begin(engine,framebuffer,stride_pixels);
e3d_draw(engine,&obj);
e3d_end(engine);
```

- Eight material slots per renderer. The descriptor is copied; texture pointers and UV arrays are borrowed and must remain alive and immutable until the frame ends. Do not mutate meshes or textures while workers are drawing.
- Material slots are set only between frames. Passing NULL to e3d_material_set clears a slot; passing NULL UV to e3d_object_set_material disables the object's selection.
- Texture format RGB565, 1..256 pixels in each dimension, tightly packed, up to four levels. Caller supplies every level; dimensions halve by right shift, clamped to 1. No automatic mip generation. UV bytes 0..255 map to texture edges; duplicate vertices for seams. Nearest/bilinear selectable per material.
- Mip selection is a conservative projected-edge heuristic per triangle, not exact per-fragment LOD. Texture coordinates are perspective-correct in the fast projected path. Near/guard-band-clipped triangles fall back to Gouraud in this preview. Floor, flat and wire modes retain original behavior.
- Lighting is Gouraud-derived luminance modulating RGB565; emission sets a minimum luminance, not physically based light or bloom. Set triangle colors white for neutral texture colors. E3D_UNLIT can be used with white mesh colors for full-bright materials.
- The 36-byte primitive layout is retained; texture modes carry two UV bytes and luminance per corner plus slot/LOD encoded in mode.
- Legacy E3D_TEXTURED is the R13 fixed procedural-metal compatibility mode, not the general API. Use e3d_object_set_material for new code.
- Use p4g_target.h with your own backend callbacks; p4g_papp.h implements a two-buffer PAPP surface. Borrow writable pixels only between p4g_begin and p4g_end; submit invalidates the borrow. Do not write to submitted buffers. The compositor performs scale/rotation through its existing PPA path. Zero intermediate copies does not mean zero memory traffic: e3d still copies raster tiles to the target, and PPA writes panel buffers.

Single producer controls begin/draw/end and material registration. The upstream engine may use two internal worker threads. Destroy renderer before freeing assets if unsure about active frame lifetime. No API/ABI stability guarantee at preview stage.

## 0.3 optional picture quality
Set `par->dither = true` for ordered RGB565 Gouraud/floor shading and `par->aa = 1` for the post-raster edge pass, before beginning a frame. Both default to off for compatibility. `t_aa_us` is included in `t_raster_us`. The edge pass reuses four tile color rows and three stencil rows, and holds the two shared boundary rows until both workers finish. `p4g_smooth_profile` in `include/p4g_quality.h` inserts Catmull-Rom midpoints into known longitudinal profiles, not arbitrary meshes. See SDK03_QUALITY.md.

## 0.4 tiled edge AA
Set `par->aa=2` for local filtering after fog and before final tile output. Original mode 1 is the reference and the allocation-failure fallback. Mode 2 preserves original rows across seams in a persistent aligned allocation (about 295 KiB at 640x480/8 rows), never rerasterises geometry or reads back the framebuffer. Depth/stencil are reused after their last consumer. `e3d_aa_mode` reports the actual last frame mode. `t_aa_us` in tiled mode estimates max accumulated worker-local time (including tile output and staging) + seam pass wall time; do not compare this as an exact isolated AA wall-clock measurement or add it to raster time. `t_aa_seam_us` is measured separately.
