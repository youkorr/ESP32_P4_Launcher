/* EK79007 1024x600; timings and commands match the user's ESPHome model.
 * Native orientation for initial network diagnostics: no extra rotation/copy.
 * ESP-IDF 6.1.1 DPI API, three native RGB565 buffers, inverted PWM.
 */
#include "board_internal.h"
#include "board_pins.h"
#include <string.h>
#include "esp_log.h"
#include "esp_check.h"
#include "esp_cache.h"
#include "esp_ldo_regulator.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
static const char *TAG = "bsp_disp";
#define NUM_FBS 3
static esp_lcd_panel_handle_t s_panel;
static uint16_t *s_fbs[NUM_FBS];
static int s_visible;
static volatile bool s_flip_pending, s_scan_off;
static int s_backlight = 100;
static SemaphoreHandle_t s_vsync;
static bool IRAM_ATTR on_refresh_done(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *edata, void *ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_vsync, &woken);
    return woken == pdTRUE;
}
esp_err_t bsp_display_init(void)
{
    if (s_panel) return ESP_OK;
    ledc_timer_config_t timer = { .speed_mode=LEDC_LOW_SPEED_MODE, .duty_resolution=LEDC_TIMER_10_BIT,
        .timer_num=LEDC_TIMER_0, .freq_hz=1000, .clk_cfg=LEDC_AUTO_CLK };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "PWM timer");
    ledc_channel_config_t pwm = { .gpio_num=BOARD_LCD_BL_GPIO, .speed_mode=LEDC_LOW_SPEED_MODE,
        .channel=LEDC_CHANNEL_0, .timer_sel=LEDC_TIMER_0, .duty=1023 };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&pwm), TAG, "PWM channel");
    esp_ldo_channel_handle_t ldo = NULL;
    esp_ldo_channel_config_t power = { .chan_id=3, .voltage_mv=2500 };
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&power, &ldo), TAG, "DSI PHY");
    esp_lcd_dsi_bus_handle_t bus;
    esp_lcd_dsi_bus_config_t bus_cfg = { .bus_id=0, .num_data_lanes=2,
        .phy_clk_src=MIPI_DSI_PHY_CLK_SRC_DEFAULT, .lane_bit_rate_mbps=900 };
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus_cfg, &bus), TAG, "DSI bus");
    esp_lcd_panel_io_handle_t io;
    esp_lcd_dbi_io_config_t dbi = { .virtual_channel=0, .lcd_cmd_bits=8, .lcd_param_bits=8 };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(bus, &dbi, &io), TAG, "DBI");
    esp_lcd_dpi_panel_config_t dpi = { .dpi_clk_src=MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz=52, .virtual_channel=0,
        .in_color_format=LCD_COLOR_FMT_RGB565,
        .out_color_format=LCD_COLOR_FMT_RGB565,
        .num_fbs=NUM_FBS,
        .video_timing={ .h_size=1024, .v_size=600, .hsync_pulse_width=10, .hsync_back_porch=160,
            .hsync_front_porch=160, .vsync_pulse_width=1, .vsync_back_porch=23, .vsync_front_porch=12 } };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_dpi(bus, &dpi, &s_panel), TAG, "DPI");
    gpio_config_t rst = { .pin_bit_mask=1ULL<<BOARD_LCD_RST, .mode=GPIO_MODE_OUTPUT };
    ESP_RETURN_ON_ERROR(gpio_config(&rst), TAG, "LCD reset");
    gpio_set_level(BOARD_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level(BOARD_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level(BOARD_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));
    static const uint8_t cmds[][2] = {{0x80,0x8B},{0x81,0x78},{0x82,0x84},{0x83,0x88},
        {0x84,0xA8},{0x85,0xE3},{0x86,0x88},{0xB2,0x10},{0x3A,0x55}};
    for (size_t i=0; i<sizeof(cmds)/sizeof(cmds[0]); ++i)
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, cmds[i][0], &cmds[i][1], 1), TAG, "EK79007 init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, 0x11, NULL, 0), TAG, "sleep out");
    vTaskDelay(pdMS_TO_TICKS(120));
    s_vsync = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(s_vsync, ESP_ERR_NO_MEM, TAG, "VSYNC");
    esp_lcd_dpi_panel_event_callbacks_t cbs = { .on_frame_buf_complete=on_refresh_done };
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_register_event_callbacks(s_panel, &cbs, NULL), TAG, "VSYNC callback");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "DPI start");
    void *fb0=NULL, *fb1=NULL, *fb2=NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(s_panel, NUM_FBS, &fb0, &fb1, &fb2), TAG, "framebuffers");
    s_fbs[0]=fb0; s_fbs[1]=fb1; s_fbs[2]=fb2;
    for (int i=0;i<NUM_FBS;++i) {
        memset(s_fbs[i],0,1024*600*2);
        esp_cache_msync(s_fbs[i],1024*600*2,ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    }
    ESP_RETURN_ON_ERROR(bsp_display_show(0), TAG, "initial frame");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, 0x29, NULL, 0), TAG, "display on");
    bsp_display_backlight(100);
    board_set_cap(BSP_CAP_DISPLAY);
    ESP_LOGI(TAG, "EK79007 1024x600 RGB565 native DPI triple buffering (Ortho Game60)");
    return ESP_OK;
}

int bsp_display_fb_count(void)
{
    return s_panel ? NUM_FBS : 0;
}

uint16_t *bsp_display_fb(int index)
{
    return (s_panel && index >= 0 && index < NUM_FBS) ? s_fbs[index] : NULL;
}

esp_err_t bsp_display_show(int index)
{
    if (!s_panel || index < 0 || index >= NUM_FBS) return ESP_ERR_INVALID_ARG;
    /* Passing one of the driver's own framebuffers makes it switch scan-out to
     * that buffer (after a cache write-back) instead of copying. */
    esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, 0, 0, BOARD_LCD_H_RES, BOARD_LCD_V_RES, s_fbs[index]);
    if (err == ESP_OK) {
        s_visible = index;
        xSemaphoreTake(s_vsync, 0);
        s_flip_pending = true;
    }
    return err;
}

bool bsp_display_wait_flip(uint32_t timeout_ms)
{
    if (s_scan_off) s_flip_pending = false;     /* nothing is scanned out */
    if (!s_flip_pending) return true;
    bool ok = xSemaphoreTake(s_vsync, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
    if (ok) s_flip_pending = false;
    return ok;
}

int bsp_display_visible(void)
{
    return s_visible;
}

bool bsp_display_wait_vsync(uint32_t timeout_ms)
{
    if (!s_vsync) return false;
    if (s_scan_off) {
        vTaskDelay(pdMS_TO_TICKS(16));
        return true;
    }
    xSemaphoreTake(s_vsync, 0);     /* drop a stale edge */
    return xSemaphoreTake(s_vsync, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void bsp_display_backlight(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    s_backlight = percent;
    if (s_scan_off) return;                     /* comes back with the scan-out */
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1023 - 1023 * percent / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

/* The DSI host's pattern generator takes over and the bridge stops pulling pixels, so the frame DMA
 * stops reading PSRAM; turning it back on resumes the frame buffers. Backlight off meanwhile. */
esp_err_t bsp_display_scanout(bool on)
{
    if (!s_panel) return ESP_ERR_INVALID_STATE;
    if (on != s_scan_off) return ESP_OK;
    if (!on) {
        int bl = s_backlight;
        bsp_display_backlight(0);
        s_backlight = bl;
        s_scan_off = true;
        return esp_lcd_dpi_panel_set_pattern(s_panel, MIPI_DSI_PATTERN_BAR_HORIZONTAL);
    }
    esp_err_t e = esp_lcd_dpi_panel_set_pattern(s_panel, MIPI_DSI_PATTERN_NONE);
    s_scan_off = false;
    xSemaphoreTake(s_vsync, 0);
    bsp_display_backlight(s_backlight);
    return e;
}
