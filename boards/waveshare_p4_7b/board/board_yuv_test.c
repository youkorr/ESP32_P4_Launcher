/*
 * Test build: how can this panel show frame buffers in YUV 4:2:2? Dark gradients show as rings in RGB565.
 * One trial per start, each followed by a restart on purpose, its picture numbered by white squares:
 *   1  the panel starts in YUV                2  the same with a 48 MHz pixel clock
 *   3  RGB565, switched live to YUV under the DSI host's pattern generator, and back
 *   4  the same with the frame DMA and the bridge stopped and started
 *   5  the same with the bridge reset as well
 * The two starts after that show the results as text, then the launcher. What is measured is stored after each
 * trial, and the count before it: whatever happens, the eighth start is a plain one.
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
#define TRIALS 5
#define RESULT_STARTS 2
/* To the console at once: the launcher keeps ESP_LOG for DevLink this early */
#define SAY(fmt, ...) esp_rom_printf("YUVTEST " fmt "\n", ##__VA_ARGS__)

extern const uint8_t jpg_start[] asm("_binary_yuv_test_jpg_start");
extern const uint8_t jpg_end[] asm("_binary_yuv_test_jpg_end");

typedef struct {
    uint8_t started, done;
    uint8_t reason;                     /* why the start after an unfinished trial */
    int8_t order;                       /* the JPEG engine's, -1: not found */
    int16_t err_yuv, err_back;
    uint32_t jpeg_us;
    board_panel_health_t yuv, back;
} trial_t;

static struct { uint8_t starts; trial_t t[TRIALS]; } s_r;
static int s_now;

static bool store(void)
{
    nvs_handle_t n;
    if (nvs_open("yuvtest3", NVS_READWRITE, &n) != ESP_OK) return false;
    bool ok = nvs_set_blob(n, "r", &s_r, sizeof(s_r)) == ESP_OK && nvs_commit(n) == ESP_OK;
    nvs_close(n);
    return ok;
}

bool board_yuv_test_begin(bool *yuv, int *mhz)
{
    nvs_handle_t n;
    size_t len = sizeof(s_r);
    if (nvs_open("yuvtest3", NVS_READWRITE, &n) != ESP_OK) return false;
    if (nvs_get_blob(n, "r", &s_r, &len) != ESP_OK || len != sizeof(s_r)) memset(&s_r, 0, sizeof(s_r));
    nvs_close(n);
    s_now = s_r.starts;
    SAY("start %d, reset reason %d", s_now + 1, esp_reset_reason());
    if (s_now >= TRIALS + RESULT_STARTS) return false;
    if (s_now > 0 && s_now <= TRIALS && !s_r.t[s_now - 1].done) s_r.t[s_now - 1].reason = esp_reset_reason();
    s_r.starts++;
    if (s_now < TRIALS) s_r.t[s_now].started = 1;
    if (!store()) return false;
    *yuv = s_now < 2;
    if (s_now == 1) *mhz = 48;
    return true;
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

static void say(const char *what, int err, const board_panel_health_t *m)
{
    SAY("trial %d %s: err 0x%x, %u.%u/s, missed %u, fifo %u", s_now + 1, what, err, m->fps10 / 10, m->fps10 % 10,
        m->missed, m->fifo);
}

static void results(void)
{
    static const char *const names[TRIALS] = { "1 START 52 MHz", "2 START 48 MHz", "3 LIVE PATTERN", "4 LIVE RESTART",
                                               "5 LIVE RESET" };
    lx_canvas_t c;
    char line[80];
    lx_canvas_init(&c, bsp_display_fb(1), W, H, 180);
    lx_fill(&c, 0, 0, W, H, 0);
    lx_text(&c, 24, 16, "YUV TEST 3 - RESULTS (photo please)", 0xFFFF, 3);
    for (int i = 0; i < TRIALS; i++) {
        const trial_t *t = &s_r.t[i];
        int y = 84 + i * 96;
        bool good = t->done && !t->err_yuv && !t->yuv.missed && t->yuv.fps10 > 400;
        lx_text(&c, 24, y, names[i], good ? LX_RGB(80, 255, 80) : LX_RGB(255, 90, 90), 2);
        if (!t->done) {
            snprintf(line, sizeof(line), t->started ? "NOT FINISHED, reset reason %d" : "NOT RUN", t->reason);
            lx_text(&c, 300, y, line, 0xFFFF, 2);
            continue;
        }
        snprintf(line, sizeof(line), "YUV err %x  %u.%u/s  miss %u  fifo %u", t->err_yuv, t->yuv.fps10 / 10,
                 t->yuv.fps10 % 10, t->yuv.missed, t->yuv.fifo);
        lx_text(&c, 300, y, line, 0xFFFF, 2);
        if (i < 2) continue;
        snprintf(line, sizeof(line), "RGB err %x  %u.%u/s  miss %u  fifo %u", t->err_back, t->back.fps10 / 10,
                 t->back.fps10 % 10, t->back.missed, t->back.fifo);
        lx_text(&c, 300, y + 32, line, 0xFFFF, 2);
        snprintf(line, sizeof(line), "JPEG %u us  order %d", (unsigned)t->jpeg_us, t->order);
        lx_text(&c, 300, y + 60, line, LX_RGB(150, 150, 150), 1);
    }
    show(1, 40000);
}

void board_yuv_test(void)
{
    if (s_now >= TRIALS) {
        results();
        return;
    }
    trial_t *t = &s_r.t[s_now];
    const int uyvy = LCD_YUV422_PACK_ORDER_UYVY;
    tp_draw_uyvy((uint8_t *)bsp_display_fb(1), W, H, s_now + 1);
    if (s_now < 2) {
        show(1, 0);
        board_panel_measure(&t->yuv);
        say("YUV", 0, &t->yuv);
        vTaskDelay(pdMS_TO_TICKS(4000));
    } else {
        int how = s_now - 2 + PANEL_SWITCH_PATTERN;
        t->order = decode(bsp_display_fb(2), &t->jpeg_us);
        t->err_yuv = board_panel_switch(true, uyvy, how);
        show(1, 0);
        board_panel_measure(&t->yuv);
        say("YUV", t->err_yuv, &t->yuv);
        vTaskDelay(pdMS_TO_TICKS(4000));
        if (t->order >= 0) {            /* the engine's picture, without squares */
            bsp_display_backlight(0);
            board_panel_order(t->order);
            show(2, 4000);
        }
        tp_draw_565(bsp_display_fb(0), W, H, s_now + 1);
        t->err_back = board_panel_switch(false, 0, how);
        show(0, 0);
        board_panel_measure(&t->back);
        say("RGB", t->err_back, &t->back);
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
    t->done = 1;
    store();
    bsp_display_backlight(0);
    esp_restart();
}
