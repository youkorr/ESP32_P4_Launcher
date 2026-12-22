/*
 * Test build: does this panel take frame buffers in YUV 4:2:2? Dark gradients show as rings in RGB565.
 * Pictures of 10 s, numbered by white squares, at the first starts after flashing:
 *   first start:   1  YUV 4:2:2 from the panel's start. Left half in full range, right half in limited range.
 *                     Then a restart, on purpose
 *   second start:  2  RGB565, as usual
 *                  3  YUV 4:2:2, switched live, picture decoded by the JPEG engine
 *                  4  RGB565, switched back live, and on to the launcher
 * twice over (four starts). The count is stored before each part: whatever happens, the fifth start is a plain one.
 */
#include "board_internal.h"
#include "board_pins.h"
#include "yuv_test_picture.h"

#include <string.h>
#include "bsp.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_cache.h"
#include "esp_lcd_types.h"
#include "hal/lcd_types.h"
#include "driver/jpeg_decode.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define W BOARD_LCD_H_RES
#define H BOARD_LCD_V_RES
#define STARTS 4
#define SHOW_MS 10000
/* To the console at once: the launcher keeps ESP_LOG for DevLink this early */
#define SAY(fmt, ...) esp_rom_printf("YUVTEST " fmt "\n", ##__VA_ARGS__)

extern const uint8_t jpg_start[] asm("_binary_yuv_test_jpg_start");
extern const uint8_t jpg_end[] asm("_binary_yuv_test_jpg_end");

int board_yuv_test_stage(void)
{
    nvs_handle_t n;
    uint8_t count = 0;
    if (nvs_open("yuvtest2", NVS_READWRITE, &n) != ESP_OK) return 0;
    nvs_get_u8(n, "starts", &count);
    bool go = count < STARTS && nvs_set_u8(n, "starts", count + 1) == ESP_OK && nvs_commit(n) == ESP_OK;
    nvs_close(n);
    SAY("start %u, reset reason %d, %s", count + 1, esp_reset_reason(), go ? "test" : "no test");
    return go ? count % 2 + 1 : 0;
}

static void show(int fb, int step)
{
    esp_err_t e = bsp_display_show(fb);
    vTaskDelay(pdMS_TO_TICKS(120));
    bsp_display_backlight(100);
    SAY("picture %d: %s", step, esp_err_to_name(e));
    vTaskDelay(pdMS_TO_TICKS(SHOW_MS));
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

static int decode(uint16_t *fb)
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
        SAY("JPEG to YUV 4:2:2: %s, %u bytes, %d us", esp_err_to_name(e), (unsigned)got,
            (int)(esp_timer_get_time() - t));
        if (e == ESP_OK) order = pack_order((const uint8_t *)&fb[(H - 1 - TP_BLUE_Y) * W + ((W - 1 - TP_BLUE_X) & ~1)]);
    }
    if (dec) jpeg_del_decoder_engine(dec);
    free(in);
    return order;
}

void board_yuv_test(int stage)
{
    if (stage == 1) {
        tp_draw_uyvy((uint8_t *)bsp_display_fb(0), W, H, 1);
        show(0, 1);
        SAY("restart on purpose");
        bsp_display_backlight(0);
        esp_restart();
    }
    tp_draw_565(bsp_display_fb(1), W, H, 2);
    show(1, 2);

    int order = decode(bsp_display_fb(2));
    if (order < 0) {                    /* our own picture then, with its half in limited range */
        tp_draw_uyvy((uint8_t *)bsp_display_fb(2), W, H, 3);
        order = LCD_YUV422_PACK_ORDER_UYVY;
    }
    esp_err_t e = board_panel_switch(true, order);
    SAY("switch to YUV, order %d: %s", order, esp_err_to_name(e));
    show(2, 3);

    tp_draw_565(bsp_display_fb(0), W, H, 4);
    e = board_panel_switch(false, 0);
    SAY("switch to RGB565: %s", esp_err_to_name(e));
    show(0, 4);
    SAY("done");
}
