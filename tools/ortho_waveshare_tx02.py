"""Test 02: opt-in SRAM TX aggregation scratch and interval telemetry.
Applied only to the disposable Waveshare HP build of the exact V6 driver.
No RX, wire, queue, priority, or application benchmark changes.
"""
from pathlib import Path


def replace_once(path, old, new):
    source = path.read_text()
    if source.count(old) != 1:
        raise RuntimeError(f"Unexpected Test 02 anchor in {path}: {old}")
    path.write_text(source.replace(old, new, 1))


def apply(root: Path, hosted: Path):
    driver = hosted / "host/mcu/eh_host_mcu_transport/src/eh_host_bus_sdio.c"
    main = root / "launcher/main/main.c"

    replace_once(driver, "static uint32_t  sdio_tx_aggr_cap = 0;\n", """static uint32_t  sdio_tx_aggr_cap = 0;

/* Test 02: one writer owns these counters; the sampler reads atomically.
 * Durations include scheduling/lock waits, not CPU cycles. Wrapping totals.
 * Index: bytes, batches, frames, pack_us, credit_us, write_us, failures,
 * scratch placement (0=none, 1=internal, 2=external), scratch capacity,
 * streaming iterations (indicates legacy path, not successful writes). */
static _Atomic uint32_t ortho_tx_diag[10];

void portall_ortho_tx_snapshot(uint32_t out[10])
{
    for (unsigned i = 0; i < 10; ++i)
        out[i] = atomic_load(&ortho_tx_diag[i]);
}

static uint8_t *ortho_tx_scratch_alloc(uint32_t cap)
{
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT;
    const size_t reserve = 96u * 1024u;
    size_t free_bytes = heap_caps_get_free_size(caps);
    uint8_t *buf = NULL;
    if (free_bytes >= reserve && cap <= free_bytes - reserve)
        buf = heap_caps_aligned_alloc(HOSTED_MEM_ALIGNMENT, cap, caps);
    if (!buf)
        buf = eh_host_port_dma_alloc_aligned(cap, HOSTED_MEM_ALIGNMENT);
    if (buf) {
        atomic_store(&ortho_tx_diag[7], esp_ptr_internal(buf) ? 1u : 2u);
        atomic_store(&ortho_tx_diag[8], cap);
        ESP_LOGI(TAG, "Ortho TX scratch %s capacity=%lu dma_free=%u",
                 esp_ptr_internal(buf) ? "SRAM" : "external",
                 (unsigned long)cap,
                 (unsigned)heap_caps_get_free_size(caps));
    }
    return buf;
}
""")
    replace_once(driver, "sdio_tx_aggr_buf = eh_host_port_dma_alloc_aligned(cap, HOSTED_MEM_ALIGNMENT);",
                 "sdio_tx_aggr_buf = ortho_tx_scratch_alloc(cap);")
    replace_once(driver, "\t\tsdio_tx_aggr_cap = 0;\n", """\t\tsdio_tx_aggr_cap = 0;
        atomic_store(&ortho_tx_diag[7], 0);
        atomic_store(&ortho_tx_diag[8], 0);
""")
    replace_once(driver, "\t/* Pack: strict priority;", """    int64_t pack_start = esp_timer_get_time();
\t/* Pack: strict priority;""")
    replace_once(driver, "\tif (!aggr_len)\n\t\treturn;\n\n\tfor (;;) {", """\tif (!aggr_len)
\t\treturn;

    atomic_fetch_add(&ortho_tx_diag[3], (uint32_t)(esp_timer_get_time() - pack_start));
\tfor (;;) {
        int64_t credit_start = esp_timer_get_time();""")
    replace_once(driver, "\t\tif (got != BUFFER_AVAILABLE) {\n\t\t\tsdio_aggr_credit_timeouts++;", """        atomic_fetch_add(&ortho_tx_diag[4], (uint32_t)(esp_timer_get_time() - credit_start));
\t\tif (got != BUFFER_AVAILABLE) {
            atomic_fetch_add(&ortho_tx_diag[6], 1);
\t\t\tsdio_aggr_credit_timeouts++;""")
    replace_once(driver, "\t\tSDIO_DRV_LOCK();\n\t\t{\n\t\t\tuint8_t *pos = sdio_tx_aggr_buf;", """        int64_t write_start = esp_timer_get_time();
\t\tSDIO_DRV_LOCK();
\t\t{
\t\t\tuint8_t *pos = sdio_tx_aggr_buf;""")
    replace_once(driver, '\t\t\t\t\tSDIO_DRV_UNLOCK();\n\t\t\t\t\tsdio_link_failed("SDIO aggr: unrecoverable write failure");', """\t\t\t\t\tSDIO_DRV_UNLOCK();
                    atomic_fetch_add(&ortho_tx_diag[5], (uint32_t)(esp_timer_get_time() - write_start));
                    atomic_fetch_add(&ortho_tx_diag[6], 1);
\t\t\t\t\tsdio_link_failed("SDIO aggr: unrecoverable write failure");""")
    replace_once(driver, "\t\tSDIO_DRV_UNLOCK();\n\t\tbreak;\n\t}\n}\n\nstatic void sdio_write_streaming_iter", """\t\tSDIO_DRV_UNLOCK();
        atomic_fetch_add(&ortho_tx_diag[5], (uint32_t)(esp_timer_get_time() - write_start));
        atomic_fetch_add(&ortho_tx_diag[0], aggr_len);
        atomic_fetch_add(&ortho_tx_diag[1], 1);
        atomic_fetch_add(&ortho_tx_diag[2], nframes);
\t\tbreak;
\t}
}

static void sdio_write_streaming_iter""")
    replace_once(driver, "\t\t\tsdio_tx_aggregate_iter();\n\t\t\tcontinue;\n\t\t}\n\n\t\tsdio_write_streaming_iter();", """\t\t\tsdio_tx_aggregate_iter();
\t\t\tcontinue;
\t\t}

        atomic_fetch_add(&ortho_tx_diag[9], 1);
\t\tsdio_write_streaming_iter();""")

    replace_once(main, "extern void portall_ortho_rx_reads(uint32_t out[2]);",
                 "extern void portall_ortho_rx_reads(uint32_t out[2]);\nextern void portall_ortho_tx_snapshot(uint32_t out[10]);")
    replace_once(main, "    portall_ortho_rx_reads(previous_reads);", """    portall_ortho_rx_reads(previous_reads);
    uint32_t tx_prev[10] = {0};
    portall_ortho_tx_snapshot(tx_prev);""")
    replace_once(main, "        memcpy(previous, v, sizeof(previous));", """        uint32_t tx[10] = {0};
        portall_ortho_tx_snapshot(tx);
        uint32_t tx_bytes = tx[0] - tx_prev[0];
        uint32_t tx_batches = tx[1] - tx_prev[1];
        uint32_t tx_frames = tx[2] - tx_prev[2];
        uint32_t tx_fail = tx[6] - tx_prev[6];
        uint32_t tx_stream = tx[9] - tx_prev[9];
        if (tx_batches || tx_fail || tx_stream || tx[7] != tx_prev[7]) {
            ESP_LOGI("ortho_tx", "dt_ms=%lu SDIO_tx=%.2f Mbit/s wire_B=%lu batches=%lu frames=%lu pack_us=%lu credit_us=%lu write_us=%lu fail=%lu scratch=%lu cap=%lu stream_iter=%lu dma_free=%u",
                     (unsigned long)(elapsed / 1000),
                     elapsed > 0 ? (double)tx_bytes * 8.0 / (double)elapsed : 0.0,
                     (unsigned long)tx_bytes, (unsigned long)tx_batches, (unsigned long)tx_frames,
                     (unsigned long)(tx[3] - tx_prev[3]),
                     (unsigned long)(tx[4] - tx_prev[4]),
                     (unsigned long)(tx[5] - tx_prev[5]), (unsigned long)tx_fail,
                     (unsigned long)tx[7], (unsigned long)tx[8], (unsigned long)tx_stream,
                     (unsigned)heap_caps_get_free_size(dma_caps));
        }
        memcpy(tx_prev, tx, sizeof(tx_prev));
        memcpy(previous, v, sizeof(previous));""")
