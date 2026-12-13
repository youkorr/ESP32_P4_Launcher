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

/* How far above and below a row the smoothing reads */
#define LX_SMOOTH_REACH 7

/* Rows y0 .. y1-1 of a w x h picture into dst (dst's first row is row y0). src holds the picture's rows
 * from src_row0 on, and must have rows y0 - LX_SMOOTH_REACH .. y1 + LX_SMOOTH_REACH - 1 (within 0..h-1):
 * so a band can be copied to fast memory first. */
uint32_t lx_smooth_rows(const uint16_t *src, int src_stride, int src_row0, uint16_t *dst, int dst_stride,
                        int w, int h, int y0, int y1);
