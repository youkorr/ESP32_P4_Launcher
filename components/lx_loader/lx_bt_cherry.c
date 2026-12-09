/* SPDX-License-Identifier: MIT
 * BT6 experimental CherryUSB backend, based on Portall packet readers and
 * the existing Launcher HCI parser/Realtek initialization. Only one host
 * owns the Waveshare HS controller. No ESP-IDF USB host installation.
 */
#include "sdkconfig.h"
#if CONFIG_CHERRYUSB_HOST && CONFIG_BT_BLUEDROID_ENABLED
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "lx_bt_priv.h"
#include "ortho_hci_ledger.h"
#include "usbh_core.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#define H4_CMD 1
#define H4_ACL 2
#define H4_EVT 4
#define ACL_BUF 2048
#define LE_SHARE 4
static const char *TAG="ortho_cherry";
static const char *s_why="";
static struct usbh_hubport *hp;
static struct usb_endpoint_descriptor *ep_evt,*ep_in,*ep_out;
static uint8_t iface,hub,port;
static char name[48];
static volatile bool s_present,s_streaming,s_opening,s_probe;
static volatile uint16_t s_probe_op;
static uint8_t s_pev[258],s_ev[258],s_acl[1+ACL_BUF];
static int s_ev_len,s_acl_len;
static bool s_fake_p1,s_fake_le;
static uint8_t s_le_share;
static uint32_t s_sent;
static SemaphoreHandle_t s_probe_sem,tx_lock;
static QueueHandle_t arrivals;
static const esp_bluedroid_hci_driver_callbacks_t *s_host_cb;
static volatile int readers;
static volatile bool lost_pending;
static struct usbh_urb evt_urb,acl_urb,out_urb;
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t evt_pkt[64];
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t acl_pkt[512];
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t cmd_buf[320];
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t tx_buf[1152];
static unsigned errors;
static void usb_send(uint8_t *data,uint16_t len);
static void deliver(uint8_t *p, int len)
{
    const esp_bluedroid_hci_driver_callbacks_t *cb=s_host_cb;
    if(cb && s_streaming && s_present){
        if(p[0]==H4_EVT && len>=3)ortho_ledger_received(p+1,(uint16_t)(len-1));
        cb->notify_host_recv(p,(uint16_t)len);
    }
}

/* Counterfeit CSR8510 dongles (0A12:0001, HCI revision = LMP subversion 0x1d86) answer Read Local
 * Extended Features page 0 with "last page 0" though they support LE and set the extended features
 * bit. Bluedroid looks for the LE host bit on page 1, finds no page 1, decides there is no BLE and
 * then asserts (BLE is built in). Such a reply says "last page 1" here, and page 1 is answered
 * here too (usb_send) with the host bits Bluedroid has just set: SSP, LE, LE + BR/EDR. */
/* Classic calls (pages) and their outcome in the log: the dongle has held some for 25 s or more */
static void trace_calls(void)
{
    const uint8_t *e = s_ev;
    if (e[1] == 0x0F && e[2] >= 4 && e[5] == 0x05 && e[6] == 0x04)                 /* Command Status */
        ESP_LOGI(TAG, "call accepted (status 0x%02X, %d commands free)", e[3], e[4]);
    else if (e[1] == 0x03 && e[2] >= 11)                                           /* Connection Complete */
        ESP_LOGI(TAG, "call %02X:%02X:%02X:%02X:%02X:%02X: %s (0x%02X)", e[11], e[10], e[9], e[8], e[7], e[6],
                 e[3] ? "failed" : "connected", e[3]);
    else if (e[1] == 0x04 && e[2] >= 10)                                           /* Connection Request */
        ESP_LOGI(TAG, "%02X:%02X:%02X:%02X:%02X:%02X calls us", e[8], e[7], e[6], e[5], e[4], e[3]);
    else if (e[1] == 0x12 && e[2] >= 8)                                            /* Role Change */
        ESP_LOGI(TAG, "%02X:%02X:%02X:%02X:%02X:%02X: board is %s (0x%02X)", e[9], e[8], e[7], e[6], e[5], e[4],
                 e[10] ? "slave" : "master", e[3]);
}

/* An old dongle (before Bluetooth 1.2/2.1) refuses a command it doesn't know (Read Local Supported
 * Commands, Read Local Extended Features, ...) with Command Status. Bluedroid waits for a Command
 * Complete and asserts on a failed one, so the refusal becomes a success here (controller,
 * information and status commands: all answer with Command Complete): supported commands none,
 * extended features from the dongle's own features (+ LE, see s_fake_le), anything else zeros. */
static uint8_t s_feat0[8];              /* the old dongle's LMP features (+ LE) */
static uint8_t s_ext_page;              /* page of the last Read Local Extended Features */

static void fix_status(void)
{
    uint8_t *e = s_ev;
    if (!s_fake_le || e[1] != 0x0F || e[2] < 4 || !e[3]) return;
    uint8_t ogf = e[6] >> 2;
    if (ogf != 0x03 && ogf != 0x04 && ogf != 0x05) return;
    uint8_t st = e[3], n = e[4], lo = e[5], hi = e[6];
    memset(e + 1, 0, 2 + 4 + 64);
    e[1] = 0x0E; e[2] = 4 + 64; e[3] = n; e[4] = lo; e[5] = hi; e[6] = 0;
    if (lo == 0x04 && hi == 0x10) {                         /* Read Local Extended Features */
        e[7] = s_ext_page;
        e[8] = 1;
        if (s_ext_page == 0) memcpy(e + 9, s_feat0, 8);
        else if (s_ext_page == 1) e[9] = 0x07;              /* host: SSP, LE, LE + BR/EDR */
    }
    s_ev_len = 2 + 4 + 64;
    ESP_LOGW(TAG, "command %02X%02X unknown to the dongle (0x%02X): answered here", hi, lo, st);
}

static void fix_features(void)
{
    uint8_t *e = s_ev;
    if (s_fake_le && e[1] == 0x0E && e[2] >= 12 && e[4] == 0x03 && e[5] == 0x10 && !e[6])
        e[7 + 4] |= 0x40;                                   /* Read Local Supported Features: "LE" */
    if (s_fake_le && e[1] == 0x0E && e[2] >= 14 && e[4] == 0x04 && e[5] == 0x10 && !e[6] && !e[7]) {
        e[9 + 4] |= 0x40;                                   /* extended page 0: "LE", and a page 1 */
        if (!e[8]) e[8] = 1;
        s_fake_p1 = true;
        return;
    }
    if (e[1] != 0x0E || e[2] < 14 || e[4] != 0x04 || e[5] != 0x10 || e[6] || e[7] || e[8]) return;
    if (!(e[13] & 0x40)) return;                            /* page 0 byte 4 bit 6: LE supported */
    e[8] = 1;
    if (!s_fake_p1) ESP_LOGW(TAG, "dongle reports no features page 1: answering it here");
    s_fake_p1 = true;
}

/*
 * A dongle with no LE buffers of its own (LE Read Buffer Size = 0, the CSR8510: 10 ACL buffers in
 * all) shares them, and Bluedroid then gives all LE links together a single transmit credit. The
 * dongle sometimes holds an LE packet for seconds; with one credit that stops every BLE pad's
 * requests (MTU, service search, encryption, pairing). So the buffers are split here: LE_SHARE for
 * LE, the rest for Classic, by adjusting the two replies; the dongle is never given more packets
 * than it has buffers. The split also keeps the dongle working with a speaker and a Classic pad
 * linked: given all 10, the speaker's stream stopped for good when a DualShock 4 connected, and the
 * dongle reset (hardware error 0x28).
 */
static void fix_buffers(void)
{
    uint8_t *e = s_ev;
    if (!s_le_share || e[1] != 0x0E || e[2] < 4 || e[6]) return;
    uint16_t op = (uint16_t)(e[4] | e[5] << 8);
    if (op == 0x1005 && e[2] >= 11) {                        /* Read Buffer Size: ACL count at 10..11 */
        uint16_t n = (uint16_t)(e[10] | e[11] << 8);
        if (n > s_le_share + 2) { n -= s_le_share; e[10] = (uint8_t)n; e[11] = (uint8_t)(n >> 8); }
        else s_le_share = 0;
    } else if (op == 0x2002 && e[2] >= 7 && !e[9] && !(e[7] | e[8])) {  /* LE Read Buffer Size: none */
        e[7] = 251; e[8] = 0;                                /* the ACL buffers hold 310 bytes */
        e[9] = s_le_share;
        ESP_LOGI(TAG, "dongle has no LE buffers: %d of its ACL buffers go to LE", s_le_share);
    }
}

/* ACL packets sent per link and not yet completed by the controller (Number of Completed Packets) */
#define N_TRACK 8
static struct { uint16_t h; int16_t n; int64_t t; } s_out[N_TRACK];

static void out_count(uint16_t h, int d)
{
    int free_i = -1;
    for (int i = 0; i < N_TRACK; i++) {
        if (s_out[i].n && s_out[i].h == h) {
            s_out[i].n += d;
            if (s_out[i].n < 0) s_out[i].n = 0;
            if (d > 0) s_out[i].t = esp_timer_get_time();
            return;
        }
        if (!s_out[i].n && free_i < 0) free_i = i;
    }
    if (d > 0 && free_i >= 0) { s_out[free_i].h = h; s_out[free_i].n = (int16_t)d; s_out[free_i].t = esp_timer_get_time(); }
}

static void count_out(void)
{
    if (s_ev[1] == 0x13 && s_ev[2] >= 1) {                     /* Number of Completed Packets */
        int n = s_ev[3];
        for (int i = 0; i < n && 4 + 4 * i + 3 < 1 + s_ev_len + 1; i++) {
            const uint8_t *q = &s_ev[4 + 4 * i];
            out_count((uint16_t)((q[0] | q[1] << 8) & 0x0FFF), -(int)(q[2] | q[3] << 8));
        }
    } else if (s_ev[1] == 0x05 && s_ev[2] >= 4 && s_ev[3] == 0) {  /* Disconnection Complete */
        uint16_t h = (uint16_t)((s_ev[4] | s_ev[5] << 8) & 0x0FFF);
        for (int i = 0; i < N_TRACK; i++) if (s_out[i].h == h) s_out[i].n = 0;
    }
}

int lx_bt_usb_unacked(char *buf, int size)
{
    int o = 0, total = 0;
    int64_t now = esp_timer_get_time();
    buf[0] = 0;
    for (int i = 0; i < N_TRACK; i++) {
        if (!s_out[i].n) continue;
        total += s_out[i].n;
        if (o < size - 24) o += snprintf(buf + o, size - o, "%s0x%x:%d/%dms", o ? " " : "", s_out[i].h, s_out[i].n,
                                         (int)((now - s_out[i].t) / 1000));
    }
    return total;
}

/* Interrupt IN: one packet per transfer; an event longer than the endpoint's 16 bytes comes in pieces */
static void evt_feed(const uint8_t *p, int n)
{
    while (n > 0) {
        int want = s_ev_len < 2 ? 2 - s_ev_len : 2 + s_ev[2] - s_ev_len;
        int k = n < want ? n : want;
        memcpy(&s_ev[1 + s_ev_len], p, k);
        s_ev_len += k;
        p += k;
        n -= k;
        if (s_ev_len >= 2 && s_ev_len == 2 + s_ev[2]) {
            s_ev[0] = H4_EVT;
            if (s_probe && s_ev[1] == 0x0E && s_ev[2] >= 3 && (s_ev[4] | s_ev[5] << 8) == s_probe_op) {
                memcpy(s_pev, s_ev, 1 + s_ev_len);      /* the probe's reply: kept here */
                s_probe = false;
                xSemaphoreGive(s_probe_sem);
            } else if (s_probe && s_opening) {
                /* while opening, a late reply to an earlier probe is dropped */
            } else {
                fix_status();
                fix_features();
                fix_buffers();
                count_out();
                trace_calls();
                deliver(s_ev, 1 + s_ev_len);
            }
            s_ev_len = 0;
        }
    }
}

/* Bulk IN: a byte stream of ACL packets (handle 2, length 2, data) */
static void acl_feed(const uint8_t *p, int n)
{
    while (n > 0) {
        int total = s_acl_len >= 4 ? 4 + (s_acl[3] | s_acl[4] << 8) : 4;
        if (total > ACL_BUF) {
            ESP_LOGW(TAG, "ACL packet of %d bytes: dropped", total);
            s_acl_len = 0;                  /* lost sync; the rest of this transfer goes too */
            return;
        }
        int k = total - s_acl_len;
        if (k > n) k = n;
        memcpy(&s_acl[1 + s_acl_len], p, k);
        s_acl_len += k;
        p += k;
        n -= k;
        if (s_acl_len >= 4 && s_acl_len == 4 + (s_acl[3] | s_acl[4] << 8)) {
            s_acl[0] = H4_ACL;
            deliver(s_acl, 1 + s_acl_len);
            s_acl_len = 0;
        }
    }
}


static void refuse(const uint8_t *cmd, int len)
{
    if (!s_host_cb) return;
    if (len >= 6 && cmd[1] == 0x06 && cmd[2] == 0x04) {
        uint8_t st[] = { H4_EVT, 0x0F, 4, 0x00, 1, 0x06, 0x04 };
        uint8_t dc[] = { H4_EVT, 0x05, 4, 0x00, cmd[4], cmd[5], 0x16 };   /* reason: local host terminated */
        s_host_cb->notify_host_recv(st, sizeof(st));
        s_host_cb->notify_host_recv(dc, sizeof(dc));
        return;
    }
    uint8_t r[] = { H4_EVT, 0x0F, 4, 0x0C, 1, cmd[1], cmd[2] };
    s_host_cb->notify_host_recv(r, sizeof(r));
}


static void usb_send(uint8_t *data,uint16_t len)
{
    if(!data || !len)return;
    uint8_t type=data[0];
    if(!s_present||!s_streaming){if(type==H4_CMD&&len>=4)refuse(data,len);return;}
    /* A Bluetooth 2.x/3.0 dongle (no LE): Bluedroid, built with BLE, asserts without it, so its LE
     * commands are answered here: done, nothing to report (zeros). Classic works as on any dongle;
     * BLE pads and scans find nothing. */
    if (type == H4_CMD && len >= 5 && data[1] == 0x04 && data[2] == 0x10) s_ext_page = data[4];
    if (type == H4_CMD && s_fake_le && len >= 4 && ((data[2] >> 2) == 0x08 ||
                                                    (data[1] == 0x6D && data[2] == 0x0C))) {  /* LE, Write LE Host Support */
        uint8_t r[3 + 4 + 16] = { H4_EVT, 0x0E, 4 + 16, 1, data[1], data[2], 0 };
        if (data[1] == 0x02 && data[2] == 0x20) { r[7] = 251; r[9] = 2; }   /* LE Read Buffer Size: 2 x 251 */
        if (s_host_cb) s_host_cb->notify_host_recv(r, sizeof(r));
        return;
    }
    if (type == H4_CMD && s_fake_p1 && len >= 5 && data[1] == 0x04 && data[2] == 0x10 && data[4] >= 1) {
        uint8_t r[] = { H4_EVT, 0x0E, 14, 1, 0x04, 0x10, 0, data[4], 1,
                        data[4] == 1 ? 0x07 : 0, 0, 0, 0, 0, 0, 0, 0 };
        if (s_host_cb) s_host_cb->notify_host_recv(r, sizeof(r));
        return;
    }
    /* No sniff mode: Bluedroid puts an idle-looking link in sniff (a gamepad's every ~34 ms: input
     * lag, and DualShock 4s dropped the link). The dongle runs on USB power, so the "sniff allowed"
     * bit is cleared from the link policies Bluedroid writes, and the controller refuses sniff. */
    if (type == H4_CMD && len >= 6 && data[2] == 0x08) {
        if (data[1] == 0x0F) data[4] &= ~0x04;                  /* Write Default Link Policy Settings */
        else if (data[1] == 0x0D && len >= 8) data[6] &= ~0x04; /* Write Link Policy Settings (handle, policy) */
    }
    /* Always master: Bluedroid accepts the first incoming link (a DualShock 4 coming back on PS, a
     * speaker calling at power-on) as slave, so with a second link the board sits in two piconets
     * (scatternet). This dongle copes badly: links drop (supervision timeout) and calls go unheard.
     * As master of every link (role switch on accept) both share one piconet the board schedules. */
    if (type == H4_CMD && len >= 11 && data[1] == 0x09 && data[2] == 0x04 && data[10] != 0x00) {   /* Accept Connection Request */
        data[10] = 0x00;
        ESP_LOGI(TAG, "accepting %02X:%02X:%02X:%02X:%02X:%02X as master", data[9], data[8], data[7], data[6], data[5], data[4]);
    }
    if (type == H4_CMD && len >= 10 && data[1] == 0x05 && data[2] == 0x04)    /* Create Connection */
        ESP_LOGI(TAG, "call %02X:%02X:%02X:%02X:%02X:%02X", data[9], data[8], data[7], data[6], data[5], data[4]);
    if (type == H4_CMD && len >= 10 && data[1] == 0x08 && data[2] == 0x04)
        ESP_LOGI(TAG, "call cancelled");

    if(!tx_lock||xSemaphoreTake(tx_lock,pdMS_TO_TICKS(1500))!=pdTRUE){
        if(type==H4_CMD&&len>=4)refuse(data,len);
        return;
    }
    int err=-1;
    if(s_present&&s_streaming&&hp){
        if(type==H4_CMD&&len>=4&&len-1<=258){
            struct usb_setup_packet *setup=hp->setup;
            setup->bmRequestType=0x20;setup->bRequest=0;setup->wValue=0;
            setup->wIndex=iface;setup->wLength=len-1;
            memcpy(cmd_buf,data+1,len-1);
            if(s_host_cb)ortho_ledger_sent(data+1,len-1,(uint32_t)(esp_timer_get_time()/1000));
            err=usbh_control_transfer(hp,setup,cmd_buf);
        }else if(type==H4_ACL&&len>1&&len-1<=sizeof(tx_buf)){
            memcpy(tx_buf,data+1,len-1);
            usbh_bulk_urb_fill(&out_urb,hp,ep_out,tx_buf,len-1,1000,NULL,NULL);
            err=usbh_submit_urb(&out_urb);
            if(err>=0){s_sent++;if(len>=3)out_count((data[1]|data[2]<<8)&0xfff,1);}
        }
    }
    xSemaphoreGive(tx_lock);
    if(err<0){
        __atomic_add_fetch(&errors,1,__ATOMIC_RELAXED);
        if(err==-USB_ERR_NODEV||err==-USB_ERR_NOTCONN||err==-USB_ERR_SHUTDOWN){s_present=false;s_streaming=false;lost_pending=true;}
        else if(type==H4_CMD&&len>=4&&!s_opening){s_present=false;s_streaming=false;lost_pending=true;}
    }
}
static bool available(void){return true;}
static esp_err_t register_cb(const esp_bluedroid_hci_driver_callbacks_t *cb){
    ortho_ledger_reset();s_host_cb=cb;return ESP_OK;
}
static const esp_bluedroid_hci_driver_operations_t ops={.send=usb_send,.check_send_available=available,.register_host_callback=register_cb};
const esp_bluedroid_hci_driver_operations_t *lx_bt_usb_ops(void){return &ops;}
uint32_t lx_bt_usb_sent(void){return s_sent;}
bool lx_bt_usb_serial_stats(uint32_t *rx,uint32_t *skipped){(void)rx;(void)skipped;return false;}
bool lx_bt_usb_present(void){return s_present;}
const char *lx_bt_usb_name(void){return name;}
const char *lx_bt_usb_why(void){return s_why;}
static bool probe_p(uint16_t op, const uint8_t *par, int n, int ms)
{
    if (!s_probe_sem) return false;
    xSemaphoreTake(s_probe_sem, 0);
    s_probe_op = op;
    s_probe = true;
    if(n < 0 || n > 255 || (n && !par)) { s_probe=false; return false; }
    uint8_t cmd[4 + 255] = { H4_CMD, op & 0xFF, op >> 8, (uint8_t)n };
    if(n) memcpy(cmd + 4, par, n);
    usb_send(cmd, 4 + n);
    bool got = xSemaphoreTake(s_probe_sem, pdMS_TO_TICKS(ms)) == pdTRUE;
    s_probe = false;
    if (!got) ESP_LOGW(TAG, "no reply to command %04x in %d ms", op, ms);
    return got;
}

static bool probe(uint16_t op, int ms) { return probe_p(op, NULL, 0, ms); }

/* Portall's proven Realtek ROM initialization, using the existing Launcher
 * USB HCI command/complete transport. Prepared image is generated from
 * the pinned Portall files, not written to the dongle's nonvolatile memory. */
#if __has_include("ortho_rtl8761bu_generated.h")
#include "ortho_rtl8761bu_generated.h"
#define ORTHO_RTL_PATCH 1
#endif

static bool probe_ok(uint16_t op, const uint8_t *par, int n, int ms, unsigned min_payload)
{
    memset(s_pev,0,sizeof(s_pev));
    return probe_p(op,par,n,ms) && s_pev[1]==0x0e && s_pev[2]>=min_payload &&
           (s_pev[4]|(s_pev[5]<<8))==op && s_pev[6]==0;
}
static bool rtl_initialize(void)
{
    if(!probe_ok(0x1001,NULL,0,2000,12)){
        ESP_LOGW(TAG,"ortho_bt: cannot read local version; continuing normal probe");
        return true;
    }
    unsigned hci=s_pev[7], rev=s_pev[8]|(s_pev[9]<<8);
    unsigned manufacturer=s_pev[11]|(s_pev[12]<<8), sub=s_pev[13]|(s_pev[14]<<8);
    ESP_LOGI(TAG,"ortho_bt: manufacturer=%u HCI=%u revision=%04x subversion=%04x",manufacturer,hci,rev,sub);
    if(manufacturer!=93 || hci!=10 || rev!=0x000b || sub!=0x8761) return true;
    ESP_LOGI(TAG,"ortho_bt: RTL8761BU running ROM, loading Portall patch");
#if ORTHO_RTL_PATCH
    if(!probe_ok(0xfc6d,NULL,0,2000,5)){
        s_why="Realtek ROM version read failed"; return false;
    }
    unsigned rom=s_pev[7];
    const uint8_t *image=NULL; size_t length=0;
    for(unsigned i=0;i<sizeof(ortho_rtl_images)/sizeof(ortho_rtl_images[0]);i++){
        if(ortho_rtl_images[i].rom==rom){image=ortho_rtl_images[i].data;length=ortho_rtl_images[i].size;break;}
    }
    if(!image){s_why="Realtek ROM not covered by bundled patch";return false;}
    unsigned fragments=length/252+1;
    ESP_LOGI(TAG,"ortho_bt: ROM %u patch %u bytes (%u fragments)",rom,(unsigned)length,fragments);
    for(unsigned i=0;i<fragments;i++){
        uint8_t packet[253];
        unsigned count=i+1==fragments?length%252:252;
        packet[0]=i<=127?i:((i-128)%127+1);
        if(i+1==fragments)packet[0]|=0x80;
        if(count)memcpy(packet+1,image+i*252,count);
        if(!probe_ok(0xfc20,packet,count+1,2000,4)){
            ESP_LOGE(TAG,"ortho_bt: Realtek patch failed fragment %u/%u",i+1,fragments);
            s_why="Realtek patch failed; unplug dongle and retry";return false;
        }
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    if(!probe_ok(0x1001,NULL,0,2000,12)){
        s_why="Realtek patch version check failed";return false;
    }
    rev=s_pev[8]|(s_pev[9]<<8);sub=s_pev[13]|(s_pev[14]<<8);
    if(rev==0x000b && sub==0x8761){
        s_why="Realtek still reports ROM after patch";return false;
    }
    ESP_LOGI(TAG,"ortho_bt: patch verified revision=%04x subversion=%04x",rev,sub);
    return true;
#else
    s_why="RTL8761BU patch not included in this build";return false;
#endif
}

static void reader(void *arg){
    bool event=(uintptr_t)arg!=0;
    struct usb_endpoint_descriptor *ep=event?ep_evt:ep_in;
    struct usbh_urb *urb=event?&evt_urb:&acl_urb;
    uint8_t *buf=event?evt_pkt:acl_pkt;
    unsigned mps=USB_GET_MAXPACKETSIZE(ep->wMaxPacketSize);
    while(s_present&&s_streaming){
        if(event)usbh_int_urb_fill(urb,hp,ep,buf,mps,1000,NULL,NULL);
        else usbh_bulk_urb_fill(urb,hp,ep,buf,mps,1000,NULL,NULL);
        int e=usbh_submit_urb(urb);
        if(e<0){
            if(e==-USB_ERR_NODEV||e==-USB_ERR_NOTCONN||e==-USB_ERR_SHUTDOWN){
                s_present=false;s_streaming=false;lost_pending=true;break;
            }
            vTaskDelay(pdMS_TO_TICKS(5));continue;
        }
        if(s_present&&s_streaming&&urb->actual_length>0&&urb->actual_length<=mps){
            if(event)evt_feed(buf,urb->actual_length);
            else acl_feed(buf,urb->actual_length);
        }else vTaskDelay(1);
    }
    __atomic_sub_fetch(&readers,1,__ATOMIC_RELEASE);vTaskDelete(NULL);
}
static bool start_reader(bool evt){
    __atomic_add_fetch(&readers,1,__ATOMIC_RELAXED);
    if(xTaskCreate(reader,evt?"cherry_evt":"cherry_acl",4096,(void*)(uintptr_t)evt,6,NULL)==pdPASS)return true;
    __atomic_sub_fetch(&readers,1,__ATOMIC_RELEASE);return false;
}
void lx_bt_usb_close(void){
    s_streaming=false;s_host_cb=NULL;
    for(int i=0;i<150&&__atomic_load_n(&readers,__ATOMIC_ACQUIRE);i++)vTaskDelay(pdMS_TO_TICKS(10));
}
bool lx_bt_usb_open(void){
    if(!s_present||lost_pending||__atomic_load_n(&readers,__ATOMIC_ACQUIRE)){s_why="CherryUSB not ready";return false;}
    memset(&evt_urb,0,sizeof(evt_urb));memset(&acl_urb,0,sizeof(acl_urb));memset(&out_urb,0,sizeof(out_urb));
    memset(s_out,0,sizeof(s_out));s_ev_len=s_acl_len=0;s_fake_p1=s_fake_le=false;s_le_share=0;
    s_opening=true;s_streaming=true;s_why="";
    bool ok=start_reader(true)&&start_reader(false);
    if(ok)ok=probe_ok(0x0c03,NULL,0,3000,4)||probe_ok(0x0c03,NULL,0,3000,4);
    if(ok)ok=rtl_initialize();
    if(ok)ok=probe_ok(0x1003,NULL,0,2000,12);
    if(ok){
        s_fake_le=!(s_pev[11]&0x40);
        if(s_fake_le){memcpy(s_feat0,s_pev+7,8);s_feat0[4]|=0x40;}
        else if(probe_ok(0x2002,NULL,0,1000,7)&&!s_pev[9])s_le_share=LE_SHARE;
    }
    s_opening=false;
    if(!ok){if(!s_why[0])s_why="CherryUSB HCI probe failed";lx_bt_usb_close();}
    ESP_LOGI(TAG,"HCI probe %s (%s)",ok?"OK":"failed",s_why);
    return ok;
}
typedef struct {uint8_t h,p,e;} arrival_t;
static void on_usb(uint8_t bus,uint8_t h,uint8_t p,uint8_t intf,uint8_t e){
    (void)bus;(void)intf;
    if(e==USBH_EVENT_DEVICE_DISCONNECTED&&s_present&&h==hub&&p==port){
        s_present=false;s_streaming=false;lost_pending=true;
    }
    if(e==USBH_EVENT_DEVICE_CONFIGURED&&arrivals){arrival_t a={h,p,e};xQueueSend(arrivals,&a,0);}
}
static void inspect(arrival_t a){
    struct usbh_hubport *h=usbh_find_hubport(0,a.h,a.p);
    if(!h||!h->connected||s_present)return;
    unsigned n=h->config.config_desc.bNumInterfaces;
    if(n>CONFIG_USBHOST_MAX_INTERFACES)n=CONFIG_USBHOST_MAX_INTERFACES;
    for(unsigned i=0;i<n;i++){
        struct usbh_interface_altsetting *alt=&h->config.intf[i].altsetting[0];
        struct usb_interface_descriptor *d=&alt->intf_desc;
        if((d->bInterfaceClass!=0xe0&&d->bInterfaceClass!=0xff)||d->bInterfaceSubClass!=1||d->bInterfaceProtocol!=1)continue;
        struct usb_endpoint_descriptor *ev=NULL,*in=NULL,*out=NULL;
        unsigned ne=d->bNumEndpoints;if(ne>CONFIG_USBHOST_MAX_ENDPOINTS)ne=CONFIG_USBHOST_MAX_ENDPOINTS;
        for(unsigned j=0;j<ne;j++){
            struct usb_endpoint_descriptor *e=&alt->ep[j].ep_desc;
            unsigned type=e->bmAttributes&3;
            if(type==3&&(e->bEndpointAddress&0x80))ev=e;
            if(type==2){if(e->bEndpointAddress&0x80)in=e;else out=e;}
        }
        if(!ev||!in||!out)continue;
        unsigned em=USB_GET_MAXPACKETSIZE(ev->wMaxPacketSize),am=USB_GET_MAXPACKETSIZE(in->wMaxPacketSize);
        if(!em||em>sizeof(evt_pkt)||!am||am>sizeof(acl_pkt))continue;
        hp=h;ep_evt=ev;ep_in=in;ep_out=out;iface=d->bInterfaceNumber;hub=a.h;port=a.p;
        snprintf(name,sizeof(name),"USB BT %04x:%04x",h->device_desc.idVendor,h->device_desc.idProduct);
        s_present=true;ESP_LOGI(TAG,"%s configured, MPS event=%u ACL=%u",name,em,am);
        lx_bt_speaker_dongle(true);lx_bt_pads_dongle(true);return;
    }
}
static void ledger_emit(const uint8_t *p,uint16_t n){
    uint8_t frame[259];if(n>258)return;frame[0]=H4_EVT;memcpy(frame+1,p,n);
    if(s_host_cb)s_host_cb->notify_host_recv(frame,n+1);
}
static void host_task(void *arg){
    (void)arg;
    int e=usbh_initialize(0,ESP_USB_HS0_BASE,on_usb);
    ESP_LOGI(TAG,"CherryUSB 1.6.1 HS host exclusive, init=%d",e);
    if(e){vTaskDelete(NULL);return;}
    arrival_t pending={0};bool have=false,notified=false;
    for(;;){
        if(lost_pending&&!__atomic_load_n(&readers,__ATOMIC_ACQUIRE)){
            if(!notified){
                if(lx_bt_running()&&s_host_cb)ESP_LOGW(TAG,"HCI loss: %u events",ortho_ledger_lost(ledger_emit));
                lx_bt_transport_lost();lx_bt_speaker_dongle(false);lx_bt_pads_dongle(false);notified=true;
            }
            if(!lx_bt_running()&&!s_opening){lost_pending=false;notified=false;}
        }
        if(!lost_pending&&!s_opening&&!__atomic_load_n(&readers,__ATOMIC_ACQUIRE)&&have){inspect(pending);have=false;}
        arrival_t a;
        if(xQueueReceive(arrivals,&a,pdMS_TO_TICKS(50))==pdTRUE){pending=a;have=true;}
    }
}
void lx_bt_usb_init(void){
    if(arrivals)return;
    arrivals=xQueueCreate(8,sizeof(arrival_t));tx_lock=xSemaphoreCreateMutex();s_probe_sem=xSemaphoreCreateBinary();
    if(!arrivals||!tx_lock||!s_probe_sem){ESP_LOGE(TAG,"CherryUSB resources unavailable");return;}
    if(xTaskCreate(host_task,"cherry_host",4096,NULL,5,NULL)!=pdPASS)ESP_LOGE(TAG,"CherryUSB task failed");
}
#endif
