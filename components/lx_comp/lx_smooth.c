/*
 * lx_smooth: edge smoothing for an app's RGB565 picture, before the compositor scales it.
 * Written for this launcher by youkorr (Mallow), 2026. MIT, like the launcher.
 *
 * A 3D game drawn at 400x240 and stretched 2.5 times shows every triangle edge as a staircase.
 * For each pixel this looks at its four neighbours. Flat areas (most of the picture) are copied
 * as they are. On an edge, the pixel is mixed with the neighbour across the edge, by how far
 * along its step of the staircase it lies: the middle of a long step is left alone, its ends are
 * mixed half way, which turns the steps into a ramp. The step is followed at most SPAN pixels
 * each way, so the work per edge pixel is bounded.
 */
#include "lx_smooth.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define SPAN 6              /* how far along a step is followed, each way */

/* how different two colours look, on 0..252: each RGB565 channel's difference, red and blue doubled
 * to the 6-bit scale of green. Colour as well as brightness: a dark cyan edge on a dark blue sky
 * has almost no difference in brightness and a clear one in colour. */
static inline int dist(uint16_t a, uint16_t b)
{
    int dr = (int)(a >> 11) - (int)(b >> 11), dg = (int)((a >> 5) & 63) - (int)((b >> 5) & 63),
        db = (int)(a & 31) - (int)(b & 31);
    return ((dr < 0 ? -dr : dr) << 1) + (dg < 0 ? -dg : dg) + ((db < 0 ? -db : db) << 1);
}

/* a + (b - a) * k / 16 per RGB565 channel */
static inline uint16_t mix(uint16_t a, uint16_t b, int k)
{
    int r = (a >> 11), g = (a >> 5) & 63, bl = a & 31;
    r += (((b >> 11) - r) * k) >> 4;
    g += ((((b >> 5) & 63) - g) * k) >> 4;
    bl += (((b & 31) - bl) * k) >> 4;
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

/* p looks like `self` rather than like `other` */
static inline int near(uint16_t p, uint16_t self, uint16_t other)
{
    return dist(p, self) <= dist(p, other);
}

/* The bits a colour keeps when its lowest two (red, blue) or three (green) are dropped: two pixels
 * that agree on these differ by less than the dithering of a 3D game, so they are not an edge. */
#define COARSE 0xE79Cu

uint32_t lx_smooth_rows(const uint16_t *src, int ss, int src_row0, uint16_t *dst, int ds, int w, int h,
                        int y0, int y1)
{
    uint32_t changed = 0;
    src -= (ptrdiff_t)src_row0 * ss;         /* index src by picture row from here on */
    for (int y = y0; y < y1; y++) {
        const uint16_t *row = src + (size_t)y * ss;
        uint16_t *out = dst + (size_t)(y - y0) * ds;
        if (y == 0 || y == h - 1) {
            memcpy(out, row, (size_t)w * 2);
            continue;
        }
        const uint16_t *up = row - ss, *dn = row + ss;
        out[0] = row[0];
        out[w - 1] = row[w - 1];
        bool pairs = (((uintptr_t)row | (uintptr_t)up | (uintptr_t)dn | (uintptr_t)out) & 3) == 0;
        for (int x = 1; x < w - 1; x++) {
            /* two flat pixels at once, the usual case: x even, both and their neighbours in 32-bit words */
            if (pairs && !(x & 1) && x + 2 < w) {
                uint32_t c2 = *(const uint32_t *)(row + x), n2 = *(const uint32_t *)(up + x),
                         s2 = *(const uint32_t *)(dn + x);
                uint32_t l2 = (c2 << 16) | row[x - 1], r2 = (c2 >> 16) | ((uint32_t)row[x + 2] << 16);
                if (((((c2 ^ n2) | (c2 ^ s2) | (c2 ^ l2) | (c2 ^ r2)) & (COARSE | COARSE << 16))) == 0) {
                    *(uint32_t *)(out + x) = c2;
                    x++;
                    continue;
                }
            }
            uint16_t c = row[x], n = up[x], so = dn[x], we = row[x - 1], ea = row[x + 1];
            uint16_t cc = c & COARSE;
            if (((n & COARSE) == cc) & ((so & COARSE) == cc) & ((we & COARSE) == cc) & ((ea & COARSE) == cc)) {
                out[x] = c;                           /* the usual case, decided without any arithmetic */
                continue;
            }
            int dn_ = dist(c, n), ds_ = dist(c, so), dw_ = dist(c, we), de_ = dist(c, ea);
            int most = dn_ > ds_ ? dn_ : ds_;
            most = dw_ > most ? dw_ : most;
            most = de_ > most ? de_ : most;
            if (most < 12) {                          /* flat: nothing here is an edge */
                out[x] = c;
                continue;
            }
            /* which way the edge runs: across it the colour jumps, along it it does not */
            /* over the 3x3 block, not the pixel alone: on a staircase the pixel above or beside is often
             * the step itself, which would make a steep edge look flat */
            uint16_t nw = up[x - 1], ne = up[x + 1], sw = dn[x - 1], se = dn[x + 1];
            int across_rows = dist(nw, we) + 2 * dn_ + dist(ne, ea) + dist(sw, we) + 2 * ds_ + dist(se, ea);
            int across_cols = dist(nw, n) + 2 * dw_ + dist(sw, so) + dist(ne, n) + 2 * de_ + dist(se, so);
            bool horizontal_edge = across_rows >= across_cols;   /* the edge is a line from left to right */
            uint16_t other;                            /* the neighbour across the edge: the one that differs most */
            int dir;                                   /* -1 up or left, +1 down or right */
            if (horizontal_edge) {
                if (dn_ >= ds_) { other = n; dir = -1; } else { other = so; dir = 1; }
            } else {
                if (dw_ >= de_) { other = we; dir = -1; } else { other = ea; dir = 1; }
            }
            /* follow the step both ways along the edge: it goes on while this pixel's side stays like
             * this pixel and the other side stays like the other side */
            int a = 0, b = 0;
            bool end_a = false, end_b = false;
            for (int i = 1; i <= SPAN; i++) {
                int px, py, qx, qy;                    /* the pixel along the edge, and its partner across */
                if (horizontal_edge) { px = x - i; py = y; qx = px; qy = y + dir; }
                else { px = x; py = y - i; qx = x + dir; qy = py; }
                if (px < 0 || py < 0 || qx < 0 || qy < 0 || qx >= w || qy >= h) break;
                uint16_t p1 = src[(size_t)py * ss + px], p2 = src[(size_t)qy * ss + qx];
                if (!near(p1, c, other) || near(p2, c, other)) { end_a = !near(p1, c, other); break; }
                a = i;
            }
            for (int i = 1; i <= SPAN; i++) {
                int px, py, qx, qy;
                if (horizontal_edge) { px = x + i; py = y; qx = px; qy = y + dir; }
                else { px = x; py = y + i; qx = x + dir; qy = py; }
                if (px >= w || py >= h || qx < 0 || qy < 0 || qx >= w || qy >= h) break;
                uint16_t p1 = src[(size_t)py * ss + px], p2 = src[(size_t)qy * ss + qx];
                if (!near(p1, c, other) || near(p2, c, other)) { end_b = !near(p1, c, other); break; }
                b = i;
            }
            /* The step this pixel is on is len = a + b + 1 pixels long. An end where the other side
             * climbs onto this row is a stair: the true edge crosses the step diagonally, so the share of
             * the other side in each pixel falls in a straight line from half at that end to nothing at
             * the far end, or to nothing in the middle when both ends climb. In sixteenths: */
            int len = a + b + 1, k;
            if (end_a && end_b) {
                int t = a < b ? a : b;                         /* from the nearer end */
                k = 8 - (t * 16 + 8) / len;
            } else if (end_a) k = 8 - (a * 8 + 4) / len;
            else if (end_b) k = 8 - (b * 8 + 4) / len;
            else k = 0;                                        /* a straight run: no staircase here */
            if (k <= 0) {
                out[x] = c;
                continue;
            }
            out[x] = mix(c, other, k);
            changed++;
        }
    }
    return changed;
}

uint32_t lx_smooth(const uint16_t *src, int src_stride, uint16_t *dst, int dst_stride, int w, int h)
{
    return lx_smooth_rows(src, src_stride, 0, dst, dst_stride, w, h, 0, h);
}
