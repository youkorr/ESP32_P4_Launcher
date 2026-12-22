/*
 * BSP display — EK79007 1024x600 MIPI-DSI panel (2 lanes), triple-buffered DPI, RGB565.
 * Three framebuffers: lx_comp draws the next picture while the panel still scans the last one.
 * Mounted upside down in the board: bsp_info's display_rot = 180 turns the picture.
 * Init commands, timing and the active-low backlight from Mallow's (youkorr) port, which ran on the
 * board (the panel's own init table, esp_lcd_ek79007's default, plus COLMOD 0x55 for RGB565).
 */
#include "board_internal.h"
#include "board_pins.h"

#include <string.h>
#include "esp_log.h"
#include "esp_check.h"
#include "esp_cache.h"
#include "esp_ldo_regulator.h"
#include "esp_timer.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_interface.h"
#include "esp_private/dw_gdma.h"
#include "esp_private/periph_ctrl.h"
#include "hal/mipi_dsi_ll.h"
#include "hal/mipi_dsi_host_ll.h"
#include "hal/mipi_dsi_brg_ll.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "bsp_disp";

#define NUM_FBS 3

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_dsi_bus_handle_t s_bus;
static esp_lcd_panel_io_handle_t s_io;
static uint16_t *s_fbs[NUM_FBS];
static int s_visible;
static volatile bool s_flip_pending, s_scan_off;
static int s_backlight = 100;
static SemaphoreHandle_t s_vsync;
static volatile uint32_t s_frames;

static bool IRAM_ATTR on_refresh_done(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *edata,
                                      void *user_ctx)
{
    BaseType_t woken = pdFALSE;
    s_frames++;
    xSemaphoreGiveFromISR(s_vsync, &woken);
    return woken == pdTRUE;
}

static void backlight_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 1000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&t);
    ledc_channel_config_t c = {
        .gpio_num = BOARD_LCD_BL_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 1023,                   /* active low: off */
    };
    ledc_channel_config(&c);
}

/* RGB565 all the way, or (yuv) frame buffers in YUV 4:2:2 that the DSI bridge turns into 24-bit RGB: also
 * 2 bytes per pixel, but 8 bits of luma instead of 5 or 6 per colour. */
static esp_err_t panel_new(bool yuv)
{
    esp_lcd_dpi_panel_config_t dpi_cfg = {
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = BOARD_PCLK_MHZ,
        .virtual_channel = 0,
        .pixel_format = LCD_COLOR_PIXEL_FORMAT_RGB565,
        .in_color_format = yuv ? LCD_COLOR_FMT_YUV422 : 0,
        .out_color_format = yuv ? LCD_COLOR_FMT_RGB888 : 0,
        .num_fbs = NUM_FBS,
        .video_timing = {
            .h_size = BOARD_LCD_H_RES,
            .v_size = BOARD_LCD_V_RES,
            .hsync_pulse_width = BOARD_HPW,
            .hsync_back_porch = BOARD_HBP,
            .hsync_front_porch = BOARD_HFP,
            .vsync_pulse_width = BOARD_VPW,
            .vsync_back_porch = BOARD_VBP,
            .vsync_front_porch = BOARD_VFP,
        },
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_dpi(s_bus, &dpi_cfg, &s_panel), TAG, "DPI panel");
    if (yuv) board_panel_order(LCD_YUV422_PACK_ORDER_UYVY);
    return ESP_OK;
}

static esp_err_t panel_start(void)
{
    esp_lcd_dpi_panel_event_callbacks_t cbs = { .on_refresh_done = on_refresh_done };
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_register_event_callbacks(s_panel, &cbs, NULL), TAG, "callbacks");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "DPI start");

    void *fb0 = NULL, *fb1 = NULL, *fb2 = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(s_panel, NUM_FBS, &fb0, &fb1, &fb2), TAG, "fbs");
    s_fbs[0] = fb0;
    s_fbs[1] = fb1;
    s_fbs[2] = fb2;
    return ESP_OK;
}

/* The panel's own pixel format. Sent while the video runs, as the display-on command. */
static esp_err_t panel_colmod(bool yuv)
{
    uint8_t v = yuv ? 0x77 : 0x55;
    return esp_lcd_panel_io_tx_param(s_io, 0x3A, &v, 1);
}

void board_panel_order(int order)
{
    dsi_brg_dev_t *b = MIPI_DSI_LL_GET_BRG(0);
    mipi_dsi_brg_ll_set_yuv422_pack_order(b, order);
    mipi_dsi_brg_ll_set_yuv_convert_std(b, LCD_YUV_CONV_STD_BT601);
}

/* Bus, panel and first frames, as at power-on; the display-on command is left to the caller */
static esp_err_t display_up(bool yuv)
{
    esp_lcd_dsi_bus_config_t bus_cfg = {
        .bus_id = 0,
        .num_data_lanes = 2,
        .phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT,
        .lane_bit_rate_mbps = BOARD_DSI_LANE_MBPS,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus_cfg, &s_bus), TAG, "DSI bus");
    esp_lcd_dbi_io_config_t dbi_cfg = { .virtual_channel = 0, .lcd_cmd_bits = 8, .lcd_param_bits = 8 };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(s_bus, &dbi_cfg, &s_io), TAG, "DBI io");
    ESP_RETURN_ON_ERROR(panel_new(yuv), TAG, "DPI panel");

    gpio_config_t rst = { .pin_bit_mask = 1ULL << BOARD_LCD_RST, .mode = GPIO_MODE_OUTPUT };
    ESP_RETURN_ON_ERROR(gpio_config(&rst), TAG, "LCD reset");
    gpio_set_level(BOARD_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level(BOARD_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level(BOARD_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    static const uint8_t init[][2] = {
        { 0x80, 0x8B }, { 0x81, 0x78 }, { 0x82, 0x84 }, { 0x83, 0x88 }, { 0x84, 0xA8 },
        { 0x85, 0xE3 }, { 0x86, 0x88 }, { 0xB2, 0x10 },
    };
    for (size_t i = 0; i < sizeof(init) / sizeof(init[0]); i++)
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, init[i][0], &init[i][1], 1), TAG, "EK79007 init");
    ESP_RETURN_ON_ERROR(panel_colmod(yuv), TAG, "COLMOD");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, 0x11, NULL, 0), TAG, "sleep out");
    vTaskDelay(pdMS_TO_TICKS(120));
    return panel_start();
}

static void formats(bool yuv, int order)
{
    lcd_color_format_t out = yuv ? LCD_COLOR_FMT_RGB888 : LCD_COLOR_FMT_RGB565;
    dsi_brg_dev_t *b = MIPI_DSI_LL_GET_BRG(0);
    /* On chips before v3 the input and output calls share a field: output last */
    mipi_dsi_brg_ll_set_input_color_format(b, yuv ? LCD_COLOR_FMT_YUV422 : LCD_COLOR_FMT_RGB565);
    mipi_dsi_brg_ll_set_output_color_format(b, out, 0);
    if (yuv) board_panel_order(order);
    mipi_dsi_host_ll_dpi_set_color_coding(MIPI_DSI_LL_GET_HOST(0), out, 0);
}

/* The start of esp_lcd 5.5.6's struct esp_lcd_dpi_panel_t, for its DMA channel */
struct dpi_head {
    esp_lcd_panel_t base;
    esp_lcd_dsi_bus_handle_t bus;
    uint8_t virtual_channel, cur_fb_index, num_fbs;
    uint8_t *fbs[3];
    uint32_t h_pixels, v_pixels;
    size_t fb_size, bits_per_pixel;
    lcd_color_format_t in, out;
    dw_gdma_channel_handle_t dma_chan;
};

static dw_gdma_channel_handle_t panel_dma(void)
{
    const struct dpi_head *p = (const struct dpi_head *)s_panel;
    bool ok = p->bus == s_bus && p->num_fbs == NUM_FBS && p->fbs[0] == (uint8_t *)s_fbs[0] &&
              p->h_pixels == BOARD_LCD_H_RES && p->v_pixels == BOARD_LCD_V_RES && p->bits_per_pixel == 16;
    return ok ? p->dma_chan : NULL;
}

/* The frame DMA must not run when its panel goes: esp_lcd 5.5 frees the channel without stopping it.
 * Twice: its end-of-frame interrupt may have started it again meanwhile. */
static esp_err_t dma_stop(void)
{
    dw_gdma_channel_handle_t dma = panel_dma();
    ESP_RETURN_ON_FALSE(dma, ESP_ERR_NOT_SUPPORTED, TAG, "another esp_lcd");
    dw_gdma_channel_abort(dma);
    vTaskDelay(pdMS_TO_TICKS(2));
    dw_gdma_channel_abort(dma);
    return ESP_OK;
}

static void panel_del(void)
{
    esp_lcd_panel_del(s_panel);
    s_panel = NULL;
    memset(s_fbs, 0, sizeof(s_fbs));
}

/* The frame buffers are new ones after PANEL_SWITCH_FULL and _PANEL. Backlight left off. */
esp_err_t board_panel_switch(bool yuv, int how, int *left)
{
    dsi_brg_dev_t *b = MIPI_DSI_LL_GET_BRG(0);
    dsi_host_dev_t *h = MIPI_DSI_LL_GET_HOST(0);
    bsp_display_backlight(0);
    bsp_display_wait_vsync(100);
    mipi_dsi_brg_ll_enable_interrupt(b, MIPI_DSI_BRG_LL_EVENT_UNDERRUN, false);
    ESP_RETURN_ON_ERROR(dma_stop(), TAG, "DMA");
    if (how == PANEL_SWITCH_DRAIN) vTaskDelay(pdMS_TO_TICKS(40));       /* the panel takes what the bridge still holds */
    *left = mipi_dsi_brg_ll_get_fifo_depth(b);
    mipi_dsi_brg_ll_enable_dpi_output(b, false);
    mipi_dsi_brg_ll_update_dpi_config(b);
    mipi_dsi_host_ll_enable_video_mode(h, false);

    if (how == PANEL_SWITCH_FULL) {
        panel_del();
        esp_lcd_panel_io_del(s_io);
        esp_lcd_del_dsi_bus(s_bus);
        s_io = NULL;
        s_bus = NULL;
        ESP_RETURN_ON_ERROR(display_up(yuv), TAG, "display");
        return esp_lcd_panel_io_tx_param(s_io, 0x29, NULL, 0);
    }
    if (how == PANEL_SWITCH_PANEL) {
        panel_del();
        PERIPH_RCC_ATOMIC() {
            mipi_dsi_ll_reset_register(0);
        }
        ESP_RETURN_ON_ERROR(panel_colmod(yuv), TAG, "COLMOD");
        ESP_RETURN_ON_ERROR(panel_new(yuv), TAG, "DPI panel");
        return panel_start();
    }
    mipi_dsi_brg_ll_enable(b, false);
    formats(yuv, LCD_YUV422_PACK_ORDER_UYVY);
    ESP_RETURN_ON_ERROR(panel_colmod(yuv), TAG, "COLMOD");
    mipi_dsi_brg_ll_set_num_pixel_bits(b, BOARD_LCD_H_RES * BOARD_LCD_V_RES * 16);
    mipi_dsi_brg_ll_enable(b, true);
    mipi_dsi_brg_ll_update_dpi_config(b);
    mipi_dsi_brg_ll_clear_interrupt_status(b, MIPI_DSI_BRG_LL_EVENT_UNDERRUN);
    return esp_lcd_panel_init(s_panel);
}

/* Frames read a second, in tenths. It does not tell whether the picture is in its place. */
int board_panel_rate(int ms)
{
    uint32_t f0 = s_frames;
    int64_t t0 = esp_timer_get_time();
    vTaskDelay(pdMS_TO_TICKS(ms));
    return (int)((s_frames - f0) * 10000000LL / (esp_timer_get_time() - t0));
}

esp_err_t bsp_display_init(void)
{
    if (s_panel) return ESP_OK;
    bool test = board_yuv_test_begin();
    backlight_init();

    /* MIPI D-PHY power */
    esp_ldo_channel_handle_t ldo = NULL;
    esp_ldo_channel_config_t ldo_cfg = { .chan_id = BOARD_DSI_PHY_LDO_CHAN, .voltage_mv = BOARD_DSI_PHY_LDO_MV };
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo_cfg, &ldo), TAG, "DSI PHY LDO");

    s_vsync = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(s_vsync, ESP_ERR_NO_MEM, TAG, "vsync");
    ESP_RETURN_ON_ERROR(display_up(false), TAG, "panel");

    /* Black in every buffer before the backlight comes on (no white flash) */
    size_t bytes = BOARD_LCD_H_RES * BOARD_LCD_V_RES * 2;
    for (int i = 0; i < NUM_FBS; i++) {
        memset(s_fbs[i], 0, bytes);
        esp_cache_msync(s_fbs[i], bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    }
    bsp_display_show(0);
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, 0x29, NULL, 0), TAG, "display on");
    bsp_display_backlight(100);
    board_set_cap(BSP_CAP_DISPLAY);

    ESP_LOGI(TAG, "EK79007 %dx%d up, %d framebuffers: %p %p %p", BOARD_LCD_H_RES, BOARD_LCD_V_RES, NUM_FBS,
             s_fbs[0], s_fbs[1], s_fbs[2]);
    if (test) board_yuv_test();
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
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1023 - 1023 * percent / 100);   /* active low */
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

/* The DSI host's pattern generator takes over and the frame DMA stops reading PSRAM; turning it
 * back on resumes the frame buffers. Backlight off meanwhile. */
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
