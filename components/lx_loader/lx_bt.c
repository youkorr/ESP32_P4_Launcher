/*
 * Bluetooth core: see lx_bt.h. Owns Bluedroid's start and stop and the choice of controller
 * (USB dongle in lx_bt_usb.c, or the C6 here). Every start and stop runs on the "lx_bt" task.
 */
#include "sdkconfig.h"
#include "lx_bt.h"

#if LX_BT_BLUEDROID

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lx_bt_priv.h"
#include "lx_input.h"
#include "esp_attr.h"
#include "esp_gap_bt_api.h"
#include "esp_bt_device.h"
#include "esp_timer.h"
#include "lx_net.h"
#include "lx_c6.h"
#include "bsp.h"
#include "esp_log.h"
#include "esp_hosted_misc.h"
#if __has_include("eh_host_feat_bt_mcu.h")
/* esp_hosted 3.x: Bluedroid's HCI driver below is ours, on 3.x's raw HCI pipe to the C6 */
#include "eh_host_feat_bt_mcu.h"
#define LX_EH3 1
/* third_party/esp_hosted_patches/0002 */
extern volatile int lx_hosted_tx_keep;
void lx_hosted_tx_stats(uint32_t out[8]);
#else
#include "esp_hosted_bluedroid.h"
#define LX_EH3 0
#endif
#include "esp_bt_main.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/timers.h"

static const char *TAG = "lx_bt";

static QueueHandle_t s_jobq;
static TaskHandle_t  s_task;
static volatile int  s_users;
static volatile bool s_running, s_classic;
static volatile uint32_t s_gen;
static bool s_c6_failed, s_ctrl_init;
static int  s_afh_chan = -1;                    /* Wi-Fi channel the hop sets avoid now (0: none) */

/* ── BLE event fan-out ──────────────────────────────────────────────────── */

static esp_gap_ble_cb_t s_gap[LX_BT_BLE_N];
static esp_gattc_cb_t   s_gattc[LX_BT_BLE_N];

void lx_bt_ble_handlers(int slot, esp_gap_ble_cb_t gap, esp_gattc_cb_t gattc)
{
    if (slot < 0 || slot >= LX_BT_BLE_N) return;
    s_gap[slot] = gap;
    s_gattc[slot] = gattc;
}

static void gap_ble_all(esp_gap_ble_cb_event_t ev, esp_ble_gap_cb_param_t *p)
{
    for (int i = 0; i < LX_BT_BLE_N; i++) if (s_gap[i]) s_gap[i](ev, p);
}

static void gattc_all(esp_gattc_cb_event_t ev, esp_gatt_if_t gif, esp_ble_gattc_cb_param_t *p)
{
    for (int i = 0; i < LX_BT_BLE_N; i++) if (s_gattc[i]) s_gattc[i](ev, gif, p);
}

/* ── Wi-Fi channel kept out of the hop sets ─────────────────────────────── *
 * The C6's Wi-Fi and the dongle share 2.4 GHz a few cm apart: Classic (AFH) and BLE (data channel
 * map) are told to leave the 22 MHz of the Wi-Fi channel alone. */
static int s_afh_span = 11;                     /* MHz left alone on each side; 0: hop everywhere */

static void afh_apply(void)
{
    if (!s_running || !s_classic) return;
    int ch = lx_net_channel();      /* not lx_net_info: that asks the C6, seconds while Wi-Fi joins */
    if (ch < 1 || ch > 13) ch = 0;
    if (ch == s_afh_chan) return;
    s_afh_chan = ch;
    int lo = 0, hi = -1;                        /* MHz above 2400 to avoid */
    if (ch && s_afh_span) { int f = 12 + 5 * (ch - 1); lo = f - s_afh_span; hi = f + s_afh_span; }
    esp_bt_gap_afh_channels bt;                 /* channel k = 2402 + k MHz, bit k */
    memset(bt, 0, sizeof(bt));
    for (int k = 0; k < 79; k++) if (2 + k < lo || 2 + k > hi) bt[k / 8] |= 1 << (k % 8);
    esp_gap_ble_channels le;                    /* data channel i: 2404 + 2i (i < 11), 2428 + 2(i - 11) */
    memset(le, 0, sizeof(le));
    for (int i = 0; i < 37; i++) {
        int f = i < 11 ? 4 + 2 * i : 28 + 2 * (i - 11);
        if (f < lo || f > hi) le[i / 8] |= 1 << (i % 8);
    }
    esp_err_t e1 = esp_bt_gap_set_afh_channels(bt), e2 = esp_gap_ble_set_channels(le);
    if (hi >= 0) ESP_LOGI(TAG, "Wi-Fi on channel %d: Bluetooth hops stay off %d..%d MHz (%s, %s)", ch,
                     2400 + lo, 2400 + hi, esp_err_to_name(e1), esp_err_to_name(e2));
    else ESP_LOGI(TAG, "Bluetooth hops on all channels (%s, %s)", esp_err_to_name(e1), esp_err_to_name(e2));
}

static void afh_job(void *a) { (void)a; afh_apply(); }
static void afh_tick(TimerHandle_t t) { (void)t; if (s_running && s_classic) lx_bt_post(afh_job, NULL); }

/* ── Jobs on the lx_bt task ─────────────────────────────────────────────── */

typedef struct {
    int  (*fn)(void *);
    void (*post)(void *);
    void *arg;
    int  *ret;
    SemaphoreHandle_t done;
} job_t;

static volatile int64_t s_job_t;        /* the job running now: since when (0: none), and what it does (status) */
static const char *volatile s_job_what = "";

static void bt_task(void *a)
{
    job_t j;
    for (;;) {
        s_job_t = 0;
        s_job_what = "";
        if (!xQueueReceive(s_jobq, &j, portMAX_DELAY)) continue;
        s_job_t = esp_timer_get_time();
        if (j.fn) {
            *j.ret = j.fn(j.arg);
            xSemaphoreGive(j.done);
        } else if (j.post) {
            j.post(j.arg);
        }
    }
}

int lx_bt_run(int (*fn)(void *), void *arg)
{
    if (!s_jobq) return -1;
    if (xTaskGetCurrentTaskHandle() == s_task) return fn(arg);
    int ret = -1;
    job_t j = { .fn = fn, .arg = arg, .ret = &ret, .done = xSemaphoreCreateBinary() };
    if (!j.done) return -1;
    xQueueSend(s_jobq, &j, portMAX_DELAY);
    xSemaphoreTake(j.done, portMAX_DELAY);
    vSemaphoreDelete(j.done);
    return ret;
}

void lx_bt_post(void (*fn)(void *), void *arg)
{
    job_t j = { .post = fn, .arg = arg };
    if (s_jobq) xQueueSend(s_jobq, &j, pdMS_TO_TICKS(100));
}

/* ── C6 controller ──────────────────────────────────────────────────────── */

/* A C6 still on 1.x firmware (a Tab5 as it ships) starts its BLE controller at boot, keeps it on and
 * does not know the 2.x call that switches it (#48): left alone */
static bool c6_switches_bt(void)
{
    const char *v = lx_c6_version();
    return !((v[0] == '0' || v[0] == '1') && v[1] == '.');
}

/* Bluedroid built with Classic asks every controller for two Classic answers at start-up and
 * asserts on a short reply. The C6 is LE only and answers both "unknown command" (status 1, no
 * parameters). Those two replies are replaced on the way up: no Classic buffers, no Classic
 * features (page 0 all clear), so Bluedroid runs LE only on the C6. Everything else passes. */
#define HCI_EVT_PKT        0x04
#define HCI_CMD_COMPLETE   0x0E
#define OP_READ_EXT_FEAT   0x1004
#define OP_READ_BUF_SIZE   0x1005

static const esp_bluedroid_hci_driver_callbacks_t *s_host_cb;
static volatile uint8_t s_feat_page;                /* the page of the last Read Local Extended Features */

#if LX_EH3
static int hci_tx_none(const uint8_t *d, uint16_t len) { (void)d; (void)len; return -1; }
static eh_host_bt_mcu_hci_tx_fn_t s_hci_tx = hci_tx_none;
#endif

static void c6_send(uint8_t *d, uint16_t len)
{
    if (len >= 5 && d[0] == 0x01 && d[1] == (OP_READ_EXT_FEAT & 0xFF) && d[2] == (OP_READ_EXT_FEAT >> 8))
        s_feat_page = d[4];
#if LX_EH3
    if (s_hci_tx(d, len) != 0) ESP_LOGW(TAG, "HCI to the C6 failed (%u bytes)", len);
#else
    hosted_hci_bluedroid_send(d, len);
#endif
}

#if !LX_EH3
static void c6_send_available(void) { if (s_host_cb && s_host_cb->notify_host_send_available) s_host_cb->notify_host_send_available(); }
#endif

static int c6_recv(uint8_t *d, uint16_t len)
{
    if (!s_host_cb) return 0;
    if (len >= 7 && d[0] == HCI_EVT_PKT && d[1] == HCI_CMD_COMPLETE) {
        uint16_t op = (uint16_t)(d[4] | d[5] << 8);
        if (op == OP_READ_BUF_SIZE && d[6] != 0) {
            /* status 0, ACL 251 bytes, SCO 0, 1 ACL buffer, 0 SCO */
            static uint8_t r[] = { HCI_EVT_PKT, HCI_CMD_COMPLETE, 11, 1, 0x05, 0x10, 0, 251, 0, 0, 1, 0, 0, 0 };
            r[3] = d[3];
            return s_host_cb->notify_host_recv(r, sizeof(r));
        }
        if (op == OP_READ_EXT_FEAT) {
            /* status 0, page n of 1: page 0 = LE supported, BR/EDR not (byte 4: 0x40 | 0x20);
             * page 1 = LE host supported (byte 0: 0x02), which Bluedroid needs to turn LE on */
            static uint8_t r[] = { HCI_EVT_PKT, HCI_CMD_COMPLETE, 14, 1, 0x04, 0x10, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0 };
            r[3] = d[3];
            r[7] = s_feat_page;
            memset(&r[9], 0, 8);
            if (s_feat_page == 0) r[9 + 4] = 0x60;
            else if (s_feat_page == 1) r[9] = 0x02;
            return s_host_cb->notify_host_recv(r, sizeof(r));
        }
    }
    return s_host_cb->notify_host_recv(d, len);
}

#if !LX_EH3
static const esp_bluedroid_hci_driver_callbacks_t k_c6_cb = {
    .notify_host_send_available = c6_send_available,
    .notify_host_recv = c6_recv,
};
#endif

#if LX_EH3
/* 3.x hands each frame (H4, valid during the call) to one subscriber */
static void c6_rx(const uint8_t *d, uint16_t len, void *user)
{
    (void)user;
    c6_recv((uint8_t *)(uintptr_t)d, len);
}

static esp_err_t c6_register_cb(const esp_bluedroid_hci_driver_callbacks_t *cb)
{
    s_host_cb = cb;
    if (!cb) {
        eh_host_bt_mcu_hci_unregister();
        s_hci_tx = hci_tx_none;
        return ESP_OK;
    }
    eh_host_bt_mcu_hci_tx_fn_t tx = eh_host_bt_mcu_hci_register(c6_rx, NULL);
    if (!tx) return ESP_FAIL;
    s_hci_tx = tx;
    return ESP_OK;
}

static bool c6_send_ok(void) { return true; }   /* the transport queues or copies every frame */
#else
static esp_err_t c6_register_cb(const esp_bluedroid_hci_driver_callbacks_t *cb)
{
    s_host_cb = cb;
    return hosted_hci_bluedroid_register_host_callback(&k_c6_cb);
}
#define c6_send_ok hosted_hci_bluedroid_check_send_available
#endif

static const esp_bluedroid_hci_driver_operations_t k_c6_ops = {
    .send = c6_send,
    .check_send_available = c6_send_ok,
    .register_host_callback = c6_register_cb,
};

/* The C6's controller on, its HCI open; false: no BLE on this C6 */
static bool c6_up(volatile bool *abort)
{
    if (s_c6_failed) return false;
    if (bsp_info()->caps & BSP_CAP_C6_NO_BT) {          /* the board says its C6 has no Bluetooth for us */
        ESP_LOGI(TAG, "no Bluetooth on this board's C6 (BSP_CAP_C6_NO_BT): USB dongle only");
        s_c6_failed = true;
        return false;
    }
    if (lx_net_radio_up(abort) != ESP_OK) return false;
    lx_net_bt_on(true);                                 /* first: Wi-Fi into modem sleep, the C6 aborts without it */
    if (!lx_net_sleeping()) { lx_net_bt_on(false); return false; }
    if (!s_ctrl_init && c6_switches_bt()) {
        esp_err_t e = esp_hosted_bt_controller_init();
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "C6 BT controller init: %s (C6 firmware without BT?)", esp_err_to_name(e));
            s_c6_failed = true;
            lx_net_bt_on(false);
            return false;
        }
    }
    s_ctrl_init = true;
    if (c6_switches_bt()) {
        esp_err_t e = esp_hosted_bt_controller_enable();
        if (e != ESP_OK) ESP_LOGW(TAG, "C6 BT controller enable: %s", esp_err_to_name(e));   /* may be on already */
    }
#if !LX_EH3
    hosted_hci_bluedroid_open();
#endif
    return true;
}

static void c6_down(void)
{
#if LX_EH3
    eh_host_bt_mcu_hci_unregister();
    s_hci_tx = hci_tx_none;
#else
    hosted_hci_bluedroid_close();
#endif
    if (c6_switches_bt() && esp_hosted_bt_controller_disable() == ESP_OK) lx_net_bt_on(false);
}

/* ── Start / stop ───────────────────────────────────────────────────────── */

typedef struct {
    int user;
    bool need_classic;
    volatile bool *abort;
} acq_t;

static int acquire_job(void *a)
{
    acq_t *q = a;
    if (s_running) {
        if (q->need_classic && !s_classic) return 0;
        s_users |= q->user;
        if (q->user == LX_BT_USER_APP) lx_bt_pads_app(true);
        return 1;
    }
    bool dongle = lx_bt_usb_present();
    if (q->need_classic && !dongle) return 0;
    s_job_what = "starting";
    if (dongle && !lx_bt_usb_open()) {
        lx_bt_usb_close();
        if (q->need_classic) return 0;
        dongle = false;                 /* an unusable dongle: BLE runs on the C6 */
    }
    if (!dongle && !c6_up(q->abort)) return 0;
    esp_err_t e = esp_bluedroid_attach_hci_driver(dongle ? lx_bt_usb_ops() : &k_c6_ops);
    if (e == ESP_OK) e = esp_bluedroid_init();
    if (e == ESP_OK) {
        e = esp_bluedroid_enable();
        if (e != ESP_OK) esp_bluedroid_deinit();
    }
    if (dongle) lx_bt_usb_started();
    s_job_what = "";
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "Bluedroid start on %s: %s", dongle ? lx_bt_usb_name() : "the C6", esp_err_to_name(e));
        if (dongle) lx_bt_usb_close();
        else {
            c6_down();
            s_c6_failed = true;         /* not again until the next app */
        }
        return 0;
    }
    s_classic = dongle;
    s_gen++;
    s_running = true;
    s_users |= q->user;
    esp_ble_gap_register_callback(gap_ble_all);
    esp_ble_gattc_register_callback(gattc_all);
    /* A bonded BLE pad sends reports as soon as the link is encrypted (its CCC is kept), before we
     * have registered for them again: Bluedroid warns for each one ("drop notif"), 60+ lines a
     * second per pad, which blocks its task on the console and stalls the pads' set-up. Same for
     * reports that arrive while the ATT channel is still opening ("Ignored L2CAP data"). */
    esp_log_level_set("BT_APPL", ESP_LOG_ERROR);
    esp_log_level_set("BT_GATT", ESP_LOG_ERROR);
    const uint8_t *ba = esp_bt_dev_get_address();
    ESP_LOGI(TAG, "Bluedroid up on %s, address %02X:%02X:%02X:%02X:%02X:%02X",
             dongle ? lx_bt_usb_name() : "the C6 (BLE only)",
             ba ? ba[0] : 0, ba ? ba[1] : 0, ba ? ba[2] : 0, ba ? ba[3] : 0, ba ? ba[4] : 0, ba ? ba[5] : 0);
    if (dongle) {
        s_afh_chan = -1;
        afh_apply();
        lx_bt_speaker_stack_up();
        lx_bt_pads_stack_up();
    }
    if (q->user == LX_BT_USER_APP) lx_bt_pads_app(true);
    return 1;
}

static void stop_stack(void)
{
    if (!s_running) return;
    lx_bt_ble_stack_down();
    if (s_classic) {
        lx_bt_pads_stack_down();
        lx_bt_speaker_stack_down();
    }
    s_job_what = "stopping";
    esp_err_t e = esp_bluedroid_disable();
    if (e == ESP_OK) e = esp_bluedroid_deinit();
    s_job_what = "";
    if (e != ESP_OK) ESP_LOGW(TAG, "Bluedroid shutdown: %s", esp_err_to_name(e));
    if (s_classic) lx_bt_usb_close();
    else c6_down();
    s_host_cb = NULL;
    s_running = false;
    s_classic = false;
    s_users = 0;
    ESP_LOGI(TAG, "Bluedroid stopped");
}

static int release_job(void *a)
{
    int user = (int)(intptr_t)a;
    s_users &= ~user;
    if (user == LX_BT_USER_APP) {
        s_c6_failed = false;                            /* the next app may try again */
        if (s_users) lx_bt_pads_app(false);
    }
    if (!s_users) stop_stack();
    return 0;
}

static volatile int s_lost;             /* 1: lost_job must still be queued, 2: it is queued or runs */

static void lost_job(void *a)
{
    (void)a;
    if (s_running && s_classic) {
        ESP_LOGW(TAG, "the Bluetooth dongle went away: stack stopped");
        stop_stack();
    }
    s_lost = 0;
}

bool lx_bt_acquire(int user, bool need_classic, volatile bool *abort)
{
    acq_t q = { user, need_classic, abort };
    return lx_bt_run(acquire_job, &q) == 1;
}

void lx_bt_release(int user)
{
    if (s_users & user) lx_bt_run(release_job, (void *)(intptr_t)user);
    else if (user == LX_BT_USER_APP) s_c6_failed = false;
}

bool lx_bt_transport_busy(void)
{
    if (s_lost == 1 && s_jobq) {
        job_t j = { .post = lost_job };
        s_lost = 2;
        if (xQueueSend(s_jobq, &j, 0) != pdTRUE) s_lost = 1;    /* full: at the next look */
    }
    return s_lost != 0;
}
void lx_bt_transport_lost(void) { s_lost = 1; lx_bt_transport_busy(); }

bool     lx_bt_app_holds(void)     { return s_running && (s_users & LX_BT_USER_APP); }
bool     lx_bt_supported(void)     { return true; }
bool     lx_bt_running(void)       { return s_running; }
bool     lx_bt_classic(void)       { return s_running && s_classic; }
uint32_t lx_bt_generation(void)    { return s_gen; }
bool     lx_bt_dongle_present(void) { return lx_bt_usb_present(); }
const char *lx_bt_dongle_name(void) { return lx_bt_usb_present() ? lx_bt_usb_name() : ""; }

void lx_bt_dongle_note(char *out, size_t len)
{
    uint32_t n;
    const char *how = lx_bt_usb_loss(&n);
    lx_bt_serial_t s;
    size_t o = 0;
    out[0] = 0;
    if (n) o = snprintf(out, len, "Dongle lost %lu time%s, last: %s", (unsigned long)n, n == 1 ? "" : "s", how);
    if (o < len && lx_bt_usb_serial(&s) && s.gaps)
        snprintf(out + o, len - o, "%sSerial line: %lu loss%s made good", o ? "   " : "", (unsigned long)s.gaps, s.gaps == 1 ? "" : "es");
}

void lx_bt_init(void)
{
    if (s_jobq) return;
    s_jobq = xQueueCreate(8, sizeof(job_t));
    if (!s_jobq || xTaskCreatePinnedToCore(bt_task, "lx_bt", 6144, NULL, 5, &s_task, 0) != pdPASS) {
        ESP_LOGE(TAG, "no lx_bt task");
        return;
    }
    lx_bt_speaker_init();
    lx_bt_pads_init();
    lx_bt_usb_init();
    TimerHandle_t t = xTimerCreate("bt_afh", pdMS_TO_TICKS(10000), pdTRUE, NULL, afh_tick);
    if (t) xTimerStart(t, 0);
    lx_bt_testpad_init();
}

/* ── DevLink "bt" (test aid) ────────────────────────────────────────────── */

static EXT_RAM_BSS_ATTR char s_dl[3072];
static EXT_RAM_BSS_ATTR lx_bt_found_t s_dl_found[LX_BT_MAX_FOUND];
static int s_dl_nfound;

static bool parse_addr(const char *t, uint8_t *a)
{
    unsigned v[6];
    if (sscanf(t, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return false;
    for (int i = 0; i < 6; i++) a[i] = (uint8_t)v[i];
    return true;
}

static void json_str(char **o, char *end, const char *v)
{
    if (*o < end) *(*o)++ = '"';
    for (; *v && *o < end - 2; v++) {
        if (*v == '"' || *v == '\\') *(*o)++ = '\\';
        *(*o)++ = (unsigned char)*v < 32 ? ' ' : *v;
    }
    if (*o < end) *(*o)++ = '"';
    **o = 0;
}

#define OUT(...) do { if (o < end) o += snprintf(o, end - o, __VA_ARGS__); if (o > end) o = end; } while (0)

static const char *dl_status(void)
{
    static const char *const k_spk[] = { "off", "no dongle", "connecting", "connected", "playing", "retry" };
    char *o = s_dl, *end = s_dl + sizeof(s_dl) - 1;
    const uint8_t *ba = s_running ? esp_bt_dev_get_address() : NULL;
    OUT("{\"dongle\": ");
    json_str(&o, end, lx_bt_dongle_name());
    OUT(", \"running\": %d, \"classic\": %d, \"users\": %d, \"addr\": \"", s_running, s_classic, s_users);
    if (ba) OUT("%02X:%02X:%02X:%02X:%02X:%02X", ba[0], ba[1], ba[2], ba[3], ba[4], ba[5]);
    char un[96];
    int unacked = lx_bt_usb_present() ? lx_bt_usb_unacked(un, sizeof(un)) : 0;
    OUT("\", \"wifi_channel_avoided\": %d, \"acl_unacked\": %d, \"acl_links\": \"%s\"",
        s_afh_chan > 0 ? s_afh_chan : 0, unacked, unacked ? un : "");
    uint32_t rx, skipped;
    if (lx_bt_usb_serial_stats(&rx, &skipped))          /* ESP32 dongle: bytes in, bytes skipped resyncing */
        OUT(", \"serial_rx\": %lu, \"serial_skipped\": %lu", (unsigned long)rx, (unsigned long)skipped);
    lx_bt_serial_t ser;
    if (lx_bt_usb_serial(&ser)) OUT(", \"serial_cut\": %lu, \"serial_baud\": %lu, \"serial_numbered\": %d, \"serial_gaps\": %lu, \"serial_damaged\": %lu",
                                   (unsigned long)ser.cut, (unsigned long)ser.baud, ser.numbered, (unsigned long)ser.gaps, (unsigned long)ser.damaged);
    OUT(", \"scanning\": %d", lx_bt_speaker_scanning());
    uint32_t losses;
    const char *loss = lx_bt_usb_loss(&losses);
    int64_t since = s_job_t;
    OUT(", \"losses\": %lu, \"last_loss\": ", (unsigned long)losses);
    json_str(&o, end, loss);
    OUT(", \"job\": \"%s\", \"job_ms\": %d", s_job_what, since ? (int)((esp_timer_get_time() - since) / 1000) : 0);
    OUT(",\n \"speaker\": {\"name\": ");
    json_str(&o, end, lx_bt_speaker_name());
    lx_bt_spk_state_t st = lx_bt_speaker_state();
    OUT(", \"state\": \"%s\", \"on\": %d, \"frames_taken\": %lu, \"acl_sent\": %lu, \"error\": ",
        st <= LX_BT_SPK_RETRY ? k_spk[st] : "?", lx_bt_speaker_enabled(),
        (unsigned long)lx_bt_speaker_taken(), (unsigned long)(lx_bt_usb_present() ? lx_bt_usb_sent() : 0));
    json_str(&o, end, lx_bt_speaker_error());
    OUT("},\n \"pairing\": %d, \"pads_error\": ", lx_bt_pads_pairing());
    json_str(&o, end, lx_bt_pads_error());
    OUT(", \"pads\": [");
    lx_bt_pad_t pads[LX_BT_MAX_PADS];
    int n = lx_bt_pads_list(pads, LX_BT_MAX_PADS);
    for (int i = 0; i < n; i++) {
        const uint8_t *a = pads[i].addr;
        OUT("%s\n  {\"addr\": \"%02X:%02X:%02X:%02X:%02X:%02X\", \"name\": ", i ? "," : "", a[0], a[1], a[2], a[3], a[4], a[5]);
        json_str(&o, end, pads[i].name);
        OUT(", \"ble\": %d, \"connected\": %d", pads[i].ble, pads[i].connected);
        lx_hidpad_stats_t ps;
        if (pads[i].connected && lx_bt_pads_stats(a, &ps))
            OUT(", \"player\": %d, \"reports\": %u, \"ms\": %u, \"gap_max_ms\": %u, \"stalls\": %u, \"stalls_in_use\": %u, \"idle_ms\": %u, \"still_ms\": %u",
                ps.player + 1, (unsigned)ps.reports, (unsigned)ps.ms, (unsigned)ps.gap_max_ms,
                (unsigned)ps.stalls, (unsigned)ps.stalls_in_use, (unsigned)ps.idle_ms, (unsigned)ps.still_ms);
        OUT("}");
    }
    OUT("]}");
    return s_dl;
}

/* What the two cores and the tasks on the way of pictures and sound have done, in microseconds since the
 * start (they wrap after 71 minutes: compare two answers). An interrupt counts for the task it stopped,
 * also when that is a core's idle task. */
static char *cpu_times(char *o, char *end)
{
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS && CONFIG_FREERTOS_USE_TRACE_FACILITY
    static const char *const k_task[] = {
        "sdio_read", "sdio_process_rx", "sdio_rx_buf", "sdio_write", "tiT",             /* Wi-Fi, lwIP */
        "lx_bt_usb", "usb_host", "hciT", "BTU_TASK", "BTC_TASK",                        /* Bluetooth sound */
        "lx_present", "lx_mixer", "devlink_tcp",
        "papp_main", "portall_rx", "portall_ui", "portall_tx",                          /* the app (PortallRetro) */
    };
    OUT(", \"cpu_us\": %lu, \"idle\": [%lu, %lu], \"tasks\": {", (unsigned long)(uint32_t)esp_timer_get_time(),
        (unsigned long)ulTaskGetIdleRunTimeCounterForCore(0), (unsigned long)ulTaskGetIdleRunTimeCounterForCore(1));
    const char *sep = "";
    for (int i = 0; i < (int)(sizeof(k_task) / sizeof(k_task[0])); i++) {
        TaskHandle_t h = xTaskGetHandle(k_task[i]);
        TaskStatus_t st;
        if (!h) continue;
        vTaskGetInfo(h, &st, pdFALSE, eReady);          /* not its stack: that walk takes long */
        OUT("%s\"%s\": %lu", sep, k_task[i], (unsigned long)st.ulRunTimeCounter);
        sep = ", ";
    }
    OUT("}");
#endif
    return o;
}

/* ── Radio test ─────────────────────────────────────────────────────────── *
 * "radio": what the speaker's link does on the air, asked from the dongle itself. "tune": one setting at
 * a time, until the board restarts or "tune off"; nothing is saved. */
static int radio_job(void *a)
{
    (void)a;
    char *o = s_dl, *end = s_dl + sizeof(s_dl) - 1;
    uint8_t addr[6], r[16];
    int ch = lx_net_channel();
    lx_bt_sound_t snd;
    lx_bt_traffic_t t;
    lx_bt_speaker_sound(&snd);
    lx_bt_usb_traffic(&t);
    OUT("{\"dongle\": ");
    json_str(&o, end, lx_bt_dongle_name());
    OUT(", \"wifi_channel\": %d, \"span\": %d, \"map_status\": %d, \"playing\": %d, \"rate\": %d, \"mode\": %d", ch,
        s_afh_span, snd.afh_status, snd.playing, snd.rate, snd.mode);
    OUT(", \"bitpool_min\": %d, \"bitpool_max\": %d, \"bitpool_cap\": %d, \"mtu\": %d", snd.bitpool_min,
        snd.bitpool_max, snd.bitpool_cap, snd.mtu);
    OUT(", \"packets\": %lu, \"bytes\": %lu, \"held_avg_us\": %lu, \"held_max_us\": %lu, \"ms\": %lld",
        (unsigned long)t.packets, (unsigned long)t.bytes, (unsigned long)t.held_avg_us, (unsigned long)t.held_max_us,
        (long long)(esp_timer_get_time() / 1000));
    OUT(", \"c6_fw\": \"%s\", \"wifi_sleep\": %d", lx_c6_version(), lx_net_sleeping());
#if LX_EH3
    uint32_t tx[8];
    lx_hosted_tx_stats(tx);
    OUT(", \"tx_keep\": %d, \"tx_aggr\": %lu, \"tx_sent\": %lu, \"tx_frames\": %lu, \"tx_waits\": %lu, \"tx_wait_ms\": %lu"
        ", \"tx_wait_max_ms\": %lu, \"tx_dropped\": %lu, \"tx_dropped_frames\": %lu", lx_hosted_tx_keep, (unsigned long)tx[0],
        (unsigned long)tx[1], (unsigned long)tx[2], (unsigned long)tx[3], (unsigned long)tx[4], (unsigned long)tx[5],
        (unsigned long)tx[6], (unsigned long)tx[7]);
#endif
    int h = lx_bt_speaker_linked(addr) ? lx_bt_usb_link(addr) : -1;
    OUT(", \"link\": %d", h >= 0);
    if (h >= 0) {
        uint8_t par[3] = { (uint8_t)h, (uint8_t)(h >> 8), 0 };
        int n = lx_bt_usb_ask(0x0809, par, 2, r, sizeof(r));            /* Role Discovery */
        if (n >= 3) OUT(", \"master\": %d", r[2] == 0);
        else OUT(", \"master_error\": %d", n);
        n = lx_bt_usb_ask(0x1406, par, 2, r, sizeof(r));                /* Read AFH Channel Map */
        if (n >= 13) {
            int used = 0, inside = 0, f = 12 + 5 * (ch - 1);
            for (int k = 0; k < 79; k++) {
                if (!(r[3 + k / 8] & 1 << (k % 8))) continue;
                used++;
                if (ch && 2 + k >= f - 10 && 2 + k <= f + 10) inside++;
            }
            OUT(", \"afh\": %d, \"channels\": %d, \"in_wifi\": %d, \"map\": \"", r[2], used, inside);
            for (int i = 12; i >= 3; i--) OUT("%02X", r[i]);
            OUT("\"");
        } else OUT(", \"afh_error\": %d", n);
        n = lx_bt_usb_ask(0x0C2D, par, 3, r, sizeof(r));                /* Read Transmit Power Level, now */
        if (n >= 3) OUT(", \"tx_dbm\": %d", (int8_t)r[2]);
        par[2] = 1;
        n = lx_bt_usb_ask(0x0C2D, par, 3, r, sizeof(r));                /* the most it can */
        if (n >= 3) OUT(", \"tx_max_dbm\": %d", (int8_t)r[2]);
        n = lx_bt_usb_ask(0x1405, par, 2, r, sizeof(r));                /* Read RSSI: from the golden range */
        if (n >= 3) OUT(", \"rssi\": %d", (int8_t)r[2]);
    }
    o = cpu_times(o, end);
    OUT("}");
    return 1;
}

static int tune_job(void *a)
{
    const char *t = a;
    uint8_t addr[6];
    int n = 0;
    bool off = !strcmp(t, "off");
    if (off || sscanf(t, "bitpool %d", &n) == 1) {
        if (n && (n < 8 || n > 53)) return 0;
        lx_bt_speaker_bitpool(n);
        if (!off) return 1;
    }
    if (off || sscanf(t, "span %d", &n) == 1) {
        if (off) n = 11;
        if (n < 0 || n > 24) return 0;
        s_afh_span = n;
        s_afh_chan = -1;
        afh_apply();
        if (!off) return 1;
    }
    if (off || sscanf(t, "mbit %d", &n) == 1) {         /* radio packets: 3 or 2 Mbit/s only, 0 = any */
        if (off) n = 0;
        if (n && n != 2 && n != 3) return 0;
        if (lx_bt_speaker_linked(addr))
            esp_bt_gap_set_acl_pkt_types(addr, n == 3 ? 0x111A : n == 2 ? 0x221C : 0xCC18);
        else if (!off) return 0;
        if (!off) return 1;
    }
    if (off || sscanf(t, "wifi %d", &n) == 1) {         /* the C6's transmit power in dBm, 0 = the board's own */
        if (off) n = 0;
        if (n && (n < 2 || n > 20)) return 0;
        bool done = lx_net_tx_power(n);
        if (!off) return done;
    }
    if (off || sscanf(t, "sleep %d", &n) == 1) {        /* the C6's Wi-Fi modem sleep: 1 as up to bt7 */
        lx_net_sleep(!off && n);
        if (!off) return lx_net_sleeping() == (n != 0);
    }
#if LX_EH3
    if (off || sscanf(t, "keep %d", &n) == 1) {         /* frames the C6 has no room for: 1 kept until it has, 0 dropped */
        lx_hosted_tx_keep = !off && n;
        if (!off) return 1;
    }
#endif
    if (off || sscanf(t, "mute %d", &n) == 1) {
        if (off) n = 0;
        lx_bt_speaker_mute(n != 0);
        return 1;
    }
    if (!strcmp(t, "master")) {                         /* HCI Switch Role */
        uint8_t par[7] = { 0 }, r[4];
        if (!lx_bt_speaker_linked(addr)) return 0;
        for (int i = 0; i < 6; i++) par[i] = addr[5 - i];
        return lx_bt_usb_ask(0x080B, par, 7, r, sizeof(r)) >= 0;
    }
    return 0;
}

/* The ESP32 dongle's serial line: n echoes of 251 bytes, then what each side counted. Between two calls,
 * the dongle's tx minus our rx is what got lost on the way here (both count the answer to one stats call). */
static int link_job(void *a)
{
    static EXT_RAM_BSS_ATTR uint8_t par[251], r[255];
    int n = atoi(a), sent = 0, bad = 0, silent = 0;
    char *o = s_dl, *end = s_dl + sizeof(s_dl) - 1;
    int64_t t = esp_timer_get_time();
    for (; sent < n && sent < 1000 && silent < 5; sent++) {
        for (int k = 0; k < 251; k++) par[k] = (uint8_t)(sent * 31 + k * 7);
        int got = lx_bt_usb_ask(0xFC7B, par, 251, r, sizeof(r));
        if (got != 251 || memcmp(r, par, 251)) bad++;
        if (got == -1) silent++;
    }
    t = esp_timer_get_time() - t;
    lx_bt_serial_t s;
    int got = lx_bt_usb_ask(0xFC7C, NULL, 0, r, sizeof(r));
    if (!lx_bt_usb_serial(&s)) { OUT("not an ESP32 dongle on a serial line"); return 0; }
    OUT("{\"baud\": %lu, \"echoes\": %d, \"bad\": %d, \"silent\": %d, \"ms\": %d, \"tx\": %lu, \"rx\": %lu, \"skipped\": %lu, \"cut\": %lu",
        (unsigned long)s.baud, sent, bad, silent, (int)(t / 1000), (unsigned long)s.tx, (unsigned long)s.rx,
        (unsigned long)s.skipped, (unsigned long)s.cut);
    if (got >= 32) {
        static const char *const k[] = { "rx", "tx", "rx_pkts", "tx_pkts", "resync", "dropped", "overflow", "errors" };
        for (int i = 0; i < 8; i++)
            OUT(", \"dongle_%s\": %lu", k[i], (unsigned long)(r[4 * i] | r[4 * i + 1] << 8 | r[4 * i + 2] << 16 | (uint32_t)r[4 * i + 3] << 24));
    } else OUT(", \"dongle_error\": %d", got);
    OUT("}");
    return 1;
}

/* DevLink's questions to the lx_bt task. That task can be busy with something long, and DevLink serves nobody
 * while it waits: so a question gets 10 s for its turn, else it is taken back. One at a time (DevLink's own
 * lock). st: 0 none, 1 waiting, 2 running, 3 given up, 4 done */
static struct { int (*fn)(void *); char arg[48]; int ret, st; SemaphoreHandle_t done; } s_ask;

static bool ask_move(int from, int to)
{
    return __atomic_compare_exchange_n(&s_ask.st, &from, to, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

static void ask_job(void *a)
{
    (void)a;
    if (ask_move(1, 2)) {
        s_ask.ret = s_ask.fn(s_ask.arg);
        if (ask_move(2, 4)) { xSemaphoreGive(s_ask.done); return; }
    }
    __atomic_store_n(&s_ask.st, 0, __ATOMIC_SEQ_CST);           /* nobody waits for it any more */
}

/* NULL: done, else why not */
static const char *ask(int (*fn)(void *), const char *arg, int *ret)
{
    if (!s_ask.done) s_ask.done = xSemaphoreCreateBinary();
    if (!s_ask.done || !s_jobq) return "no memory";
    job_t j = { .post = ask_job };
    if (__atomic_load_n(&s_ask.st, __ATOMIC_SEQ_CST) == 0) {
        s_ask.fn = fn;
        snprintf(s_ask.arg, sizeof(s_ask.arg), "%s", arg);
        __atomic_store_n(&s_ask.st, 1, __ATOMIC_SEQ_CST);
        if (xQueueSend(s_jobq, &j, pdMS_TO_TICKS(1000)) != pdTRUE) __atomic_store_n(&s_ask.st, 0, __ATOMIC_SEQ_CST);
        else if (xSemaphoreTake(s_ask.done, pdMS_TO_TICKS(10000)) == pdTRUE ||
                 (!ask_move(1, 3) && (xSemaphoreTake(s_ask.done, pdMS_TO_TICKS(15000)) == pdTRUE ||
                                      (!ask_move(2, 3) && xSemaphoreTake(s_ask.done, portMAX_DELAY) == pdTRUE)))) {
            *ret = s_ask.ret;
            __atomic_store_n(&s_ask.st, 0, __ATOMIC_SEQ_CST);
            return NULL;
        }
    }
    static char why[80];
    int64_t since = s_job_t;
    snprintf(why, sizeof(why), "Bluetooth is busy (%s, %d s): try again later", s_job_what[0] ? s_job_what : "a job",
             since ? (int)((esp_timer_get_time() - since) / 1000000) : 0);
    return why;
}

static int hold_job(void *a)
{
    acq_t q = { LX_BT_USER_TEST, true, NULL };
    if (!strcmp(a, "on")) return acquire_job(&q);
    return s_users & LX_BT_USER_TEST ? release_job((void *)(intptr_t)LX_BT_USER_TEST) : 0;
}

static const char *dl_results(void)
{
    char *o = s_dl, *end = s_dl + sizeof(s_dl) - 1;
    int n = lx_bt_speaker_results(s_dl_found, LX_BT_MAX_FOUND);
    if (n < 0) return "scanning";
    s_dl_nfound = n;
    OUT("[");
    for (int i = 0; i < n; i++) {
        const lx_bt_found_t *f = &s_dl_found[i];
        OUT("%s\n {\"addr\": \"%02X:%02X:%02X:%02X:%02X:%02X\", \"name\": ", i ? "," : "",
            f->addr[0], f->addr[1], f->addr[2], f->addr[3], f->addr[4], f->addr[5]);
        json_str(&o, end, f->name);
        OUT(", \"rssi\": %d, \"audio\": %d, \"hid\": %d, \"ble\": %d}", f->rssi, f->audio, f->hid, f->ble);
    }
    OUT("]");
    return s_dl;
}

const char *lx_bt_devlink(const char *cmd)
{
    uint8_t a[6];
    int ret = 0;
    if (!cmd || !cmd[0] || !strcmp(cmd, "status")) return dl_status();
    if (!strcmp(cmd, "scan")) return lx_bt_speaker_scan() ? "scanning" : "no dongle";
    if (!strcmp(cmd, "results")) return dl_results();
    if (!strncmp(cmd, "pair ", 5) && parse_addr(cmd + 5, a)) {
        for (int i = 0; i < s_dl_nfound; i++) {
            const lx_bt_found_t *f = &s_dl_found[i];
            if (memcmp(f->addr, a, 6)) continue;
            if (f->hid) { lx_bt_pads_pair(f); return "pairing a controller"; }
            lx_bt_speaker_pick(f->addr, f->name);
            return "speaker picked";
        }
        if (lx_bt_pads_pair_saved(a)) return "pairing a saved controller again";
        return "not in the last results (scan, then results)";
    }
    if (!strcmp(cmd, "radio") || !strncmp(cmd, "tune ", 5)) {
        if (!s_running || !s_classic) return "no Bluetooth dongle in use";
        const char *why = cmd[0] == 't' ? ask(tune_job, cmd + 5, &ret) : ask(radio_job, "", &ret);
        return why ? why : cmd[0] != 't' ? s_dl : ret == 1 ? "ok" : "refused";
    }
    if (!strncmp(cmd, "link ", 5)) {
        if (!s_running || !s_classic) return "no Bluetooth dongle in use";
        const char *why = ask(link_job, cmd + 5, &ret);
        return why ? why : s_dl;
    }
    if (!strncmp(cmd, "baud ", 5)) return lx_bt_usb_rate((uint32_t)atoi(cmd + 5)) ? "ok" : "refused";
    if (!strcmp(cmd, "hold on") || !strcmp(cmd, "hold off")) {
        const char *why = ask(hold_job, cmd + 5, &ret);
        if (why) return why;
        return ret == 1 || cmd[6] == 'f' ? "ok" : lx_bt_usb_why()[0] ? lx_bt_usb_why() : "Bluetooth did not start";
    }
    if (!strcmp(cmd, "speaker on")) { lx_bt_speaker_enable(true); return "ok"; }
    if (!strcmp(cmd, "speaker off")) { lx_bt_speaker_enable(false); return "ok"; }
    if (!strncmp(cmd, "speaker ", 8) && parse_addr(cmd + 8, a)) {
        const char *name = strlen(cmd) > 25 ? cmd + 26 : "";
        lx_bt_speaker_pick(a, name);
        return "speaker picked";
    }
    if (!strcmp(cmd, "forget-speaker")) { lx_bt_speaker_forget(); return "ok"; }
    if (!strcmp(cmd, "forget-pads")) { lx_bt_pads_forget_all(); return "ok"; }
    return "commands: status | scan | results | pair <addr> | speaker <addr> [name] | speaker on|off | "
           "forget-speaker | forget-pads | radio | tune off|bitpool N|span MHz|mbit 2|3|wifi dBm|sleep 0|1|keep 0|1|mute 0|1|master | "
           "hold on|off | link ECHOES | baud N";
}

#else   /* no Bluedroid: no dongle, no speaker */

void        lx_bt_init(void) {}
bool        lx_bt_supported(void) { return false; }
bool        lx_bt_acquire(int user, bool need_classic, volatile bool *abort) { (void)user; (void)need_classic; (void)abort; return false; }
void        lx_bt_release(int user) { (void)user; }
bool        lx_bt_running(void) { return false; }
bool        lx_bt_classic(void) { return false; }
uint32_t    lx_bt_generation(void) { return 0; }
bool        lx_bt_dongle_present(void) { return false; }
const char *lx_bt_dongle_name(void) { return ""; }
lx_bt_spk_state_t lx_bt_speaker_state(void) { return LX_BT_SPK_OFF; }
const char *lx_bt_speaker_name(void) { return ""; }
bool        lx_bt_speaker_scan(void) { return false; }
int         lx_bt_speaker_results(lx_bt_found_t *out, int max) { (void)out; (void)max; return 0; }
int         lx_bt_speaker_found(lx_bt_found_t *out, int max) { (void)out; (void)max; return 0; }
void        lx_bt_speaker_pick(const uint8_t addr[6], const char *name) { (void)addr; (void)name; }
void        lx_bt_speaker_enable(bool on) { (void)on; }
bool        lx_bt_speaker_enabled(void) { return false; }
void        lx_bt_speaker_forget(void) {}
const char *lx_bt_speaker_error(void) { return ""; }
void        lx_bt_dongle_note(char *out, size_t len) { (void)len; out[0] = 0; }
int         lx_bt_pads_list(lx_bt_pad_t *out, int max) { (void)out; (void)max; return 0; }
int         lx_bt_pads_linked(void) { return 0; }
void        lx_bt_pads_pair(const lx_bt_found_t *f) { (void)f; }
const char *lx_bt_devlink(const char *cmd) { (void)cmd; return "no Bluetooth in this build"; }
bool        lx_bt_pads_pairing(void) { return false; }
void        lx_bt_pads_forget_all(void) {}
const char *lx_bt_pads_error(void) { return ""; }

#endif
