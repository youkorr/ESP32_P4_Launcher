/*
 * Bluetooth on a chip with its own dual-mode controller (ESP32-S31): takes the place of the USB dongle
 * (lx_bt_usb.c is not built then). To the rest of lx_bt_* it is a dongle that is always plugged in, so BLE for
 * apps, the Bluetooth speaker and Bluetooth gamepads all run on it. Bluedroid talks to it directly (IDF's VHCI),
 * so there is no HCI driver to attach (lx_bt_usb_ops = NULL).
 *
 * Wi-Fi shares the radio: esp_wifi must be in modem sleep while the controller is on (it aborts otherwise), and
 * without Bluetooth that sleep only slows Wi-Fi down. lx_net_bt_on switches it with the controller.
 *
 * It holds a lot of the short internal RAM while it runs, also just waiting for a saved gamepad. So it can be
 * switched off (Bluetooth screen, NVS "bt_off"): to the others the dongle is unplugged then.
 */
#include "sdkconfig.h"
#include "lx_bt.h"

#if LX_BT_BLUEDROID && LX_BT_NATIVE

#include "lx_bt_priv.h"
#include "lx_net.h"
#include "esp_bt.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "lx_bt_native";
static const char *s_why = "";
static bool s_open;
static volatile bool s_off;

void lx_bt_usb_init(void) { }                       /* a saved speaker or pad starts it: their timers */
bool lx_bt_usb_present(void)            { return !s_off; }
const char *lx_bt_usb_name(void)        { return "Built-in Bluetooth"; }
const char *lx_bt_usb_why(void)         { return s_off ? "Bluetooth is switched off" : s_why; }
const esp_bluedroid_hci_driver_operations_t *lx_bt_usb_ops(void) { return NULL; }
int  lx_bt_usb_unacked(char *buf, int size)     { if (size > 0) buf[0] = 0; return 0; }
bool lx_bt_usb_serial_stats(uint32_t *rx, uint32_t *skipped) { *rx = *skipped = 0; return false; }
uint32_t lx_bt_usb_sent(void)           { return 0; }
const char *lx_bt_usb_call_why(const uint8_t addr[6])  { (void)addr; return ""; }
bool lx_bt_usb_key_refused(const uint8_t addr[6])      { (void)addr; return false; }

void lx_bt_native_init(void)
{
    nvs_handle_t h;
    uint8_t off = 0;
    if (nvs_open("launcher", NVS_READONLY, &h) != ESP_OK) return;
    nvs_get_u8(h, "bt_off", &off);
    nvs_close(h);
    s_off = off != 0;
    if (s_off) ESP_LOGI(TAG, "Bluetooth is switched off");
}

static void save_job(void *a)                       /* lx_bt task: flash writes need its internal stack */
{
    (void)a;
    nvs_handle_t h;
    if (nvs_open("launcher", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "bt_off", s_off);
    nvs_commit(h);
    nvs_close(h);
}

bool lx_bt_can_switch(void) { return true; }
bool lx_bt_enabled(void)    { return !s_off; }

void lx_bt_enable(bool on)
{
    if (on == !s_off) return;
    s_off = !on;
    if (!on) lx_bt_transport_lost();                /* as when a dongle is pulled out */
    lx_bt_post(save_job, NULL);
    lx_bt_speaker_dongle(on);
    lx_bt_pads_dongle(on);
}

bool lx_bt_usb_open(void)
{
    s_why = "";
    size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    lx_net_bt_on(true);                             /* first: Wi-Fi into modem sleep */
    esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    esp_err_t e = esp_bt_controller_init(&cfg);
    if (e == ESP_OK) {
        e = esp_bt_controller_enable(ESP_BT_MODE_BTDM);
        if (e != ESP_OK) esp_bt_controller_deinit();
    }
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "controller start: %s (%u bytes internal RAM free)", esp_err_to_name(e), (unsigned)before);
        s_why = "The chip's Bluetooth did not start";
        lx_net_bt_on(false);
        return false;
    }
    s_open = true;
    ESP_LOGI(TAG, "controller on, %d bytes of internal RAM",
             (int)(before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    return true;
}

void lx_bt_usb_started(void) { }                    /* the chip's own controller does not go away */

void lx_bt_usb_close(void)
{
    if (!s_open) return;
    s_open = false;
    esp_err_t e = esp_bt_controller_disable();
    if (e == ESP_OK) e = esp_bt_controller_deinit();
    if (e != ESP_OK) ESP_LOGW(TAG, "controller stop: %s", esp_err_to_name(e));
    lx_net_bt_on(false);
}

#endif
