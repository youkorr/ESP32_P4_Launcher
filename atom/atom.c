/*
 * ATOM Lite: how strongly the dongle transmits, chosen with the button and shown by the light.
 *
 * The dongle sits right next to the screen's own Wi-Fi radio and both use 2.4 GHz. A speaker in the
 * same room needs far less than the +3 dBm the controller uses by default, and transmitting less
 * also asks less of the USB port.
 *
 *   blue -12 dBm (as shipped), green -6, yellow 0, violet +3 (the controller's own default)
 *
 * A press takes the next one; 1.5 s after the last press the dongle restarts with it, because the
 * power has to be set before anything is sent. It is kept in NVS.
 * Over the colour, a short flash every 2 s: red, the supply dropped too low at least once; white, the
 * firmware crashed. A press clears it. Steady red: the controller refused the power.
 */
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"
#include "esp_bt.h"
#include "esp_system.h"
#include "nvs.h"
#include "atom.h"

#define BUTTON GPIO_NUM_39          /* low when pressed; pulled up on the board */
#define LIGHT  GPIO_NUM_27          /* one SK6812 */
#define TICK   20                   /* ms */

enum { BAD_NONE, BAD_SUPPLY, BAD_CRASH };

static const struct { esp_power_level_t max; uint8_t grb[3]; } k_level[] = {
    { ESP_PWR_LVL_N12, {  0,  0, 20 } },
    { ESP_PWR_LVL_N6,  { 16,  0,  0 } },
    { ESP_PWR_LVL_N0,  { 10, 14,  0 } },
    { ESP_PWR_LVL_P3,  {  0, 10, 16 } },
};
#define LEVELS (sizeof k_level / sizeof k_level[0])
static const uint8_t k_red[3] = { 0, 40, 0 }, k_white[3] = { 25, 25, 25 };

static uint8_t s_level, s_bad;
static volatile bool s_refused;
static rmt_channel_handle_t s_chan;
static rmt_encoder_handle_t s_enc;

static uint8_t get(nvs_handle_t h, const char *key, uint8_t max)
{
    uint8_t v = 0;
    return nvs_get_u8(h, key, &v) == ESP_OK && v <= max ? v : 0;
}

static void save(void)
{
    nvs_handle_t h;
    if (nvs_open("atom", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "level", s_level);
    nvs_set_u8(h, "bad", s_bad);
    nvs_commit(h);
    nvs_close(h);
}

static void light(const uint8_t *grb)
{
    static uint8_t out[3];
    static const rmt_transmit_config_t tc = { .loop_count = 0 };
    if (!s_enc || rmt_tx_wait_all_done(s_chan, 10) != ESP_OK) return;
    for (int i = 0; i < 3; i++) out[i] = grb[i];
    rmt_transmit(s_chan, s_enc, out, sizeof out, &tc);
}

static void light_init(void)
{
    const rmt_tx_channel_config_t cc = {
        .gpio_num = LIGHT,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10000000,      /* 0.1 us */
        .mem_block_symbols = 64,
        .trans_queue_depth = 2,
    };
    const rmt_bytes_encoder_config_t ec = {
        .bit0 = { .level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9 },
        .bit1 = { .level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3 },
        .flags.msb_first = 1,
    };
    if (rmt_new_tx_channel(&cc, &s_chan) != ESP_OK || rmt_enable(s_chan) != ESP_OK) return;
    if (rmt_new_bytes_encoder(&ec, &s_enc) != ESP_OK) s_enc = NULL;
}

static void atom_task(void *arg)
{
    const uint8_t *shown = NULL;
    int low = 0, since = 0;             /* since: ticks since the last press, 0 = none */
    bool ready = false;                 /* the button has been seen up */
    for (int t = 0;; t++) {
        vTaskDelay(pdMS_TO_TICKS(TICK));
        /* three looks in a row: GPIO39 has short false lows on this chip */
        if (gpio_get_level(BUTTON)) { low = 0; ready = true; }
        else if (ready && ++low == 3) {
            s_level = (uint8_t)((s_level + 1) % LEVELS);
            s_bad = BAD_NONE;
            since = 1;
        }
        if (since && low < 3 && ++since > 1500 / TICK) {
            save();
            esp_restart();
        }
        const uint8_t *c = k_level[s_level].grb;
        if (!since && s_refused) c = k_red;
        else if (s_bad && t % (2000 / TICK) < 6) c = s_bad == BAD_SUPPLY ? k_red : k_white;
        if (c != shown) light(shown = c);
    }
}

void atom_start(void)
{
    nvs_handle_t h;
    if (nvs_open("atom", NVS_READONLY, &h) == ESP_OK) {
        s_level = get(h, "level", LEVELS - 1);
        s_bad = get(h, "bad", BAD_CRASH);
        nvs_close(h);
    }
    uint8_t bad = s_bad;
    switch (esp_reset_reason()) {
    case ESP_RST_BROWNOUT: bad = BAD_SUPPLY; break;
    case ESP_RST_PANIC: case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: bad = BAD_CRASH; break;
    default: break;                     /* power on, the host's reset, the button */
    }
    if (bad != s_bad) { s_bad = bad; save(); }
    gpio_set_direction(BUTTON, GPIO_MODE_INPUT);
    light_init();
    xTaskCreatePinnedToCore(atom_task, "atom", 3072, NULL, 2, NULL, 1);
}

void atom_power(void)
{
    esp_power_level_t max = k_level[s_level].max, a = ESP_PWR_LVL_P9, b = ESP_PWR_LVL_P9;
    esp_power_level_t min = max < ESP_PWR_LVL_N0 ? max : ESP_PWR_LVL_N0;    /* +3: the default pair */
    s_refused = esp_bredr_tx_power_set(min, max) != ESP_OK || esp_bredr_tx_power_get(&a, &b) != ESP_OK ||
                a != min || b != max;
    esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_DEFAULT, max);
    esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_SCAN, max);
}
