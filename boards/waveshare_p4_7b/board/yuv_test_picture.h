/* The test picture: a red to dark blue gradient, bars, and the picture's number as white squares.
 * Drawn turned by 180 degrees, as the panel is mounted. No ESP-IDF here: it also builds on a PC. */
#pragma once
#include <math.h>
#include <stdint.h>

#define TP_BARS_Y 500
#define TP_BLUE_X 480       /* inside the left half's blue bar, seen upright */
#define TP_BLUE_Y 550

static void tp_colour(int x, int y, int w, int h, int step, float c[3])
{
    static const uint8_t bars[8][3] = { {0, 0, 0}, {40, 40, 40}, {128, 128, 128}, {215, 215, 215}, {255, 255, 255},
                                        {255, 0, 0}, {0, 255, 0}, {0, 0, 255} };
    int half = w / 2;
    if (y >= TP_BARS_Y) {
        const uint8_t *b = bars[(x % half) * 8 / half];
        for (int i = 0; i < 3; i++) c[i] = b[i];
        return;
    }
    if (y >= 24 && y < 64 && x >= 24 && x < 24 + step * 60 && (x - 24) % 60 < 40) {
        c[0] = c[1] = c[2] = 255;
        return;
    }
    float dx = (x - half) / (w * .6f), dy = (y - TP_BARS_Y / 2) / (h * .6f), d = sqrtf(dx * dx + dy * dy);
    if (d > 1) d = 1;
    c[0] = 214 + (22 - 214) * d;
    c[1] = 28 + (8 - 28) * d;
    c[2] = 36 + (60 - 36) * d;
}

static void tp_draw_565(uint16_t *fb, int w, int h, int step)
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float c[3];
            tp_colour(x, y, w, h, step, c);
            fb[(h - 1 - y) * w + w - 1 - x] = ((int)c[0] >> 3) << 11 | ((int)c[1] >> 2) << 5 | (int)c[2] >> 3;
        }
}

static uint8_t tp_byte(float v)
{
    return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)(v + .5f);
}

/* BT.601. Left half: 0-255 as JPEG. Right half: 16-235 and 16-240 as video. */
static void tp_draw_uyvy(uint8_t *fb, int w, int h, int step)
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x += 2) {
            float a[3], b[3];
            tp_colour(x, y, w, h, step, a);
            tp_colour(x + 1, y, w, h, step, b);
            float ya = .299f * a[0] + .587f * a[1] + .114f * a[2], yb = .299f * b[0] + .587f * b[1] + .114f * b[2];
            float u = ((a[2] - ya) + (b[2] - yb)) / 2 / 1.772f, v = ((a[0] - ya) + (b[0] - yb)) / 2 / 1.402f;
            if (x >= w / 2) {
                ya = 16 + ya * 219 / 255;
                yb = 16 + yb * 219 / 255;
                u = u * 224 / 255;
                v = v * 224 / 255;
            }
            uint8_t *p = &fb[((h - 1 - y) * w + w - 2 - x) * 2];    /* turned: the right pixel of the pair comes first */
            p[0] = tp_byte(128 + u);
            p[1] = tp_byte(yb);
            p[2] = tp_byte(128 + v);
            p[3] = tp_byte(ya);
        }
}
