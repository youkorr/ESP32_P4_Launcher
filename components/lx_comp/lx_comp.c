/*
 * Display compositor — see lx_comp.h.
 *
 * Coordinates: apps and the launcher think in landscape (W x H). The panel may
 * be mounted rotated (bsp_info()->display_rot, counter-clockwise like the PPA's
 * rotation angle), so a landscape rect is mapped to its panel rect here and the
 * PPA rotates the pixels on the way.
 */
#include "lx_comp.h"
#include "lx_common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "driver/ppa.h"
#include "esp_async_memcpy.h"
#include "esp_cache.h"
#include "esp_memory_utils.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lx_gfx.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "lx_comp";


#define MAX_BUFFERS   2           /* an app's own buffers */
#define MAX_FBS       3           /* a panel surface's buffers are the framebuffers */
_Static_assert(MAX_FBS >= MAX_BUFFERS, "buf[] holds an app's own buffers too");
#define FLIP_WAIT_MS  100
#define PPA_SCALE_Q   16          /* PPA scale has 4 fractional bits */

struct lx_surface {
    int w, h;
    lx_scale_t scale;
    bool panel;                   /* LX_SURF_PANEL: buf[] are the framebuffers, cur the one lock() gave */
    int nbuf, cur;
    uint16_t *buf[MAX_FBS];       /* MAX_BUFFERS of the app's own, or the framebuffers */
    size_t alloc;                 /* bytes of each buffer, past the picture's own rows: see create */
    lx_rect_t dst;                /* landscape rect on the display */
    float sx, sy;                 /* quantised PPA scale factors   */
    uint32_t frames;
    int64_t  t_first, t_ppa, t_wait;   /* stats */
};

static SemaphoreHandle_t s_lock;
static ppa_client_handle_t s_srm;
static ppa_client_handle_t s_blend;        /* lx_comp_blit, registered on first use */
static ppa_client_handle_t s_fill;         /* lx_comp_fill */
static void *s_tmp;                        /* lx_comp_blit: the scaled/turned picture */
static size_t s_tmp_size;
static uint8_t *s_yuv;                     /* lx_comp_blit_yuv: the frame in the PPA's YUV420 layout */
static size_t s_yuv_size;
static SemaphoreHandle_t s_yuv_lock;      /* s_yuv: taken before s_lock, never inside it */
/* s_surface and its buffers for lx_comp_buffer_room (the JPEG decoder asks it before every decode).
 * Not s_lock: the present worker holds that through a whole PPA copy (~22 ms for 1024x600), so the
 * app's next decode waited for the copy of the last picture instead of running beside it. Taken
 * inside s_lock where the surface changes, alone in lx_comp_buffer_room: never around anything else. */
static SemaphoreHandle_t s_room_lock;
#define STRIP_BYTES 16384
static uint8_t *s_strip[2];                /* blit_yuv at scale 1: strips of packed rows (internal RAM) */
static ppa_client_handle_t s_srm_strip;    /* their SRM, not blocking: the next strip is packed meanwhile */
static SemaphoreHandle_t s_strip_done;

static bool IRAM_ATTR strip_done_cb(ppa_client_handle_t c, ppa_event_data_t *e, void *arg)
{
    BaseType_t woke = pdFALSE;
    xSemaphoreGiveFromISR(s_strip_done, &woke);
    return woke == pdTRUE;
}

/* The non-blocking SRM client and its "done", for blit_yuv's strips and present_job's bands (both under s_lock) */
static bool strip_client(void)
{
    if (!s_strip_done) s_strip_done = xSemaphoreCreateBinary();
    if (!s_strip_done) return false;
    if (!s_srm_strip) {
        ppa_client_config_t cfg = { .oper_type = PPA_OPERATION_SRM, .max_pending_trans_num = 1 };
        if (ppa_register_client(&cfg, &s_srm_strip) != ESP_OK) return false;
        ppa_event_callbacks_t cbs = { .on_trans_done = strip_done_cb };
        if (ppa_client_register_event_callbacks(s_srm_strip, &cbs) != ESP_OK) {
            ppa_unregister_client(s_srm_strip);
            s_srm_strip = NULL;
            return false;
        }
    }
    return true;
}

static bool strip_init(void)
{
    if (!strip_client()) return false;
    for (int i = 0; i < 2; i++)
        if (!s_strip[i]) s_strip[i] = heap_caps_aligned_alloc(LX_CACHE_LINE, STRIP_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    return s_strip[0] && s_strip[1];
}
/* A scaled app picture (Fluide: 816x480 onto the 7B) is read by the PPA out of PSRAM in 16x16 macro blocks,
 * and that read, not the scaling, is most of the copy's time. So it goes through internal RAM a band of whole
 * rows at a time: the AXI GDMA copies the next band while the PPA scales the one before from internal RAM.
 * Measured with youkorr/ppa-alternative- on a Waveshare 7B: 1024x600 turned 180 straight from PSRAM 31.6 ms,
 * through bands of 32 rows 12.4 ms. A band is a multiple of 16 rows, so each one scales to whole rows and the
 * bands add up to the plain copy's rows. Anything this cannot take is the plain copy. */
#define BAND_ROWS_MAX 32
#define BAND_ROWS_MIN 16
#define BAND_BYTES_MAX (56 * 1024)         /* each of the two: apps, SD and Wi-Fi need internal RAM too */
#define BAND_WAIT_MS  100
static uint8_t *s_band[2];
static size_t s_band_bytes;
static int s_band_rows;                    /* rows a band holds, at width s_band_w; 0: none */
static int s_band_w;
static bool s_band_broken;                 /* a copy or a scale never finished: bands no more, never freed */
static async_memcpy_handle_t s_copier;
static SemaphoreHandle_t s_band_copied;
static uint32_t s_banded, s_plain;         /* scaled pictures each way, for app_stats */

static bool IRAM_ATTR band_copied_cb(async_memcpy_handle_t m, async_memcpy_event_t *e, void *arg)
{
    BaseType_t woke = pdFALSE;
    xSemaphoreGiveFromISR(s_band_copied, &woke);
    return woke == pdTRUE;
}

static void band_free(void)
{
    if (s_band_broken) return;              /* a copy may still land in them */
    for (int i = 0; i < 2; i++) {
        heap_caps_free(s_band[i]);
        s_band[i] = NULL;
    }
    s_band_bytes = 0;
    s_band_rows = s_band_w = 0;
}

/* rows of a picture scaled by q/16, as the driver works it out */
static int scaled(int q, int n)
{
    return (q >> 4) * n + (q & 15) * n / 16;
}

/* DIG-734: a block whose last macro block leaves the PPA's DMA short of its FIFO never finishes unless the
 * driver bypasses the macro-block order, which it does strictly below the FIFO's depth. As
 * ppa-alternative- judges it, it is needed below twice the depth: a block in between is not sent. */
static bool band_safe(int w, int h, int qx, int qy)
{
    const int fifo = 12 * 128, wdiv = 64;   /* dma2d_fifo_depth_bits; 16-bit pixels */
    int w_out = scaled(qx, w), w_left = w_out % wdiv ? w_out % wdiv : wdiv;
    for (int mb = 16; mb <= 32; mb += 16) {
        int hl = h % mb ? h % mb : mb;
        int left = w_left * scaled(qy, hl) * 16;
        if ((w_out > wdiv || h > mb) && left >= fifo && left < 2 * fifo) return false;
    }
    return true;
}

static bool band_setup(int w)
{
    if (s_band_broken) return false;
    if (s_band_rows && s_band_w == w) return true;
    band_free();
    if (!s_band_copied) s_band_copied = xSemaphoreCreateCounting(4, 0);
    if (!s_band_copied || !strip_client()) return false;
    for (int burst = 64; burst >= 16 && !s_copier; burst /= 2) {
        async_memcpy_config_t cfg = ASYNC_MEMCPY_DEFAULT_CONFIG();
        cfg.backlog = 2;
        cfg.dma_burst_size = burst;
        if (esp_async_memcpy_install_gdma_axi(&cfg, &s_copier) != ESP_OK) s_copier = NULL;
    }
    if (!s_copier) {
        ESP_LOGW(TAG, "bands: no AXI GDMA copier, plain copies");
        s_band_broken = true;               /* not asked again */
        return false;
    }
    size_t line = (size_t)w * 2;
    for (int rows = BAND_ROWS_MAX; rows >= BAND_ROWS_MIN; rows /= 2) {
        size_t bytes = line * rows;
        if (bytes % LX_CACHE_LINE || (bytes > BAND_BYTES_MAX && rows > BAND_ROWS_MIN)) continue;
        s_band[0] = heap_caps_aligned_alloc(LX_CACHE_LINE, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        s_band[1] = s_band[0] ? heap_caps_aligned_alloc(LX_CACHE_LINE, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) : NULL;
        if (s_band[1]) {
            s_band_bytes = bytes;
            s_band_rows = rows;
            s_band_w = w;
            ESP_LOGI(TAG, "bands: %dx%d rows through internal RAM (2 x %u KB), %u KB internal left", w, rows,
                     (unsigned)(bytes / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
            return true;
        }
        heap_caps_free(s_band[0]);
        s_band[0] = NULL;
    }
    ESP_LOGW(TAG, "bands: no room in internal RAM for %d-pixel rows, plain copies", w);
    return false;
}

/* whole: the plain copy of s's picture src. ESP_ERR_NOT_SUPPORTED when it wrote nothing; another error
 * after it may have written some, and the caller makes the plain copy over it. Called with s_lock. */
static esp_err_t scale_banded(lx_surface_t *s, const uint8_t *src, const ppa_srm_oper_config_t *whole)
{
    int qx = (int)(s->sx * PPA_SCALE_Q + 0.5f), qy = (int)(s->sy * PPA_SCALE_Q + 0.5f);
    ppa_srm_rotation_angle_t rot = whole->rotation_angle;
    /* a quarter turn: a band of rows lands as a band of columns */
    bool side = rot == PPA_SRM_ROTATION_ANGLE_90 || rot == PPA_SRM_ROTATION_ANGLE_270;
    bool back = rot == PPA_SRM_ROTATION_ANGLE_180 || rot == PPA_SRM_ROTATION_ANGLE_270;    /* the last band first */
    if (!esp_ptr_external_ram(src) ||
        ((uintptr_t)src % LX_CACHE_LINE) || !band_setup(s->w))
        return ESP_ERR_NOT_SUPPORTED;
    int n = s_band_rows, h = s->h, bands = h / n, full = bands * n;
    if (bands < 2 || !band_safe(s->w, n, qx, qy) || (full < h && !band_safe(s->w, h - full, qx, qy)))
        return ESP_ERR_NOT_SUPPORTED;
    int sh = scaled(qy, h), o = side ? whole->out.block_offset_x : whole->out.block_offset_y;
    size_t line = (size_t)s->w * 2;

    ppa_srm_oper_config_t op = *whole;
    op.mode = PPA_TRANS_MODE_NON_BLOCKING;
    xSemaphoreTake(s_strip_done, 0);        /* no stale give */
    while (xSemaphoreTake(s_band_copied, 0) == pdTRUE) {}
    if (esp_async_memcpy(s_copier, s_band[0], (void *)src, s_band_bytes, band_copied_cb, NULL) != ESP_OK)
        return ESP_ERR_NOT_SUPPORTED;
    esp_err_t err = ESP_OK;
    bool busy = false;
    for (int i = 0; i < bands; i++) {
        if (xSemaphoreTake(s_band_copied, pdMS_TO_TICKS(BAND_WAIT_MS)) != pdTRUE) {
            err = ESP_ERR_TIMEOUT;
            s_band_broken = true;
            break;
        }
        /* band i is in; the PPA is done with band i-1, the one band i+1 goes into */
        if (busy && xSemaphoreTake(s_strip_done, pdMS_TO_TICKS(BAND_WAIT_MS)) != pdTRUE) {
            err = ESP_ERR_TIMEOUT;
            s_band_broken = true;
            busy = false;
            break;
        }
        busy = false;
        int r0 = i * n, o0 = scaled(qy, r0), o1 = scaled(qy, r0 + n);
        op.in.buffer = s_band[i & 1];
        op.in.pic_h = op.in.block_h = n;
        op.in.block_offset_y = 0;
        int at = back ? o + sh - o1 : o + o0;
        if (side) op.out.block_offset_x = at;
        else op.out.block_offset_y = at;
        err = ppa_do_scale_rotate_mirror(s_srm_strip, &op);
        if (err != ESP_OK) break;
        busy = true;
        if (i + 1 < bands &&
            esp_async_memcpy(s_copier, s_band[(i + 1) & 1], (void *)(src + (size_t)(r0 + n) * line), s_band_bytes,
                             band_copied_cb, NULL) != ESP_OK) {
            err = ESP_FAIL;
            break;
        }
    }
    if (busy && xSemaphoreTake(s_strip_done, pdMS_TO_TICKS(BAND_WAIT_MS)) != pdTRUE) {
        err = ESP_ERR_TIMEOUT;
        s_band_broken = true;
    }
    if (err == ESP_OK && full < h) {        /* the rows short of a band: straight from PSRAM */
        op = *whole;
        op.in.block_offset_y = full;
        op.in.block_h = h - full;
        int at = back ? o : o + scaled(qy, full);
        if (side) op.out.block_offset_x = at;
        else op.out.block_offset_y = at;
        err = ppa_do_scale_rotate_mirror(s_srm, &op);
    }
    if (err != ESP_OK) ESP_LOGW(TAG, "bands: %s, plain copy%s", esp_err_to_name(err), s_band_broken ? "; bands off" : "");
    return err == ESP_OK ? ESP_OK : ESP_FAIL;
}

/* Bands or the plain copy on a panel turned by a quarter: the driver drops whole rows of the output from the
 * cache for every band, and there each band touches all of them, so which one is faster is not known. Both
 * copy TRIAL pictures in turn, then the faster one goes on for this picture size. */
#define TRIAL 40
static struct { const lx_surface_t *s; int n[2]; int64_t t[2]; bool done, bands; } s_trial;

static bool trial_bands(const lx_surface_t *s, uint32_t frame)
{
    int rot = bsp_info()->display_rot;
    if (rot != 90 && rot != 270) return true;
    if (s_trial.s != s || frame == 0) {
        memset(&s_trial, 0, sizeof(s_trial));
        s_trial.s = s;
    }
    return s_trial.done ? s_trial.bands : frame & 1;
}

static void trial_time(const lx_surface_t *s, bool banded, int64_t us)
{
    if (s_trial.s != s || s_trial.done) return;
    s_trial.t[banded] += us;
    s_trial.n[banded]++;
    if (s_trial.n[0] + s_trial.n[1] < 2 * TRIAL) return;
    s_trial.done = true;
    s_trial.bands = s_trial.n[1] && s_trial.t[1] / s_trial.n[1] < s_trial.t[0] / (s_trial.n[0] ? s_trial.n[0] : 1);
    ESP_LOGI(TAG, "copy trial: plain %.1f ms, bands of %d rows %.1f ms (%d pictures): %s",
             s_trial.n[0] ? s_trial.t[0] / 1000.0 / s_trial.n[0] : 0.0, s_band_rows,
             s_trial.n[1] ? s_trial.t[1] / 1000.0 / s_trial.n[1] : 0.0, s_trial.n[1],
             s_trial.bands ? "bands" : "plain");
}

static lx_surface_t *s_surface;           /* v1: one surface at a time */
static bool s_fb_clean[MAX_FBS];          /* fb holds only black outside the surface rect */
static int s_launcher_back = -1;          /* the buffer lx_comp_launcher_begin handed out */

/* Three framebuffers: the next picture is drawn into the one that is neither queued nor on the panel,
 * while the last one waits for its flip; a show waits for that flip first. So at most one picture is
 * queued and none is dropped, an app that presents faster than the panel is paced by it as with two
 * buffers, and the PPA works during the wait instead of after it. Because a show always comes after
 * the flip before it, the buffer on the panel until the next flip is known exactly: s_before. */
static int s_before = -1;                 /* on the panel while the last show waits for its flip */
/* A panel surface's framebuffer handed out by lock() and not yet presented: back_fb() never gives it
 * (the HOME menu over the app draws into another one), and present() hands it to the worker. */
static int s_panel_fb = -1;
static bool s_fb_yuv[MAX_FBS];            /* what each framebuffer holds: YUV 4:2:2 (U Y V Y), else RGB565 */
static bool s_scan_yuv, s_yuv_off;        /* how the panel reads them; YUV failed once: not again */

/* The framebuffer to draw the next picture into. Called with s_lock. */
static int back_fb(void)
{
    int n = bsp_display_fb_count(), cur = bsp_display_visible();
    if (n < 3) {
        bsp_display_wait_flip(FLIP_WAIT_MS);
        return cur ^ 1;
    }
    for (int tries = 0; tries < 3; tries++) {
        bool flipped = bsp_display_wait_flip(0);            /* the last show is on the panel */
        for (int i = 0; i < n; i++)
            if (i != cur && (flipped || i != s_before) && i != s_panel_fb) return i;
        bsp_display_wait_flip(FLIP_WAIT_MS);  /* a panel surface holds the third: wait for the flip */
    }
    for (int i = 0; i < n; i++)               /* the panel stopped flipping: anything but the one shown */
        if (i != cur && i != s_panel_fb) return i;
    return (cur + 1) % n;
}

/* Show fb index; with three buffers after the flip of the one before. Called with s_lock. */
static void show_fb(int index)
{
    if (s_fb_yuv[index] != s_scan_yuv) {        /* the panel follows the picture */
        esp_err_t err = bsp_display_yuv(s_fb_yuv[index], index);
        if (err == ESP_OK) {
            s_scan_yuv = s_fb_yuv[index];
            s_before = index;
        } else {
            ESP_LOGE(TAG, "switching the frame buffers' format: %s", esp_err_to_name(err));
            s_yuv_off = true;                   /* the codec goes on in RGB565 */
        }
        return;
    }
    if (bsp_display_fb_count() >= 3) {
        bsp_display_wait_flip(FLIP_WAIT_MS);
        s_before = bsp_display_visible();
    }
    bsp_display_show(index);
}
static int s_dw, s_dh;                    /* landscape display size */

/* Async present: the worker waits for the flip, scales with the PPA and flips while the app
 * goes on with its next frame. One frame in flight: s_idle is taken by the presenter when it
 * queues a job and given back by the worker when the job is done. The worker holds s_lock
 * while it works, so everything else that takes s_lock is ordered with it. */
static SemaphoreHandle_t s_go, s_idle;
static struct { lx_surface_t *s; const void *src; } s_job;
/* Panel surface timing (test build): where an app's present + lock time goes, every 2 s */
static struct { int64_t go, p_give, p_idle, p_lock, w_wake, w_lock, l_idle, l_lock, l_back, l_all; uint32_t np, nw, nl; } s_pt;

static void wait_idle(void)
{
    if (!s_idle) return;
    xSemaphoreTake(s_idle, portMAX_DELAY);
    xSemaphoreGive(s_idle);
}

/* Panel surfaces: three framebuffers (one on the panel, one waiting for its flip, one being drawn) and
 * the present worker. On a panel turned by a quarter the surface is upright: the panel's own w x h. */
bool lx_comp_panel_surfaces(void)
{
    return s_lock && s_idle && bsp_display_fb_count() == MAX_FBS;
}

static esp_err_t present_job(lx_surface_t *s, const void *src);

static void present_worker(void *arg)
{
    for (;;) {
        xSemaphoreTake(s_go, portMAX_DELAY);
        int64_t w0 = esp_timer_get_time();
        bool timed = s_pt.go != 0;
        /* the flip first, without s_lock: a vsync wait under it held the app's blit_yuv / blit / fill
         * (their CPU work included) for up to a frame. present_job waits again under the lock: at once,
         * unless another flip came in between */
        if (bsp_display_fb_count() < 3) bsp_display_wait_flip(FLIP_WAIT_MS);
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (timed) {
            int64_t w1 = esp_timer_get_time();
            s_pt.w_wake += w0 - s_pt.go;
            s_pt.w_lock += w1 - w0;
            s_pt.nw++;
            s_pt.go = 0;
        }
        if (s_job.s && s_job.s == s_surface) present_job(s_job.s, s_job.src);
        s_job.s = NULL;
        xSemaphoreGive(s_lock);
        xSemaphoreGive(s_idle);
    }
}

esp_err_t lx_comp_init(void)
{
    if (s_lock) return ESP_OK;
    if (bsp_display_fb_count() < 2 || bsp_display_fb_count() > MAX_FBS) return ESP_ERR_INVALID_STATE;
    const bsp_info_t *b = bsp_info();
    bool portrait = b->display_rot == 90 || b->display_rot == 270;
    s_dw = portrait ? b->display_h : b->display_w;
    s_dh = portrait ? b->display_w : b->display_h;

    ppa_client_config_t cfg = { .oper_type = PPA_OPERATION_SRM, .max_pending_trans_num = 1 };
    esp_err_t err = ppa_register_client(&cfg, &s_srm);
    if (err != ESP_OK) return err;
    s_lock = xSemaphoreCreateMutex();
    s_yuv_lock = xSemaphoreCreateMutex();
    s_room_lock = xSemaphoreCreateMutex();
    s_go = xSemaphoreCreateBinary();
    SemaphoreHandle_t idle = xSemaphoreCreateBinary();
    if (s_go && idle) {
        xSemaphoreGive(idle);
        /* internal stack: the PPA driver and the flip may touch flash-cache-sensitive code. Core 1: apps run
         * their main loop on core 0, and the worker's cache syncs hold interrupts off there (v1.x 7": 11 % of
         * core 0 in an emulator movie) */
        if (xTaskCreatePinnedToCore(present_worker, "lx_present", 8192, NULL, 15, NULL, 1) == pdPASS)
            s_idle = idle;
    }
    if (!s_idle) ESP_LOGW(TAG, "no present worker: presents are synchronous");
    ESP_LOGI(TAG, "display %dx%d (panel %ux%u, rot %u)", s_dw, s_dh, b->display_w, b->display_h, b->display_rot);
    return ESP_OK;
}

void lx_comp_display_size(int *w, int *h)
{
    *w = s_dw;
    *h = s_dh;
}

/* Landscape rect -> panel native rect, inverse of the mapping in bsp.h. */
static void to_panel(const lx_rect_t *r, int *px, int *py)
{
    switch (bsp_info()->display_rot) {
    case 270: *px = s_dh - r->y - r->h; *py = r->x; break;
    case 90:  *px = r->y;               *py = s_dw - r->x - r->w; break;
    case 180: *px = s_dw - r->x - r->w; *py = s_dh - r->y - r->h; break;
    default:  *px = r->x;               *py = r->y; break;
    }
}

static float quantise(float s)
{
    int q = (int)(s * PPA_SCALE_Q);
    if (q < 1) q = 1;
    return (float)q / PPA_SCALE_Q;
}

static void layout(lx_surface_t *s)
{
    float fx = (float)s_dw / s->w, fy = (float)s_dh / s->h;
    switch (s->scale) {
    case LX_SCALE_STRETCH:
        s->sx = quantise(fx);
        s->sy = quantise(fy);
        break;
    case LX_SCALE_INTEGER: {
        int k = (int)(fx < fy ? fx : fy);
        s->sx = s->sy = k < 1 ? quantise(fx < fy ? fx : fy) : k;
        break;
    }
    case LX_SCALE_NONE:
        s->sx = s->sy = 1.0f;
        if (s->w > s_dw || s->h > s_dh) s->sx = s->sy = quantise(fx < fy ? fx : fy);
        break;
    default:
        s->sx = s->sy = quantise(fx < fy ? fx : fy);
        break;
    }
    s->dst.w = (int)(s->sx * s->w);
    s->dst.h = (int)(s->sy * s->h);
    s->dst.x = (s_dw - s->dst.w) / 2;
    s->dst.y = (s_dh - s->dst.h) / 2;
}

lx_surface_t *lx_comp_surface_create(int w, int h, lx_scale_t scale, int buffers)
{
    return lx_comp_surface_create_ex(w, h, scale, buffers, 0);
}

lx_surface_t *lx_comp_surface_create_ex(int w, int h, lx_scale_t scale, int buffers, uint32_t flags)
{
    if (!s_lock || w <= 0 || h <= 0 || w > 2048 || h > 2048) return NULL;
    const bsp_info_t *bi = bsp_info();
    bool panel = (flags & LX_SURF_PANEL) && lx_comp_panel_surfaces() && w == bi->display_w && h == bi->display_h;
    if (buffers < 1) buffers = 1;
    if (buffers > MAX_BUFFERS) buffers = MAX_BUFFERS;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    lx_surface_t *s = NULL;
    if (s_surface) {
        ESP_LOGW(TAG, "only one surface supported for now");
        goto out;
    }
    s = heap_caps_calloc(1, sizeof(*s), MALLOC_CAP_INTERNAL);
    if (!s) goto out;
    s->w = w; s->h = h; s->scale = scale; s->nbuf = buffers;
    if (panel) {
        /* The framebuffers themselves: the JPEG engine decodes straight into the one lock() gives
         * (whole 8-row blocks: a 4:2:2 or 4:4:4 picture of 600 rows ends exactly at its end). */
        s->panel = true;
        s->nbuf = MAX_FBS;                /* lx_comp_panel_surfaces: exactly MAX_FBS framebuffers */
        for (int i = 0; i < s->nbuf; i++) s->buf[i] = bsp_display_fb(i);
        s->alloc = (size_t)w * h * 2;
        s->sx = s->sy = 1.0f;
        s->dst = (lx_rect_t){ 0, 0, s_dw, s_dh };
        s_panel_fb = -1;
        s->cur = back_fb();
        s_panel_fb = s->cur;
        s_fb_yuv[s->cur] = false;
        goto made;
    }
    /* Sixteen rows more than the picture, never shown: the JPEG engine writes whole 16-row blocks,
     * so a 1024x600 picture in 4:2:0 comes out 608 rows high. With the room there, the codec decodes
     * a whole picture straight into the app's buffer instead of into its own and copying it over,
     * which on a P4 was 40 ms of every 50. */
    size_t bytes = ((size_t)w * (((size_t)h + 15) & ~(size_t)15) * 2 + LX_CACHE_LINE - 1) & ~(size_t)(LX_CACHE_LINE - 1);
    s->alloc = bytes;
    for (int i = 0; i < buffers; i++) {
        s->buf[i] = heap_caps_aligned_calloc(LX_CACHE_LINE, 1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
        if (!s->buf[i]) {
            for (int j = 0; j < i; j++) heap_caps_free(s->buf[j]);
            heap_caps_free(s);
            s = NULL;
            goto out;
        }
    }
    layout(s);
made:
    memset(s_fb_clean, 0, sizeof(s_fb_clean));
    xSemaphoreTake(s_room_lock, portMAX_DELAY);
    s_surface = s;
    xSemaphoreGive(s_room_lock);
    ESP_LOGI(TAG, "surface %dx%d x%d -> %dx%d at %d,%d (scale %.4g x %.4g)%s", w, h, s->nbuf,
             s->dst.w, s->dst.h, s->dst.x, s->dst.y, s->sx, s->sy, s->panel ? ", panel: no copy" : "");
out:
    xSemaphoreGive(s_lock);
    return s;
}

static void destroy_locked(lx_surface_t *s)
{
    heap_caps_free(s_tmp);
    s_tmp = NULL;
    s_tmp_size = 0;
    heap_caps_free(s_yuv);
    s_yuv = NULL;
    s_yuv_size = 0;
    for (int i = 0; i < 2; i++) {
        heap_caps_free(s_strip[i]);
        s_strip[i] = NULL;
    }
    band_free();
    if (s->frames > 1) {
        int64_t dt = esp_timer_get_time() - s->t_first;
        ESP_LOGI(TAG, "surface %dx%d: %lu frames, %.1f fps, PPA %.2f + flip wait %.2f ms/frame", s->w, s->h,
                 (unsigned long)s->frames, (s->frames - 1) * 1e6 / (dt ? dt : 1),
                 s->t_ppa / 1000.0 / s->frames, s->t_wait / 1000.0 / s->frames);
    }
    xSemaphoreTake(s_room_lock, portMAX_DELAY);
    if (s == s_surface) s_surface = NULL;
    xSemaphoreGive(s_room_lock);
    if (s->panel) s_panel_fb = -1;            /* the framebuffers stay the display's */
    else for (int i = 0; i < s->nbuf; i++) heap_caps_free(s->buf[i]);
    heap_caps_free(s);
}

void lx_comp_surface_destroy(lx_surface_t *s)
{
    if (!s || !s_lock) return;
    wait_idle();                            /* a queued frame still uses the surface */
    xSemaphoreTake(s_yuv_lock, portMAX_DELAY);  /* s_yuv: before s_lock, as blit_yuv */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s == s_surface) destroy_locked(s);
    xSemaphoreGive(s_lock);
    xSemaphoreGive(s_yuv_lock);
}

void lx_comp_destroy_all(void)
{
    if (!s_lock) return;
    wait_idle();
    xSemaphoreTake(s_yuv_lock, portMAX_DELAY);  /* s_yuv: before s_lock, as blit_yuv */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_surface) destroy_locked(s_surface);
    xSemaphoreGive(s_lock);
    xSemaphoreGive(s_yuv_lock);
}

size_t lx_comp_buffer_room(const void *p, size_t *visible)
{
    size_t room = 0, seen = 0;
    if (visible) *visible = 0;
    if (!s_room_lock || !p) return 0;
    xSemaphoreTake(s_room_lock, portMAX_DELAY);
    lx_surface_t *s = s_surface;
    for (int i = 0; s && i < s->nbuf; i++) {
        uintptr_t b = (uintptr_t)s->buf[i], q = (uintptr_t)p, pic = (size_t)s->w * s->h * 2;
        if (q >= b && q < b + pic) {
            room = s->alloc - (q - b);
            seen = pic - (q - b);
            break;
        }
    }
    xSemaphoreGive(s_room_lock);
    if (visible) *visible = seen;
    return room;
}

/* Which framebuffer of the panel surface starts at p; -1: none */
static int panel_index(const void *p)
{
    int idx = -1;
    xSemaphoreTake(s_room_lock, portMAX_DELAY);
    lx_surface_t *s = s_surface;
    for (int i = 0; s && s->panel && i < s->nbuf; i++)
        if (s->buf[i] == p) idx = i;
    xSemaphoreGive(s_room_lock);
    return idx;
}

bool lx_comp_yuv_target(const void *p, size_t bytes)
{
    const bsp_info_t *b = bsp_info();
    return s_room_lock && p && !s_yuv_off && bytes == (size_t)b->display_w * b->display_h * 2 &&
           bsp_display_yuv_ok() && panel_index(p) >= 0;
}

void lx_comp_set_yuv(const void *p, bool yuv)
{
    int i = s_room_lock && p ? panel_index(p) : -1;
    if (i >= 0) s_fb_yuv[i] = yuv;
}

uint16_t *lx_comp_lock(lx_surface_t *s, int *stride_px)
{
    if (!s || s != s_surface) return NULL;
    if (stride_px) *stride_px = s->w;
    if (s->panel) {
        int64_t l0 = esp_timer_get_time();
        wait_idle();                          /* the last present is shown or waiting for its flip */
        int64_t l1 = esp_timer_get_time();
        xSemaphoreTake(s_lock, portMAX_DELAY);
        int64_t l2 = esp_timer_get_time();
        if (s != s_surface) {
            xSemaphoreGive(s_lock);
            return NULL;
        }
        if (s_panel_fb < 0) {                 /* not handed out since the last present */
            s->cur = back_fb();
            s_panel_fb = s->cur;
            s_fb_yuv[s->cur] = false;
        }
        xSemaphoreGive(s_lock);
        int64_t l3 = esp_timer_get_time();
        s_pt.l_idle += l1 - l0;
        s_pt.l_lock += l2 - l1;
        s_pt.l_back += l3 - l2;
        s_pt.l_all += l3 - l0;
        s_pt.nl++;
    }
    return s->buf[s->cur];
}

static int blit_bpp(lx_blit_format_t f) { return f == LX_BLIT_ARGB8888 ? 4 : f == LX_BLIT_A8 ? 1 : 2; }

static color_pixel_rgb888_data_t rgb888(uint16_t c)
{
    return (color_pixel_rgb888_data_t){ .r = (uint8_t)((c >> 11) << 3), .g = (uint8_t)(((c >> 5) & 63) << 2),
                                        .b = (uint8_t)((c & 31) << 3) };
}

/* Scale / turn / mirror b's picture with the PPA's SRM engine into s_tmp; *out gets s_tmp as a
 * picture of the same format. The SRM only invalidates its output (no write-back), so it never
 * writes into the app's buffer directly: the blend below mixes s_tmp in. Called with s_lock. */
static esp_err_t transform(const lx_blit_t *b, int stride, lx_blit_t *out)
{
    int qx = b->scale_x16 < 1 ? 1 : b->scale_x16 > 255 ? 255 : b->scale_x16;
    int qy = b->scale_y16 < 1 ? 1 : b->scale_y16 > 255 ? 255 : b->scale_y16;
    int sw = (qx >> 4) * b->w + (qx & 15) * b->w / 16;      /* as the driver works it out */
    int sh = (qy >> 4) * b->h + (qy & 15) * b->h / 16;
    bool turned = b->rotate & 1;
    int tw = turned ? sh : sw, th = turned ? sw : sh;
    if (tw <= 0 || th <= 0) return ESP_ERR_INVALID_ARG;
    int bpp = blit_bpp(b->format);
    size_t need = ((size_t)tw * th * bpp + LX_CACHE_LINE - 1) & ~(size_t)(LX_CACHE_LINE - 1);
    if (need > s_tmp_size) {
        heap_caps_free(s_tmp);
        s_tmp = heap_caps_aligned_alloc(LX_CACHE_LINE, need, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
        s_tmp_size = s_tmp ? need : 0;
        if (!s_tmp) return ESP_ERR_NO_MEM;
    }
    /* the SRM may round the last line or column away: start from "nothing there" */
    if (b->format == LX_BLIT_RGB565 && b->colorkey) {
        uint16_t *p = s_tmp;
        for (int i = 0; i < tw * th; i++) p[i] = b->key;
    } else {
        memset(s_tmp, 0, (size_t)tw * th * bpp);
    }
    esp_cache_msync(s_tmp, need, ESP_CACHE_MSYNC_FLAG_DIR_C2M);

    ppa_srm_color_mode_t cm = b->format == LX_BLIT_ARGB8888 ? PPA_SRM_COLOR_MODE_ARGB8888 : PPA_SRM_COLOR_MODE_RGB565;
    ppa_srm_oper_config_t op = {
        .in = { .buffer = b->pixels, .pic_w = stride, .pic_h = b->h, .block_w = b->w, .block_h = b->h, .srm_cm = cm },
        .out = { .buffer = s_tmp, .buffer_size = need, .pic_w = tw, .pic_h = th, .srm_cm = cm },
        .rotation_angle = b->rotate == 1 ? PPA_SRM_ROTATION_ANGLE_90 : b->rotate == 2 ? PPA_SRM_ROTATION_ANGLE_180 :
                          b->rotate == 3 ? PPA_SRM_ROTATION_ANGLE_270 : PPA_SRM_ROTATION_ANGLE_0,
        .scale_x = qx / 16.0f,
        .scale_y = qy / 16.0f,
        .mirror_x = b->mirror_x,
        .mirror_y = b->mirror_y,
        .alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    esp_err_t err = ppa_do_scale_rotate_mirror(s_srm, &op);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "blit: PPA SRM failed: %s", esp_err_to_name(err));
        return err;
    }
    *out = *b;
    out->pixels = s_tmp;
    out->w = tw;
    out->h = th;
    return ESP_OK;
}

/* The PPA blend engine draws a picture into the surface's current buffer, in place (the buffer
 * is both its background and its output; the driver writes back and invalidates the rows). */
esp_err_t lx_comp_blit(lx_surface_t *s, const lx_blit_t *b)
{
    if (!s || !s_lock || !b || !b->pixels || b->w <= 0 || b->h <= 0 || (unsigned)b->format > LX_BLIT_A8)
        return ESP_ERR_INVALID_ARG;
    int stride = b->stride ? b->stride : b->w;
    if (stride < b->w) return ESP_ERR_INVALID_ARG;
    bool moved = b->rotate || b->scale_x16 != 16 || b->scale_y16 != 16 || b->mirror_x || b->mirror_y;
    if (moved && b->format == LX_BLIT_A8) return ESP_ERR_INVALID_ARG;   /* the SRM has no A8 */
    if (b->alpha == 0) return ESP_OK;                                  /* invisible */

    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (s != s_surface) goto out;
    if (!s_blend) {
        ppa_client_config_t cfg = { .oper_type = PPA_OPERATION_BLEND, .max_pending_trans_num = 1 };
        err = ppa_register_client(&cfg, &s_blend);
        if (err != ESP_OK) goto out;
    }
    lx_blit_t t;
    if (moved) {
        err = transform(b, stride, &t);
        if (err != ESP_OK) goto out;
        b = &t;
        stride = t.w;
    }
    /* clip to the surface */
    int sx = 0, sy = 0, dx = b->x, dy = b->y, w = b->w, h = b->h;
    if (dx < 0) { sx = -dx; w += dx; dx = 0; }
    if (dy < 0) { sy = -dy; h += dy; dy = 0; }
    if (dx + w > s->w) w = s->w - dx;
    if (dy + h > s->h) h = s->h - dy;
    err = ESP_OK;
    if (w <= 0 || h <= 0) goto out;                     /* all outside */

    uint16_t *buf = s->buf[s->cur];
    size_t bytes = ((size_t)s->w * s->h * 2 + LX_CACHE_LINE - 1) & ~(size_t)(LX_CACHE_LINE - 1);
    /* key range in RGB888: the 565 value with the low bits anything (covers either expansion) */
    color_pixel_rgb888_data_t lo = rgb888(b->key);
    color_pixel_rgb888_data_t hi = { .r = (uint8_t)(lo.r | 7), .g = (uint8_t)(lo.g | 3), .b = (uint8_t)(lo.b | 7) };
    ppa_blend_color_mode_t fcm = b->format == LX_BLIT_ARGB8888 ? PPA_BLEND_COLOR_MODE_ARGB8888 :
                                 b->format == LX_BLIT_A8 ? PPA_BLEND_COLOR_MODE_A8 : PPA_BLEND_COLOR_MODE_RGB565;
    ppa_blend_oper_config_t op = {
        .in_bg = { .buffer = buf, .pic_w = s->w, .pic_h = s->h, .block_w = w, .block_h = h,
                   .block_offset_x = dx, .block_offset_y = dy, .blend_cm = PPA_BLEND_COLOR_MODE_RGB565 },
        .in_fg = { .buffer = b->pixels, .pic_w = stride, .pic_h = b->h, .block_w = w, .block_h = h,
                   .block_offset_x = sx, .block_offset_y = sy, .blend_cm = fcm },
        .out = { .buffer = buf, .buffer_size = bytes, .pic_w = s->w, .pic_h = s->h,
                 .block_offset_x = dx, .block_offset_y = dy, .blend_cm = PPA_BLEND_COLOR_MODE_RGB565 },
        .bg_alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .fg_alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .fg_fix_rgb_val = rgb888(b->color),
        .fg_ck_en = b->colorkey && b->format != LX_BLIT_A8,
        .fg_ck_rgb_low_thres = lo,
        .fg_ck_rgb_high_thres = hi,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    if (b->alpha > 0 && b->alpha < 255) {
        if (b->format == LX_BLIT_RGB565) {              /* no alpha of its own: set it */
            op.fg_alpha_update_mode = PPA_ALPHA_FIX_VALUE;
            op.fg_alpha_fix_val = (uint32_t)b->alpha;
        } else {                                        /* scale the picture's own alpha */
            op.fg_alpha_update_mode = PPA_ALPHA_SCALE;
            op.fg_alpha_scale_ratio = b->alpha / 256.0f;
        }
    }
    err = ppa_do_blend(s_blend, &op);
    if (err != ESP_OK) ESP_LOGE(TAG, "PPA blend failed: %s", esp_err_to_name(err));
out:
    xSemaphoreGive(s_lock);
    return err;
}

/* The P4's YUV420 (the PPA's, the JPEG engine's and the camera's) is packed, 12 bits a pixel: every line holds
 * its Y samples in pairs, each pair after one chroma sample of those two columns: U on even lines, V on odd ones
 * ("O_UYY_E_VYY"): line 2k = U Y Y U Y Y ..., line 2k+1 = V Y Y V Y Y ... */
/* Bound by PSRAM's speed (it reads and writes about 1.5 bytes a pixel each): 640x360 ~9 ms, 1280x720 ~38 ms */
static __attribute__((optimize("O2"))) void pack_rows(const lx_yuv_t *f, uint8_t *out, int r0, int nrows)
{
    int sy = f->stride_y ? f->stride_y : f->w, suv = f->stride_uv ? f->stride_uv : f->w / 2;
    int line = f->w * 3 / 2;
    for (int r = r0; r < r0 + nrows; r++) {
        const uint8_t *y = f->y + (size_t)r * sy;
        const uint8_t *c = ((r & 1) ? f->v : f->u) + (size_t)(r >> 1) * suv;
        uint8_t *o = out + (size_t)(r - r0) * line;
        int i = 0, n = f->w / 2;            /* pixel pairs */
        if (!(((uintptr_t)y | (uintptr_t)c | (uintptr_t)o) & 3)) {
            /* eight pixels a step, in words: in Y Y Y Y, Y Y Y Y and C C C C; out C Y Y C, Y Y C Y, Y C Y Y */
            const uint32_t *y32 = (const uint32_t *)y, *c32 = (const uint32_t *)c;
            uint32_t *o32 = (uint32_t *)o;
            for (; i + 4 <= n; i += 4) {
                uint32_t ya = *y32++, yb = *y32++, cc = *c32++;
                o32[0] = (cc & 0xFF) | (ya & 0xFFFF) << 8 | (cc & 0xFF00) << 16;
                o32[1] = ya >> 16 | (cc & 0xFF0000) | (yb & 0xFF) << 24;
                o32[2] = (yb >> 8 & 0xFF) | (cc >> 24) << 8 | (yb >> 16) << 16;
                o32 += 3;
            }
            y = (const uint8_t *)y32;
            c = (const uint8_t *)c32;
            o = (uint8_t *)o32;
        }
        for (; i < n; i++) {
            o[0] = *c++; o[1] = y[0]; o[2] = y[1];
            o += 3; y += 2;
        }
    }
}

esp_err_t lx_comp_blit_yuv(lx_surface_t *s, const lx_yuv_t *f)
{
    if (!s || !s_lock || !s_yuv_lock || !f || !f->y || !f->u || !f->v || f->w < 2 || f->h < 2 || (f->w & 1) || (f->h & 1) ||
        (f->stride_y && f->stride_y < f->w) || (f->stride_uv && f->stride_uv < f->w / 2) ||
        f->x < 0 || f->y0 < 0 || (f->x & 1) || (f->y0 & 1))
        return ESP_ERR_INVALID_ARG;
    int qx = f->scale_x16 < 1 ? 16 : f->scale_x16 > 255 ? 255 : f->scale_x16;
    int qy = f->scale_y16 < 1 ? 16 : f->scale_y16 > 255 ? 255 : f->scale_y16;
    int ow = (qx >> 4) * f->w + (qx & 15) * f->w / 16;      /* as the driver works it out */
    int oh = (qy >> 4) * f->h + (qy & 15) * f->h / 16;

    if (ow < 1 || oh < 1) return ESP_ERR_INVALID_ARG;
    ppa_srm_oper_config_t op = {
        .in = { .pic_w = f->w, .block_w = f->w, .srm_cm = PPA_SRM_COLOR_MODE_YUV420,
                .yuv_range = f->full_range ? PPA_COLOR_RANGE_FULL : PPA_COLOR_RANGE_LIMIT,
                .yuv_std = f->bt709 ? PPA_COLOR_CONV_STD_RGB_YUV_BT709 : PPA_COLOR_CONV_STD_RGB_YUV_BT601 },
        .out = { .block_offset_x = f->x, .srm_cm = PPA_SRM_COLOR_MODE_RGB565 },
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_0,
        .scale_x = qx / 16.0f,
        .scale_y = qy / 16.0f,
        .alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    int line = f->w * 3 / 2;
    esp_err_t err;
    xSemaphoreTake(s_yuv_lock, portMAX_DELAY);

    /* At scale 1: in strips of rows through two small buffers in internal RAM. The repack reads the planes
     * from PSRAM but writes to SRAM (no PSRAM write-allocate traffic, no msync of a whole frame), and the
     * SRM converts one strip while the CPU packs the next. */
    int rows = (STRIP_BYTES / line) & ~1;
    if (qx == 16 && qy == 16 && rows >= 2 && strip_init()) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        err = ESP_ERR_INVALID_ARG;
        if (s == s_surface && f->x + ow <= s->w && f->y0 + oh <= s->h) {
            /* the SRM invalidates its output when done: the CPU's drawing in the surface goes out first */
            uint16_t *buf = s->buf[s->cur];
            size_t bytes = ((size_t)s->w * s->h * 2 + LX_CACHE_LINE - 1) & ~(size_t)(LX_CACHE_LINE - 1);
            esp_cache_msync(buf, bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
            op.out.buffer = buf;
            op.out.buffer_size = bytes;
            op.out.pic_w = s->w;
            op.out.pic_h = s->h;
            op.mode = PPA_TRANS_MODE_NON_BLOCKING;
            xSemaphoreTake(s_strip_done, 0);        /* no stale give */
            bool busy = false;
            err = ESP_OK;
            for (int r = 0, k = 0; r < f->h; r += rows, k ^= 1) {
                int n = f->h - r < rows ? f->h - r : rows;
                pack_rows(f, s_strip[k], r, n);      /* the other buffer may still be in the SRM */
                esp_cache_msync(s_strip[k], ((size_t)n * line + LX_CACHE_LINE - 1) & ~(size_t)(LX_CACHE_LINE - 1),
                                ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
                if (busy && xSemaphoreTake(s_strip_done, pdMS_TO_TICKS(200)) != pdTRUE) { err = ESP_ERR_TIMEOUT; busy = false; break; }
                op.in.buffer = s_strip[k];
                op.in.pic_h = op.in.block_h = n;
                op.out.block_offset_y = f->y0 + r;
                err = ppa_do_scale_rotate_mirror(s_srm_strip, &op);
                busy = err == ESP_OK;
                if (err != ESP_OK) break;
            }
            if (busy && xSemaphoreTake(s_strip_done, pdMS_TO_TICKS(200)) != pdTRUE) err = ESP_ERR_TIMEOUT;
            if (err != ESP_OK) ESP_LOGE(TAG, "blit_yuv: PPA SRM failed: %s", esp_err_to_name(err));
        }
        xSemaphoreGive(s_lock);
        xSemaphoreGive(s_yuv_lock);
        return err;
    }

    /* Scaled: the whole frame repacked into PSRAM, one SRM (strips would show seams when scaling). The repack
     * runs under s_yuv_lock only: the presenter's scaling of the previous frame (s_lock) goes on meanwhile. */
    size_t need = ((size_t)f->w * f->h * 3 / 2 + LX_CACHE_LINE - 1) & ~(size_t)(LX_CACHE_LINE - 1);
    if (need > s_yuv_size) {
        heap_caps_free(s_yuv);
        s_yuv = heap_caps_aligned_alloc(LX_CACHE_LINE, need, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
        s_yuv_size = s_yuv ? need : 0;
        if (!s_yuv) {
            xSemaphoreGive(s_yuv_lock);
            return ESP_ERR_NO_MEM;
        }
    }
    pack_rows(f, s_yuv, 0, f->h);
    esp_cache_msync(s_yuv, need, ESP_CACHE_MSYNC_FLAG_DIR_C2M);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    err = ESP_ERR_INVALID_ARG;
    if (s != s_surface || f->x + ow > s->w || f->y0 + oh > s->h) goto out;
    uint16_t *buf = s->buf[s->cur];
    size_t bytes = ((size_t)s->w * s->h * 2 + LX_CACHE_LINE - 1) & ~(size_t)(LX_CACHE_LINE - 1);
    esp_cache_msync(buf, bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    op.in.buffer = s_yuv;
    op.in.pic_h = op.in.block_h = f->h;
    op.out.buffer = buf;
    op.out.buffer_size = bytes;
    op.out.pic_w = s->w;
    op.out.pic_h = s->h;
    op.out.block_offset_y = f->y0;
    err = ppa_do_scale_rotate_mirror(s_srm, &op);
    if (err != ESP_OK) ESP_LOGE(TAG, "blit_yuv: PPA SRM failed: %s", esp_err_to_name(err));
out:
    xSemaphoreGive(s_lock);
    xSemaphoreGive(s_yuv_lock);
    return err;
}

esp_err_t lx_comp_frame_rgb565(const void *frame, int fw, int fh, bool rgb565, int bx, int by, int bw, int bh,
                               uint16_t *out, size_t out_size)
{
    if (!s_lock || !frame || !out || bw < 2 || bh < 2 || bx < 0 || by < 0 || bx + bw > fw || by + bh > fh ||
        out_size < (size_t)bw * bh * 2)
        return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    ppa_srm_oper_config_t op = {
        .in = { .buffer = frame, .pic_w = fw, .pic_h = fh, .block_w = bw, .block_h = bh,
                .block_offset_x = bx & ~1, .block_offset_y = by & ~1,
                .srm_cm = rgb565 ? PPA_SRM_COLOR_MODE_RGB565 : PPA_SRM_COLOR_MODE_YUV420,
                .yuv_range = PPA_COLOR_RANGE_FULL, .yuv_std = PPA_COLOR_CONV_STD_RGB_YUV_BT601 },
        .out = { .buffer = out, .buffer_size = out_size, .pic_w = bw, .pic_h = bh,
                 .srm_cm = PPA_SRM_COLOR_MODE_RGB565 },
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_0,
        .scale_x = 1.0f,
        .scale_y = 1.0f,
        .alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    esp_err_t err = ppa_do_scale_rotate_mirror(s_srm, &op);
    if (err != ESP_OK) ESP_LOGE(TAG, "frame_rgb565: PPA SRM failed: %s", esp_err_to_name(err));
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t lx_comp_frame_scale_yuv(const void *frame, int fw, int fh, void *out, int w, int h, size_t out_size)
{
    if (!s_lock || !frame || !out || (w & 1) || (h & 1) || w < 16 || h < 16 || w > fw || h > fh ||
        out_size < (size_t)w * h * 3 / 2)
        return ESP_ERR_INVALID_ARG;
    int q = 8;                                  /* the smallest even q / 16 that covers w x h */
    while (q < 16 && (fw * q / 16 < w || fh * q / 16 < h)) q += 2;
    if (fw * q / 16 < w || fh * q / 16 < h) return ESP_ERR_INVALID_ARG;   /* would need more than 2x down */
    int bw = (w * 16 / q) & ~1, bh = (h * 16 / q) & ~1;   /* the source block: the frame cropped to w x h */
    if (bw > fw) bw = fw & ~1;
    if (bh > fh) bh = fh & ~1;
    int ox = ((fw - bw) / 2) & ~1, oy = ((fh - bh) / 2) & ~1;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    ppa_srm_oper_config_t op = {
        .in = { .buffer = frame, .pic_w = fw, .pic_h = fh, .block_w = bw, .block_h = bh,
                .block_offset_x = ox, .block_offset_y = oy, .srm_cm = PPA_SRM_COLOR_MODE_YUV420,
                .yuv_range = PPA_COLOR_RANGE_FULL, .yuv_std = PPA_COLOR_CONV_STD_RGB_YUV_BT601 },
        .out = { .buffer = out, .buffer_size = out_size, .pic_w = w, .pic_h = h,
                 .srm_cm = PPA_SRM_COLOR_MODE_YUV420,
                 .yuv_range = PPA_COLOR_RANGE_FULL, .yuv_std = PPA_COLOR_CONV_STD_RGB_YUV_BT601 },
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_0,
        .scale_x = q / 16.0f,
        .scale_y = q / 16.0f,
        .alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    esp_err_t err = ppa_do_scale_rotate_mirror(s_srm, &op);
    if (err != ESP_OK) ESP_LOGE(TAG, "frame_scale_yuv: PPA SRM failed: %s", esp_err_to_name(err));
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t lx_comp_blit_frame(lx_surface_t *s, const void *frame, int fw, int fh, bool rgb565,
                             int x, int y, int w, int h, bool fill, bool mirror)
{
    if (!s || !s_lock || !frame || fw < 16 || fh < 16 || w < 2 || h < 2 || x < 0 || y < 0) return ESP_ERR_INVALID_ARG;
    /* The SRM scales in sixteenths: q / 16. Fit: the largest q at which the frame is no bigger than the box
     * on one side, with what sticks out on the other cropped (under 1/16 of the frame); fill: the smallest q
     * that covers the box, cropped to it. */
    int qw = (16 * w + fw / 2) / fw, qh = (16 * h + fh / 2) / fh;
    int q = fill ? (qw > qh ? qw : qh) : (qw < qh ? qw : qh);
    if (fill) {
        while (fw * q / 16 < w || fh * q / 16 < h) q++;
    }
    if (q < 1) q = 1;
    if (q > 255) q = 255;
    int bw = fw, bh = fh;                       /* the source block: the frame, cropped to the box */
    if (bw * q / 16 > w) bw = w * 16 / q;
    if (bh * q / 16 > h) bh = h * 16 / q;
    bw &= ~1;
    bh &= ~1;
    int ox = ((fw - bw) / 2) & ~1, oy = ((fh - bh) / 2) & ~1;
    int ow = bw * q / 16, oh = bh * q / 16;
    int dx = (x + (w - ow) / 2) & ~1, dy = (y + (h - oh) / 2) & ~1;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (s != s_surface || ow < 1 || oh < 1 || dx + ow > s->w || dy + oh > s->h) goto out;
    uint16_t *buf = s->buf[s->cur];
    size_t bytes = ((size_t)s->w * s->h * 2 + LX_CACHE_LINE - 1) & ~(size_t)(LX_CACHE_LINE - 1);
    esp_cache_msync(buf, bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);   /* as blit_yuv: keep the CPU's drawing */
    ppa_srm_oper_config_t op = {
        .in = { .buffer = frame, .pic_w = fw, .pic_h = fh, .block_w = bw, .block_h = bh,
                .block_offset_x = ox, .block_offset_y = oy,
                .srm_cm = rgb565 ? PPA_SRM_COLOR_MODE_RGB565 : PPA_SRM_COLOR_MODE_YUV420,
                .yuv_range = PPA_COLOR_RANGE_FULL, .yuv_std = PPA_COLOR_CONV_STD_RGB_YUV_BT601 },
        .out = { .buffer = buf, .buffer_size = bytes, .pic_w = s->w, .pic_h = s->h,
                 .block_offset_x = dx, .block_offset_y = dy, .srm_cm = PPA_SRM_COLOR_MODE_RGB565 },
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_0,
        .scale_x = q / 16.0f,
        .scale_y = q / 16.0f,
        .mirror_x = mirror,
        .alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    err = ppa_do_scale_rotate_mirror(s_srm, &op);
    if (err != ESP_OK) ESP_LOGE(TAG, "blit_frame: PPA SRM failed: %s", esp_err_to_name(err));
out:
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t lx_comp_fill(lx_surface_t *s, int x, int y, int w, int h, uint16_t color)
{
    if (!s || !s_lock) return ESP_ERR_INVALID_ARG;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (s != s_surface) goto out;
    if (x + w > s->w) w = s->w - x;
    if (y + h > s->h) h = s->h - y;
    err = ESP_OK;
    if (w <= 0 || h <= 0) goto out;
    if (!s_fill) {
        ppa_client_config_t cfg = { .oper_type = PPA_OPERATION_FILL, .max_pending_trans_num = 1 };
        err = ppa_register_client(&cfg, &s_fill);
        if (err != ESP_OK) goto out;
    }
    color_pixel_rgb888_data_t c = rgb888(color);
    ppa_fill_oper_config_t op = {
        .out = { .buffer = s->buf[s->cur], .buffer_size = ((size_t)s->w * s->h * 2 + LX_CACHE_LINE - 1) & ~(size_t)(LX_CACHE_LINE - 1),
                 .pic_w = s->w, .pic_h = s->h, .block_offset_x = x, .block_offset_y = y,
                 .fill_cm = PPA_FILL_COLOR_MODE_RGB565 },
        .fill_block_w = w,
        .fill_block_h = h,
        .fill_argb_color = { .a = 255, .r = c.r, .g = c.g, .b = c.b },
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    err = ppa_do_fill(s_fill, &op);         /* the driver writes back and invalidates the rows */
    if (err != ESP_OK) ESP_LOGE(TAG, "PPA fill failed: %s", esp_err_to_name(err));
out:
    xSemaphoreGive(s_lock);
    return err;
}

lx_rect_t lx_comp_surface_rect(const lx_surface_t *s)
{
    return s->dst;
}

/* ── Frame rate counter (HOME menu "Show FPS"): drawn into the panel framebuffer after the PPA,
 * top left of the screen, so the app's pixels are never copied or touched. Costs nothing when off. */
static volatile bool s_fps_on;
static int64_t s_fps_t0;
static uint32_t s_fps_n;
static int s_fps_val = -1;

void lx_comp_set_fps(bool on)
{
    if (s_fps_on && !on) memset(s_fb_clean, 0, sizeof(s_fb_clean));   /* the box may be in the black border */
    s_fps_on = on;
    s_fps_t0 = 0;
    s_fps_val = -1;
}

bool lx_comp_fps(void) { return s_fps_on; }

#define CACHE_ALIGN LX_CACHE_LINE

/* yuv: grey only, a pixel there is its luma above a neutral U or V */
static void fps_draw(uint16_t *fb, int64_t now, bool yuv)
{
    const bsp_info_t *b = bsp_info();
    if (!s_fps_t0) { s_fps_t0 = now; s_fps_n = 0; }
    s_fps_n++;
    if (now - s_fps_t0 >= 1000000) {
        s_fps_val = (int)(((int64_t)s_fps_n * 1000000 + (now - s_fps_t0) / 2) / (now - s_fps_t0));
        s_fps_t0 = now;
        s_fps_n = 0;
    }
    char txt[16];
    if (s_fps_val < 0) snprintf(txt, sizeof(txt), "-- fps");
    else snprintf(txt, sizeof(txt), "%d fps", s_fps_val);
    int scale = s_dw >= 1000 ? 2 : 1;
    lx_rect_t r = { 4, 4, lx_text_width("000 fps", scale) + 8 * scale, 16 * scale + 4 * scale };
    int px, py;
    to_panel(&r, &px, &py);
    int rows = b->display_rot == 90 || b->display_rot == 270 ? r.w : r.h;
    /* The rows the box is in: dropped from the cache first (the PPA wrote them behind its back,
     * and nothing of the CPU's is pending there), written back after */
    uintptr_t a0 = (uintptr_t)(fb + (size_t)py * b->display_w) & ~(uintptr_t)(CACHE_ALIGN - 1);
    uintptr_t a1 = ((uintptr_t)(fb + (size_t)(py + rows) * b->display_w) + CACHE_ALIGN - 1) &
                   ~(uintptr_t)(CACHE_ALIGN - 1);
    uintptr_t end = (uintptr_t)(fb + (size_t)b->display_w * b->display_h);
    if (a0 < (uintptr_t)fb || a1 > end) return;
    esp_cache_msync((void *)a0, a1 - a0, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
    lx_canvas_t c;
    lx_canvas_init(&c, fb, b->display_w, b->display_h, b->display_rot);
    lx_fill(&c, r.x, r.y, r.w, r.h, yuv ? 0x0080 : 0);
    lx_text(&c, r.x + 4 * scale, r.y + 2 * scale, txt, yuv ? 0xFF80 : LX_RGB(0x40, 0xFF, 0x40), scale);
    esp_cache_msync((void *)a0, a1 - a0, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
}

static void app_stats(lx_surface_t *s, int64_t t1);

/* A panel surface: src is one of the framebuffers, drawn by the app. Show it; nothing to copy. */
static esp_err_t present_panel(lx_surface_t *s, const void *src)
{
    int idx = -1;
    for (int i = 0; i < s->nbuf; i++)
        if (s->buf[i] == src) idx = i;
    if (idx < 0) return ESP_ERR_INVALID_ARG;
    int64_t t1 = esp_timer_get_time();
    if (s_fps_on) fps_draw(s->buf[idx], t1, s_fb_yuv[idx]);
    show_fb(idx);                            /* waits for the flip of the one before */
    s->t_wait += esp_timer_get_time() - t1;
    if (s->frames++ == 0) s->t_first = t1;
    app_stats(s, t1);
    return ESP_OK;
}

/* Wait for the flip, scale src onto the back framebuffer, flip. Called with s_lock. */
static esp_err_t present_job(lx_surface_t *s, const void *src)
{
    if (s->panel) return present_panel(s, src);
    const bsp_info_t *b = bsp_info();
    int64_t t_w = esp_timer_get_time();
    int back = back_fb();                       /* two buffers: at once when the worker waited already */
    s->t_wait += esp_timer_get_time() - t_w;
    uint16_t *fb = bsp_display_fb(back);
    size_t fb_bytes = (size_t)b->display_w * b->display_h * 2;
    if (!s_fb_clean[back]) {
        memset(fb, 0, fb_bytes);
        esp_cache_msync(fb, fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
        s_fb_clean[back] = true;
    }

    int px, py;
    to_panel(&s->dst, &px, &py);
    ppa_srm_rotation_angle_t angle = b->display_rot == 90  ? PPA_SRM_ROTATION_ANGLE_90 :
                                     b->display_rot == 180 ? PPA_SRM_ROTATION_ANGLE_180 :
                                     b->display_rot == 270 ? PPA_SRM_ROTATION_ANGLE_270 :
                                                             PPA_SRM_ROTATION_ANGLE_0;
    ppa_srm_oper_config_t op = {
        .in = {
            .buffer = src,
            .pic_w = s->w, .pic_h = s->h,
            .block_w = s->w, .block_h = s->h,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB565,
        },
        .out = {
            .buffer = fb,
            .buffer_size = fb_bytes,
            .pic_w = b->display_w, .pic_h = b->display_h,
            .block_offset_x = px, .block_offset_y = py,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB565,
        },
        .rotation_angle = angle,
        .scale_x = s->sx,
        .scale_y = s->sy,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    int64_t t0 = esp_timer_get_time();
    esp_err_t err = trial_bands(s, s->frames) ? scale_banded(s, src, &op) : ESP_ERR_NOT_SUPPORTED;
    bool banded = err == ESP_OK;
    if (banded) s_banded++;
    else {
        err = ppa_do_scale_rotate_mirror(s_srm, &op);
        s_plain++;
    }
    int64_t t1 = esp_timer_get_time();
    if (err == ESP_OK) {
        trial_time(s, banded, t1 - t0);
        s_fb_yuv[back] = false;
        if (s_fps_on) fps_draw(fb, t1, false);
        int64_t t_s = esp_timer_get_time();
        show_fb(back);                       /* three buffers: waits for the flip before */
        s->t_wait += esp_timer_get_time() - t_s;
        if (s->frames++ == 0) s->t_first = t1;
        s->t_ppa += t1 - t0;
        app_stats(s, t1);
    } else {
        ESP_LOGE(TAG, "PPA SRM failed: %s", esp_err_to_name(err));
    }
    return err;
}

/* every 2 s while an app runs: its pictures a second and where a picture's time goes */
static void app_stats(lx_surface_t *s, int64_t t1)
{
    static int64_t since, ppa0, wait0;
    static uint32_t frames0;
    if (s->frames == 1) { since = t1; ppa0 = s->t_ppa; wait0 = s->t_wait; frames0 = 1; }
    else if (t1 - since >= 2000000) {
        uint32_t n = s->frames - frames0;
        ESP_LOGI(TAG, "app %dx%d: %.1f pictures/s, PPA %.1f ms, waiting %.1f ms a picture, %d framebuffers%s"
                 ", %lu through bands of %d rows, %lu plain",
                 s->w, s->h, n * 1e6 / (t1 - since), (s->t_ppa - ppa0) / 1000.0 / n,
                 (s->t_wait - wait0) / 1000.0 / n, bsp_display_fb_count(), s->panel ? ", panel" : "",
                 (unsigned long)s_banded, s_band_rows, (unsigned long)s_plain);
        s_banded = s_plain = 0;
        if (s->panel && s_pt.np && s_pt.nw && s_pt.nl)
            ESP_LOGI(TAG, "panel timing: present idle %.2f + lock %.2f + give %.2f; worker wake %.2f + lock %.2f; "
                     "lock() %.2f = idle %.2f + lock %.2f + back_fb %.2f ms",
                     s_pt.p_idle / 1000.0 / s_pt.np, s_pt.p_lock / 1000.0 / s_pt.np, s_pt.p_give / 1000.0 / s_pt.np,
                     s_pt.w_wake / 1000.0 / s_pt.nw, s_pt.w_lock / 1000.0 / s_pt.nw,
                     s_pt.l_all / 1000.0 / s_pt.nl, s_pt.l_idle / 1000.0 / s_pt.nl,
                     s_pt.l_lock / 1000.0 / s_pt.nl, s_pt.l_back / 1000.0 / s_pt.nl);
        int64_t go = s_pt.go;
        memset(&s_pt, 0, sizeof(s_pt));
        s_pt.go = go;
        since = t1; ppa0 = s->t_ppa; wait0 = s->t_wait; frames0 = s->frames;
    }
}

/* pixels: the app's own frame (present_ext) or NULL = the surface's current buffer. With two
 * buffers the frame is handed to the worker and this returns at once (an app frame is first
 * copied into the surface's spare buffer, so the app may reuse its own right away); with one
 * buffer the app draws into the very buffer being scaled, so it waits as before. */
static esp_err_t present_pixels(lx_surface_t *s, const void *pixels)
{
    if (!s || !s_lock) return ESP_ERR_INVALID_ARG;
    int64_t t_w = esp_timer_get_time();
    if (s_idle) xSemaphoreTake(s_idle, portMAX_DELAY);     /* the previous frame is out */
    int64_t waited = esp_timer_get_time() - t_w;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int64_t lock_wait = esp_timer_get_time() - t_w - waited;
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (s != s_surface) goto fail;
    s->t_wait += waited;
    if (s->panel) {                                     /* lock()'s framebuffer, to the worker */
        if (s_panel_fb < 0) {                           /* present_ext without a lock() first */
            s->cur = back_fb();
            s_panel_fb = s->cur;
        }
        if (pixels) {
            memcpy(s->buf[s->cur], pixels, (size_t)s->w * s->h * 2);   /* the flip writes it back */
            s_fb_yuv[s->cur] = false;
        }
        s_panel_fb = -1;
        s_job.s = s;
        s_job.src = s->buf[s->cur];
        s_pt.p_idle += waited;
        s_pt.p_lock += lock_wait;
        s_pt.np++;
        s_pt.go = esp_timer_get_time();
        int64_t g0 = s_pt.go;
        xSemaphoreGive(s_lock);
        xSemaphoreGive(s_go);
        s_pt.p_give += esp_timer_get_time() - g0;   /* the worker or anything above the app runs first */
        return ESP_OK;
    }
    if (!s_idle || s->nbuf < 2) {
        err = present_job(s, pixels ? pixels : s->buf[s->cur]);
        if (err == ESP_OK && !pixels) s->cur = (s->cur + 1) % s->nbuf;
        goto fail;                                      /* not queued: release both */
    }
    const void *src = s->buf[s->cur];
    if (pixels) memcpy(s->buf[s->cur], pixels, (size_t)s->w * s->h * 2);   /* the driver writes it back */
    s->cur = (s->cur + 1) % s->nbuf;
    s_job.s = s;
    s_job.src = src;
    xSemaphoreGive(s_lock);
    xSemaphoreGive(s_go);
    return ESP_OK;
fail:
    xSemaphoreGive(s_lock);
    if (s_idle) xSemaphoreGive(s_idle);
    return err;
}

esp_err_t lx_comp_present(lx_surface_t *s)
{
    return present_pixels(s, NULL);
}

esp_err_t lx_comp_present_ext(lx_surface_t *s, const void *pixels)
{
    return pixels ? present_pixels(s, pixels) : ESP_ERR_INVALID_ARG;
}

esp_err_t lx_comp_launcher_present(const uint16_t *frame)
{
    if (!s_lock || !frame) return ESP_ERR_INVALID_ARG;
    wait_idle();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_surface) {                       /* an app owns the display */
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    const bsp_info_t *b = bsp_info();
    size_t bytes = (size_t)s_dw * s_dh * 2;
    esp_cache_msync((void *)frame, bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    int back = back_fb();
    uint16_t *fb = bsp_display_fb(back);
    ppa_srm_oper_config_t op = {
        .in = {
            .buffer = frame,
            .pic_w = s_dw, .pic_h = s_dh,
            .block_w = s_dw, .block_h = s_dh,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB565,
        },
        .out = {
            .buffer = fb,
            .buffer_size = (size_t)b->display_w * b->display_h * 2,
            .pic_w = b->display_w, .pic_h = b->display_h,
            .srm_cm = PPA_SRM_COLOR_MODE_RGB565,
        },
        .rotation_angle = b->display_rot == 90  ? PPA_SRM_ROTATION_ANGLE_90 :
                          b->display_rot == 180 ? PPA_SRM_ROTATION_ANGLE_180 :
                          b->display_rot == 270 ? PPA_SRM_ROTATION_ANGLE_270 : PPA_SRM_ROTATION_ANGLE_0,
        .scale_x = 1.0f,
        .scale_y = 1.0f,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    esp_err_t err = ppa_do_scale_rotate_mirror(s_srm, &op);
    if (err == ESP_OK) {
        s_fb_clean[back] = false;
        s_fb_yuv[back] = false;
        show_fb(back);
    } else {
        ESP_LOGE(TAG, "launcher present: PPA SRM failed: %s", esp_err_to_name(err));
    }
    xSemaphoreGive(s_lock);
    return err;
}

int lx_comp_touch_read(lx_surface_t *s, bsp_touch_point_t *pts, int max)
{
    if (!s || s != s_surface) return -1;
    bsp_touch_point_t raw[BSP_TOUCH_MAX_POINTS];
    int n = bsp_touch_read(raw, BSP_TOUCH_MAX_POINTS), out = 0;
    for (int i = 0; i < n && out < max; i++) {
        int x = raw[i].x - s->dst.x, y = raw[i].y - s->dst.y;
        if (x < 0 || y < 0 || x >= s->dst.w || y >= s->dst.h) continue;
        pts[out] = raw[i];
        if (s->panel) {                 /* display coordinates, whichever way the panel is mounted */
            out++;
            continue;
        }
        pts[out].x = x * s->w / s->dst.w;
        pts[out].y = y * s->h / s->dst.h;
        out++;
    }
    return n < 0 ? n : out;
}

static uint16_t *launcher_begin(bool over_app)
{
    if (!s_lock) return NULL;
    wait_idle();                        /* the app's last frame is on screen first */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_surface && !over_app) {
        xSemaphoreGive(s_lock);
        return NULL;
    }
    int back = back_fb();
    s_launcher_back = back;
    s_fb_clean[back] = false;           /* the app's next present redraws the letterbox */
    s_fb_yuv[back] = false;
    return bsp_display_fb(back);
}

uint16_t *lx_comp_launcher_begin(void)
{
    return launcher_begin(false);
}

uint16_t *lx_comp_takeover_begin(void)
{
    return launcher_begin(true);
}

/* n pixels of a YUV framebuffer (BT.601, 0-255) as RGB565 */
static __attribute__((optimize("O2"))) void yuv_rgb565(uint16_t *dst, const uint8_t *s, size_t n)
{
    for (size_t i = 0; i + 1 < n; i += 2, s += 4) {
        int u = s[0] - 128, v = s[2] - 128;
        int dr = 359 * v, dg = -88 * u - 183 * v, db = 454 * u;
        for (int k = 0; k < 2; k++) {
            int y = (s[1 + 2 * k] << 8) + 128;
            int r = (y + dr) >> 8, g = (y + dg) >> 8, b = (y + db) >> 8;
            r = r < 0 ? 0 : r > 255 ? 255 : r;
            g = g < 0 ? 0 : g > 255 ? 255 : g;
            b = b < 0 ? 0 : b > 255 ? 255 : b;
            dst[i + k] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
        }
    }
}

void lx_comp_copy_visible(uint16_t *dst)
{
    if (s_scan_yuv) {
        const bsp_info_t *bi = bsp_info();
        yuv_rgb565(dst, (const uint8_t *)bsp_display_fb(bsp_display_visible()), (size_t)bi->display_w * bi->display_h);
        return;
    }
    const bsp_info_t *b = bsp_info();
    size_t bytes = (size_t)b->display_w * b->display_h * 2;
    uint16_t *src = bsp_display_fb(bsp_display_visible());
    if (src != dst) memcpy(dst, src, bytes);
}

esp_err_t lx_comp_screenshot(char *path, size_t len)
{
    const bsp_info_t *b = bsp_info();
    int pw = b->display_w, ph = b->display_h, rot = b->display_rot;
    int w = rot == 90 || rot == 270 ? ph : pw, h = rot == 90 || rot == 270 ? pw : ph;
    int stride = (w * 2 + 3) & ~3;
    char name[48];
    struct stat st;
    mkdir("/sd/screenshots", 0775);
    for (int i = 1; i < 1000; i++) {
        snprintf(name, sizeof(name), "/sd/screenshots/shot_%03d.bmp", i);
        if (stat(name, &st) != 0) break;
    }
    uint16_t *row = heap_caps_calloc(1, stride, MALLOC_CAP_SPIRAM);
    FILE *f = row ? fopen(name, "wb") : NULL;
    if (!f) {
        free(row);
        return ESP_FAIL;
    }
    uint32_t hdr[16] = { 0 };           /* from byte 2: the 2-byte magic comes first */
    uint32_t image = (uint32_t)stride * h;
    hdr[0] = 66 + image;                /* file size */
    hdr[2] = 66;                        /* pixels offset */
    hdr[3] = 40;                        /* BITMAPINFOHEADER */
    hdr[4] = w;
    hdr[5] = h;                         /* positive: bottom row first */
    hdr[6] = 1 | (16u << 16);           /* planes, bits */
    hdr[7] = 3;                         /* BI_BITFIELDS */
    hdr[8] = image;
    hdr[13] = 0xF800;
    hdr[14] = 0x07E0;
    hdr[15] = 0x001F;
    fwrite("BM", 1, 2, f);
    fwrite(hdr, 4, 16, f);
    const uint16_t *px = bsp_display_fb(bsp_display_visible());
    uint16_t *rgb = s_scan_yuv ? heap_caps_malloc((size_t)pw * ph * 2, MALLOC_CAP_SPIRAM) : NULL;
    if (rgb) {
        lx_comp_copy_visible(rgb);
        px = rgb;
    }
    for (int y = h - 1; y >= 0; y--) {
        for (int x = 0; x < w; x++) {
            row[x] = rot == 270 ? px[x * pw + (h - 1 - y)] : rot == 90 ? px[(w - 1 - x) * pw + y] :
                     rot == 180 ? px[(h - 1 - y) * pw + (w - 1 - x)] : px[y * pw + x];
        }
        fwrite(row, 1, stride, f);
    }
    fclose(f);
    free(row);
    heap_caps_free(rgb);
    ESP_LOGI(TAG, "saved %s", name);
    if (path) snprintf(path, len, "%s", name);
    return ESP_OK;
}

void lx_comp_launcher_end(void)
{
    const bsp_info_t *b = bsp_info();
    int back = s_launcher_back >= 0 ? s_launcher_back : bsp_display_visible() ^ 1;   /* the one begin gave */
    s_launcher_back = -1;
    esp_cache_msync(bsp_display_fb(back), (size_t)b->display_w * b->display_h * 2,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    show_fb(back);
    xSemaphoreGive(s_lock);
}
