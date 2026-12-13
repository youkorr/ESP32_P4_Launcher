/*
 * lx_smooth: edge smoothing for an app's RGB565 picture, before the compositor scales it.
 * Written for this launcher by youkorr (Mallow), 2026. MIT, like the launcher.
 * Written for the P4 Launcher: integer only, one pass, a pixel is changed only on a contrasted edge.
 */
#pragma once
#include <stdint.h>

/* src and dst: w x h RGB565, strides in pixels; src and dst must not overlap.
 * Returns how many pixels were changed. */
uint32_t lx_smooth(const uint16_t *src, int src_stride, uint16_t *dst, int dst_stride, int w, int h);
