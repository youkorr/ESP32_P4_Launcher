/*
 * Doom I_Video shim for PSRAM App — routes through app_services_t.
 *
 * Replaces the retro-go display calls from prboom-go's main.c with
 * service table calls that go through the PPA engine for scale+rotate.
 *
 * The Doom engine renders into screens[0].data as 8-bit indexed pixels.
 * I_FinishUpdate converts that to RGB565 using the current palette LUT,
 * then submits via display_write_frame_custom (320×200, scale 2.4).
 */
#include "psram_app.h"
#include <string.h>
#include <stdint.h>

/* From prboom engine */
#include <doomdef.h>
#include <v_video.h>
#include <st_stuff.h>
#include <r_fps.h>
#ifdef GAME_GRAPHICS_DOOM
#include <doomstat.h>
#include <r_main.h>
#include "ortho_fx.h"
static uint16_t *s_graphics_rgb;
#endif

extern const app_services_t *_papp_svc;
extern volatile int papp_exit_requested;

extern int SCREENWIDTH;
extern int SCREENHEIGHT;

/* Palette LUT: index → RGB565 */
static uint16_t palette_lut[256];
int current_palette = 0;

/* Frame conversion buffer (allocated in PSRAM) */
#ifndef ORTHO_DOOM_GAME60
static uint16_t *s_conv_buf = NULL;
#else
extern uint16_t *ortho_doom_acquire(int w, int h, int *stride);
extern int ortho_doom_submit(void);
static uint32_t s_frames, s_failed, s_render_count;
static int64_t s_start, s_convert_us, s_submit_us, s_render_us, s_acquire_us;
void ortho_doom_render_sample(int64_t us)
{
    s_render_us += us;
    s_render_count++;
}
/* A small hot routine, not the entire engine, fits the PAPP FAST budget.
 * Four independent palette lookups per iteration; native RGB565 byte order. */
static __attribute__((section(".fast.text"), noinline)) void convert_row(
    uint16_t *dst, const uint8_t *src, int w, const uint16_t *lut)
{
    int x = 0;
    for (; x + 3 < w; x += 4) {
        dst[x] = lut[src[x]];
        dst[x+1] = lut[src[x+1]];
        dst[x+2] = lut[src[x+2]];
        dst[x+3] = lut[src[x+3]];
    }
    for (; x < w; ++x) dst[x] = lut[src[x]];
}
#endif

/* Surface structure for retro-go compatibility in stubs */
static uint16_t surface_palette[256];
static uint8_t *surface_data = NULL;

/* ── rg_surface_t used by retro-go stubs ─────────────────────────────── */
#include <rg_system.h>
static rg_surface_t s_surface;

rg_surface_t *papp_get_surface(void)
{
    return &s_surface;
}

/* ── I_Video interface functions ─────────────────────────────────────── */

void I_StartFrame(void)
{
    /* nothing */
}

void I_UpdateNoBlit(void)
{
    /* nothing */
}

void I_FinishUpdate(void)
{
#ifdef ORTHO_DOOM_GAME60
    if (!surface_data || papp_exit_requested) return;
    const int w = SCREENWIDTH, h = SCREENHEIGHT;
    if (w <= 0 || h <= 0 || w > 320 || h > 200) return;
    int64_t t0 = _papp_svc->get_time_us();
    if (!s_start) s_start = t0;
    int stride = 0;
    uint16_t *dst = ortho_doom_acquire(w, h, &stride);
    int64_t t1 = _papp_svc->get_time_us();
    s_acquire_us += t1 - t0;
    if (!dst || stride < w) {
        s_failed++;
    } else {
        for (int y = 0; y < h; ++y)
            convert_row(dst + y * stride, surface_data + y * w, w, palette_lut);
        int64_t t2 = _papp_svc->get_time_us();
        s_convert_us += t2 - t1;
        if (ortho_doom_submit() == 0) s_frames++;
        else s_failed++;
        s_submit_us += _papp_svc->get_time_us() - t2;
    }
    int64_t now = _papp_svc->get_time_us();
    if (now - s_start >= 2000000) {
        unsigned n = s_frames + s_failed;
        _papp_svc->log_printf("doom_ortho: queued=%lu fps_x100=%lu failures=%lu render_us=%lu palette_us=%lu acquire_us=%lu submit_us=%lu samples=%lu\n",
            (unsigned long)s_frames, (unsigned long)((uint64_t)s_frames * 100000000ULL / (now - s_start)),
            (unsigned long)s_failed, (unsigned long)(s_render_count ? s_render_us / s_render_count : 0),
            (unsigned long)(n ? s_convert_us / n : 0), (unsigned long)(n ? s_acquire_us / n : 0),
            (unsigned long)(n ? s_submit_us / n : 0), (unsigned long)s_render_count);
        s_start = now; s_frames = s_failed = s_render_count = 0;
        s_render_us = s_convert_us = s_acquire_us = s_submit_us = 0;
    }
#else
    if (!surface_data || !s_conv_buf)
        return;

    /* Convert 8bpp indexed → RGB565 */
    const int w = SCREENWIDTH;
    const int h = SCREENHEIGHT;

    for (int y = 0; y < h; y++) {
        uint16_t *dst_row = s_conv_buf + y * 320;
        const uint8_t *src_row = surface_data + y * w;
        for (int x = 0; x < w; x++) {
            dst_row[x] = palette_lut[src_row[x]];
        }
        if (w < 320)
            __builtin_memset(dst_row + w, 0, (320 - w) * sizeof(uint16_t));
    }
    if (h < 240)
        __builtin_memset(s_conv_buf + h * 320, 0, (240 - h) * 320 * sizeof(uint16_t));

    /* Submit: 320×200 input, scale 2.4, rotate 270° via PPA */
    const uint16_t *output = s_conv_buf;
#ifdef GAME_GRAPHICS_DOOM
    /* Reuse Game Graphics' source-resolution adaptive corner AA.
     * Filter only an active 3D view, restore pixels outside that view.
     * No extra SRAM, no frame allocation and no filter on menus/automap. */
    if (s_graphics_rgb && w == 320 && h == 200 &&
        gamestate == GS_LEVEL && !menuactive && !paused &&
        !(automapmode & am_active) && viewwindowx >= 0 && viewwindowy >= 0 &&
        viewwidth > 0 && viewheight > 0 &&
        viewwidth <= w - viewwindowx && viewheight <= h - viewwindowy) {
        ortho_fx_apply(s_conv_buf, s_graphics_rgb, w, h, 1);
        for (int y = 0; y < h; ++y) {
            uint16_t *dst = s_graphics_rgb + y*w;
            const uint16_t *src = s_conv_buf + y*w;
            if (y < viewwindowy || y >= viewwindowy + viewheight) {
                memcpy(dst, src, (size_t)w * 2);
            } else {
                memcpy(dst, src, (size_t)viewwindowx * 2);
                int right = viewwindowx + viewwidth;
                memcpy(dst+right, src+right, (size_t)(w-right)*2);
            }
        }
        output = s_graphics_rgb;
    }
#endif
    _papp_svc->display_write_frame_custom(output, 320, h, 2.4f, false);
#endif
}

bool I_StartDisplay(void)
{
    return true;
}

void I_EndDisplay(void)
{
    /* nothing */
}

void I_SetPalette(int pal)
{
    /* V_BuildPalette returns a malloc'd uint16_t[256] array of RGB565 values */
    uint16_t *palette = V_BuildPalette(pal, 16);
    for (int i = 0; i < 256; i++) {
        palette_lut[i] = palette[i];
        surface_palette[i] = palette[i];
    }
    Z_Free(palette);
    current_palette = pal;
}

void I_InitGraphics(void)
{
    /* Allocate framebuffer from PSRAM */
    surface_data = (uint8_t *)_papp_svc->mem_caps_alloc(
        SCREENWIDTH * SCREENHEIGHT, PAPP_MEM_CAP_SPIRAM);
    if (!surface_data) {
        _papp_svc->log_printf("DOOM: Failed to allocate framebuffer\n");
        return;
    }
    __builtin_memset(surface_data, 0, SCREENWIDTH * SCREENHEIGHT);

    #ifndef ORTHO_DOOM_GAME60
    /* Allocate RGB565 conversion buffer */
    s_conv_buf = (uint16_t *)_papp_svc->mem_caps_alloc(
        320 * 240 * sizeof(uint16_t), PAPP_MEM_CAP_SPIRAM);
    if (!s_conv_buf) {
        _papp_svc->log_printf("DOOM: Failed to allocate conv buffer\n");
        return;
    }

    #endif
#ifdef GAME_GRAPHICS_DOOM
    s_graphics_rgb = (uint16_t *)_papp_svc->mem_caps_alloc(
        320 * 200 * sizeof(uint16_t), PAPP_MEM_CAP_SPIRAM);
    _papp_svc->log_printf("Game Graphics: Doom adaptive RGB565 AA %s\n",
                         s_graphics_rgb ? "ON" : "unavailable (PSRAM)");
#endif
    /* Set up rg_surface (used by stubs) */
    s_surface.width = SCREENWIDTH;
    s_surface.height = SCREENHEIGHT;
    s_surface.stride = SCREENWIDTH;
    s_surface.format = 0x81; /* RG_PIXEL_PAL565_BE */
    s_surface.palette = surface_palette;
    s_surface.data = surface_data;

    /* Set up Doom screens[] array */
    for (int i = 0; i < 3; i++) {
        screens[i].width = SCREENWIDTH;
        screens[i].height = SCREENHEIGHT;
        screens[i].byte_pitch = SCREENWIDTH;
    }

    /* Main screen uses our allocated buffer */
    screens[0].data = surface_data;
    screens[0].not_on_heap = true;

    /* Status bar */
    screens[4].width = SCREENWIDTH;
    screens[4].height = (ST_SCALED_HEIGHT + 1);
    screens[4].byte_pitch = SCREENWIDTH;
}

void I_UpdateVideoMode(void)
{
    /* nothing — resolution is fixed */
}

void I_ShutdownGraphics(void)
{
    /* nothing — memory freed by loader */
}
