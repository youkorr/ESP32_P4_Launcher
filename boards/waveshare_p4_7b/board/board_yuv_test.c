/*
 * Test build: does this panel take frame buffers in YUV 4:2:2? Dark gradients show as rings in RGB565.
 * Four pictures of 8 s at the first three starts after flashing, numbered by white squares:
 *   1  RGB565, as usual
 *   2  YUV 4:2:2, panel made anew. Left half in full range, right half in limited range
 *   3  RGB565 again, switched without making the panel anew
 *   4  YUV 4:2:2, switched the same way, picture decoded by the JPEG engine
 * then a new RGB565 panel for the launcher. The count is stored before the test: a black screen or a crash
 * ends with the fourth start at the latest.
 */
#include "board_internal.h"
#include "board_pins.h"
#include "yuv_test_picture.h"

#include <string.h>
#include "bsp.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_cache.h"
#include "esp_lcd_types.h"
#include "hal/lcd_types.h"
#include "driver/jpeg_decode.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "yuv_test";

#define W BOARD_LCD_H_RES
#define H BOARD_LCD_V_RES
#define STARTS 3
#define SHOW_MS 8000

extern const uint8_t jpg_start[] asm("_binary_yuv_test_jpg_start");
extern const uint8_t jpg_end[] asm("_binary_yuv_test_jpg_end");

static bool wanted(void)
{
    nvs_handle_t n;
    uint8_t count = 0;
    if (nvs_open("yuvtest", NVS_READWRITE, &n) != ESP_OK) return false;
    nvs_get_u8(n, "starts", &count);
    bool go = count < STARTS && nvs_set_u8(n, "starts", count + 1) == ESP_OK && nvs_commit(n) == ESP_OK;
    nvs_close(n);
    return go;
}

static void show(int fb, int step)
{
    esp_err_t e = bsp_display_show(fb);
    vTaskDelay(pdMS_TO_TICKS(120));
    bsp_display_backlight(100);
    ESP_LOGI(TAG, "picture %d: %s", step, esp_err_to_name(e));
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
    ESP_LOGI(TAG, "blue pair: %u %u %u %u (U at %d, V at %d)", p[0], p[1], p[2], p[3], u, v);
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
        ESP_LOGI(TAG, "JPEG to YUV 4:2:2: %s, %u bytes, %.2f ms", esp_err_to_name(e), (unsigned)got,
                 (esp_timer_get_time() - t) / 1000.0);
        if (e == ESP_OK) order = pack_order((const uint8_t *)&fb[(H - 1 - TP_BLUE_Y) * W + ((W - 1 - TP_BLUE_X) & ~1)]);
    }
    if (dec) jpeg_del_decoder_engine(dec);
    free(in);
    return order;
}

void board_yuv_test(void)
{
    if (!wanted()) return;
    esp_err_t e;
    tp_draw_565(bsp_display_fb(0), W, H, 1);
    show(0, 1);

    e = board_panel_renew(true, LCD_YUV422_PACK_ORDER_UYVY);
    ESP_LOGI(TAG, "new YUV panel: %s", esp_err_to_name(e));
    if (e == ESP_OK) {
        tp_draw_uyvy((uint8_t *)bsp_display_fb(0), W, H, 2);
        show(0, 2);

        tp_draw_565(bsp_display_fb(1), W, H, 3);
        e = board_panel_switch(false, 0);
        ESP_LOGI(TAG, "switch to RGB565: %s", esp_err_to_name(e));
        show(1, 3);

        int order = decode(bsp_display_fb(2));
        if (order < 0) {                /* our own picture then, with its half in limited range */
            tp_draw_uyvy((uint8_t *)bsp_display_fb(2), W, H, 4);
            order = LCD_YUV422_PACK_ORDER_UYVY;
        }
        e = board_panel_switch(true, order);
        ESP_LOGI(TAG, "switch to YUV, order %d: %s", order, esp_err_to_name(e));
        show(2, 4);
    }
    e = board_panel_renew(false, 0);    /* the frame buffers come back black */
    ESP_LOGI(TAG, "RGB565 panel for the launcher: %s", esp_err_to_name(e));
    if (e != ESP_OK) esp_restart();
    bsp_display_show(0);
    vTaskDelay(pdMS_TO_TICKS(60));
    bsp_display_backlight(100);
}
