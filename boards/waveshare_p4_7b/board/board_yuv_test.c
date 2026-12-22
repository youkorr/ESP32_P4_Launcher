/*
 * Test build: switching the panel live between frame buffers in RGB565 (rings in dark gradients) and YUV 4:2:2.
 * One method per start, each followed by a restart on purpose, its pictures numbered by white squares:
 *   1  bus, bridge and panel made again as at power-on
 *   2  the DPI panel made again, with a bridge reset
 *   3  the same panel, once the bridge has given out the pixels it still held
 * Each shows: the picture in YUV, the same from the JPEG engine (no squares), the picture in RGB565, then switches
 * ten times in the dark and shows the picture in YUV again. The two starts after that show the results as text,
 * then the launcher. The count is stored before each trial: whatever happens, the sixth start is a plain one.
 */
#include "board_internal.h"
#include "board_pins.h"
#include "yuv_test_picture.h"

#include <stdio.h>
#include <string.h>
#include "bsp.h"
#include "lx_gfx.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "hal/lcd_types.h"
#include "driver/jpeg_decode.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define W BOARD_LCD_H_RES
#define H BOARD_LCD_V_RES
#define TRIALS 3
#define RESULT_STARTS 2
#define TIMES 10
/* To the console at once: the launcher keeps ESP_LOG for DevLink this early */
#define SAY(fmt, ...) esp_rom_printf("YUVTEST " fmt "\n", ##__VA_ARGS__)

extern const uint8_t jpg_start[] asm("_binary_yuv_test_jpg_start");
extern const uint8_t jpg_end[] asm("_binary_yuv_test_jpg_end");

typedef struct {
    uint8_t started, done;
    uint8_t reason;                     /* why the start after an unfinished trial */
    uint8_t switches, slow;             /* done, and of those how many without frames */
    int8_t order;                       /* the JPEG engine's, -1: not found */
    int err;
    int yuv, back, last;                /* frames a second, in tenths */
    int left, ms;                       /* most left in the bridge, longest switch */
    uint32_t jpeg_us;
} trial_t;

static struct { uint8_t starts; trial_t t[TRIALS]; } s_r;
static int s_now;

static bool store(void)
{
    nvs_handle_t n;
    if (nvs_open("yuvtest4", NVS_READWRITE, &n) != ESP_OK) return false;
    bool ok = nvs_set_blob(n, "r", &s_r, sizeof(s_r)) == ESP_OK && nvs_commit(n) == ESP_OK;
    nvs_close(n);
    return ok;
}

bool board_yuv_test_begin(void)
{
    nvs_handle_t n;
    size_t len = sizeof(s_r);
    if (nvs_open("yuvtest4", NVS_READWRITE, &n) != ESP_OK) return false;
    if (nvs_get_blob(n, "r", &s_r, &len) != ESP_OK || len != sizeof(s_r)) memset(&s_r, 0, sizeof(s_r));
    nvs_close(n);
    s_now = s_r.starts;
    SAY("start %d, reset reason %d", s_now + 1, esp_reset_reason());
    if (s_now >= TRIALS + RESULT_STARTS) return false;
    if (s_now > 0 && s_now <= TRIALS && !s_r.t[s_now - 1].done) s_r.t[s_now - 1].reason = esp_reset_reason();
    s_r.starts++;
    if (s_now < TRIALS) s_r.t[s_now].started = 1;
    return store();
}

static void show(int fb, int ms)
{
    bsp_display_show(fb);
    vTaskDelay(pdMS_TO_TICKS(100));
    bsp_display_backlight(100);
    vTaskDelay(pdMS_TO_TICKS(ms));
}

/* Where the engine puts U and V, read in the blue bar (Y 29, U 255, V 107) */
static int pack_order(const uint8_t *p)
{
    int u = -1, v = -1;
    for (int i = 0; i < 4; i++) {
        if (p[i] > 200) u = i;
        else if (p[i] > 75 && p[i] < 140) v = i;
    }
    SAY("blue pair: %u %u %u %u (U at %d, V at %d)", p[0], p[1], p[2], p[3], u, v);
    if (u == 0 && v == 2) return LCD_YUV422_PACK_ORDER_UYVY;
    if (u == 2 && v == 0) return LCD_YUV422_PACK_ORDER_VYUY;
    if (u == 1 && v == 3) return LCD_YUV422_PACK_ORDER_YUYV;
    if (u == 3 && v == 1) return LCD_YUV422_PACK_ORDER_YVYU;
    return -1;
}

static int decode(uint16_t *fb, uint32_t *us)
{
    size_t len = jpg_end - jpg_start, room = 0;
    jpeg_decoder_handle_t dec = NULL;
    jpeg_decode_engine_cfg_t ec = { .timeout_ms = 100 };
    jpeg_decode_memory_alloc_cfg_t mc = { .buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER };
    uint8_t *in = jpeg_alloc_decoder_mem(len, &mc, &room);
    int order = -1;
    if (in && jpeg_new_decoder_engine(&ec, &dec) == ESP_OK) {
        memcpy(in, jpg_start, len);
        jpeg_decode_cfg_t c = { .output_format = JPEG_DECODE_OUT_FORMAT_YUV422, .conv_std = JPEG_YUV_RGB_CONV_STD_BT601 };
        uint32_t got = 0;
        int64_t t = esp_timer_get_time();
        esp_err_t e = jpeg_decoder_process(dec, &c, in, len, (uint8_t *)fb, W * H * 2, &got);
        *us = esp_timer_get_time() - t;
        SAY("JPEG to YUV 4:2:2: %s, %u bytes, %u us", esp_err_to_name(e), (unsigned)got, (unsigned)*us);
        if (e == ESP_OK) order = pack_order((const uint8_t *)&fb[(H - 1 - TP_BLUE_Y) * W + ((W - 1 - TP_BLUE_X) & ~1)]);
    }
    if (dec) jpeg_del_decoder_engine(dec);
    free(in);
    return order;
}

static void results(void)
{
    static const char *const names[TRIALS] = { "1 ALL AGAIN", "2 PANEL AGAIN", "3 DRAINED" };
    lx_canvas_t c;
    char line[80];
    lx_canvas_init(&c, bsp_display_fb(1), W, H, 180);
    lx_fill(&c, 0, 0, W, H, 0);
    lx_text(&c, 24, 16, "YUV TEST 4 - RESULTS (photo please)", 0xFFFF, 3);
    for (int i = 0; i < TRIALS; i++) {
        const trial_t *t = &s_r.t[i];
        int y = 96 + i * 160;
        bool runs = t->done && !t->err && !t->slow && t->yuv > 400 && t->back > 400 && t->last > 400;
        lx_text(&c, 24, y, names[i], runs ? 0xFFFF : LX_RGB(255, 90, 90), 2);
        if (!t->done) {
            snprintf(line, sizeof(line), t->started ? "NOT FINISHED, reset reason %d" : "NOT RUN", t->reason);
            lx_text(&c, 280, y, line, 0xFFFF, 2);
            y += 36;
        }
        snprintf(line, sizeof(line), "err %x  YUV %d  RGB %d  YUV %d", t->err, t->yuv / 10, t->back / 10, t->last / 10);
        lx_text(&c, 280, y, line, 0xFFFF, 2);
        snprintf(line, sizeof(line), "switches %d, bad %d, %d ms, left %d", t->switches, t->slow, t->ms, t->left);
        lx_text(&c, 280, y + 36, line, 0xFFFF, 2);
        snprintf(line, sizeof(line), "JPEG %u us, order %d", (unsigned)t->jpeg_us, t->order);
        lx_text(&c, 280, y + 72, line, LX_RGB(150, 150, 150), 1);
    }
    show(1, 40000);
}

/* false: the panel is gone, and its frame buffers */
static bool turn(trial_t *t, bool yuv)
{
    int left = 0;
    int64_t t0 = esp_timer_get_time();
    esp_err_t e = board_panel_switch(yuv, s_now, &left);
    int ms = (int)((esp_timer_get_time() - t0) / 1000);
    t->switches++;
    if (left > t->left) t->left = left;
    if (ms > t->ms) t->ms = ms;
    int rate = e == ESP_OK ? board_panel_rate(200) : 0;
    if (rate < 400) t->slow++;
    SAY("trial %d switch %d to %s: err 0x%x, %d ms, left %d, %d/s", s_now + 1, t->switches, yuv ? "YUV" : "RGB", e, ms,
        left, rate / 10);
    if (e != ESP_OK) t->err = e;
    return e == ESP_OK;
}

static bool yuv_picture(trial_t *t, int *rate)
{
    if (!turn(t, true)) return false;
    tp_draw_uyvy((uint8_t *)bsp_display_fb(1), W, H, s_now + 1);
    show(1, 0);
    *rate = board_panel_rate(1000);
    vTaskDelay(pdMS_TO_TICKS(3500));
    bsp_display_backlight(0);
    return true;
}

static void trial(trial_t *t)
{
    if (!yuv_picture(t, &t->yuv)) return;
    t->order = decode(bsp_display_fb(2), &t->jpeg_us);
    if (t->order >= 0) {                /* the engine's picture, without squares */
        board_panel_order(t->order);
        show(2, 3500);
    }
    if (!turn(t, false)) return;
    tp_draw_565(bsp_display_fb(0), W, H, s_now + 1);
    show(0, 0);
    t->back = board_panel_rate(1000);
    vTaskDelay(pdMS_TO_TICKS(2500));
    for (int i = 0; i < TIMES; i++)
        if (!turn(t, !(i & 1))) return;
    yuv_picture(t, &t->last);
}

void board_yuv_test(void)
{
    if (s_now >= TRIALS) {
        results();
        return;
    }
    trial(&s_r.t[s_now]);
    s_r.t[s_now].done = 1;
    store();
    bsp_display_backlight(0);
    esp_restart();
}
