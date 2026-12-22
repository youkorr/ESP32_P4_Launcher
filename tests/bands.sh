#!/bin/bash
# scale_banded() of components/lx_comp/lx_comp.c, as it is in the source, against a plain copy: a stand-in PPA
# turns and scales pictures on the PC. Sizes: what PortallRetro sends to a 1280x720 panel and smaller games.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp -d)
{ cat <<'C'
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define LX_CACHE_LINE 128
#define PPA_SCALE_Q 16
#define IRAM_ATTR
#define pdFALSE 0
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define MALLOC_CAP_INTERNAL 0
#define MALLOC_CAP_DMA 0
#define ESP_LOGW(tag, text, ...) puts("W " text)
#define ESP_LOGI(...) ((void)0)
#define TAG ""
typedef int BaseType_t; typedef int esp_err_t; typedef int *SemaphoreHandle_t;
typedef void *async_memcpy_handle_t; typedef int async_memcpy_event_t;
typedef struct { int backlog, dma_burst_size; } async_memcpy_config_t;
#define ASYNC_MEMCPY_DEFAULT_CONFIG() {0}
enum { ESP_OK, ESP_FAIL, ESP_ERR_NOT_SUPPORTED, ESP_ERR_TIMEOUT };
typedef enum { PPA_SRM_ROTATION_ANGLE_0, PPA_SRM_ROTATION_ANGLE_90, PPA_SRM_ROTATION_ANGLE_180, PPA_SRM_ROTATION_ANGLE_270 } ppa_srm_rotation_angle_t;
enum { PPA_TRANS_MODE_BLOCKING, PPA_TRANS_MODE_NON_BLOCKING };
typedef struct { struct { const void *buffer; int pic_w, pic_h, block_w, block_h, block_offset_x, block_offset_y; } in;
                 struct { void *buffer; int pic_w, pic_h, block_offset_x, block_offset_y; } out;
                 ppa_srm_rotation_angle_t rotation_angle; float scale_x, scale_y; int mode; } ppa_srm_oper_config_t;
typedef struct { int w, h; float sx, sy; } lx_surface_t;
static int strips; static SemaphoreHandle_t s_strip_done = &strips; static int s_srm, s_srm_strip = 1;
static SemaphoreHandle_t xSemaphoreCreateCounting(int m, int n) { (void)m; (void)n; return calloc(1, sizeof(int)); }
static int xSemaphoreTake(SemaphoreHandle_t s, int t) { (void)t; if (*s) { --*s; return 1; } return 0; }
static void xSemaphoreGiveFromISR(SemaphoreHandle_t s, BaseType_t *w) { (void)w; ++*s; }
static void *heap_caps_aligned_alloc(size_t a, size_t n, int c) { (void)c; return aligned_alloc(a, n); }
static void heap_caps_free(void *p) { free(p); }
static size_t heap_caps_get_free_size(int c) { (void)c; return 0; }
static bool strip_client(void) { return true; }
static bool esp_ptr_external_ram(const void *p) { (void)p; return true; }
static const char *esp_err_to_name(int e) { (void)e; return "?"; }
static int esp_async_memcpy_install_gdma_axi(const async_memcpy_config_t *c, async_memcpy_handle_t *h) { (void)c; *h = &strips; return 0; }
static int esp_async_memcpy(async_memcpy_handle_t h, void *d, void *s, size_t n, bool (*cb)(async_memcpy_handle_t, async_memcpy_event_t *, void *), void *a)
{ memcpy(d, s, n); cb(h, NULL, a); return 0; }
/* counter-clockwise, as the PPA; nearest pixel */
static int ppa_do_scale_rotate_mirror(int client, const ppa_srm_oper_config_t *o)
{
    int qx = o->scale_x * 16, qy = o->scale_y * 16, W = qx * o->in.block_w / 16, H = qy * o->in.block_h / 16;
    int side = o->rotation_angle & 1, ow = side ? H : W, oh = side ? W : H;
    if (o->out.block_offset_x < 0 || o->out.block_offset_y < 0 || o->out.block_offset_x + ow > o->out.pic_w ||
        o->out.block_offset_y + oh > o->out.pic_h) { puts("outside the framebuffer"); exit(1); }
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        uint16_t v = ((const uint16_t *)o->in.buffer)[(o->in.block_offset_y + y * 16 / qy) * o->in.pic_w + x * 16 / qx];
        int X = x, Y = y;
        switch (o->rotation_angle) {
        case PPA_SRM_ROTATION_ANGLE_90:  X = y;         Y = W - 1 - x; break;
        case PPA_SRM_ROTATION_ANGLE_180: X = W - 1 - x; Y = H - 1 - y; break;
        case PPA_SRM_ROTATION_ANGLE_270: X = H - 1 - y; Y = x;         break;
        default: break;
        }
        ((uint16_t *)o->out.buffer)[(o->out.block_offset_y + Y) * o->out.pic_w + o->out.block_offset_x + X] = v;
    }
    if (client) strips++;
    return 0;
}
C
sed -n '/^#define BAND_ROWS_MAX/,/^static lx_surface_t \*s_surface/p' components/lx_comp/lx_comp.c | sed '/^\/\* Bands or the plain copy/,$d'
cat <<'C'
int main(void)
{
    static const struct { int w, h, qx, qy; } sizes[] = { {1280,720,16,16}, {1024,576,20,20}, {960,544,21,21}, {640,480,24,24}, {320,240,48,48}, {512,360,40,32} };
    int banded = 0;
    for (unsigned i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) for (int rot = 0; rot < 4; rot++) {
        lx_surface_t s = { sizes[i].w, sizes[i].h, sizes[i].qx / 16.f, sizes[i].qy / 16.f };
        int W = scaled(sizes[i].qx, s.w), H = scaled(sizes[i].qy, s.h), side = rot & 1;
        int pw = side ? 720 : 1280, ph = side ? 1280 : 720;
        uint16_t *src = aligned_alloc(128, s.w * s.h * 2), *a = calloc(pw * ph, 2), *b = calloc(pw * ph, 2);
        for (int n = 0; n < s.w * s.h; n++) src[n] = rand() | 1;
        ppa_srm_oper_config_t op = { .in = { src, s.w, s.h, s.w, s.h, 0, 0 }, .rotation_angle = rot, .scale_x = s.sx, .scale_y = s.sy,
            .out = { a, pw, ph, (pw - (side ? H : W)) / 2, (ph - (side ? W : H)) / 2 } };
        ppa_do_scale_rotate_mirror(0, &op);
        op.out.buffer = b;
        int err = scale_banded(&s, (uint8_t *)src, &op);
        if (err == ESP_OK) {
            banded++;
            if (memcmp(a, b, pw * ph * 2)) { printf("DIFFERENT %dx%d turned %d\n", s.w, s.h, rot * 90); return 1; }
        }
        printf("%s %dx%d turned %d, bands of %d rows\n", err ? "plain" : "OK", s.w, s.h, rot * 90, s_band_rows);
        free(src); free(a); free(b);
    }
    return banded < 12;
}
C
} > "$out/bands.c"
cc -std=gnu11 -Wall -Wno-unused -Wno-format-extra-args -g -fsanitize=address,undefined -fno-sanitize=alignment -o "$out/bands" "$out/bands.c"
ASAN_OPTIONS=detect_leaks=0 "$out/bands"
