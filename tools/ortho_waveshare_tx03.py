"""Test 03: instrument both TX modes and RX ring pressure.
Keep Test 02 allocation policy and the entire HP configuration unchanged.
"""
from pathlib import Path
from ortho_waveshare_tx02 import replace_once


def apply(root: Path, hosted: Path):
    driver = hosted / "host/mcu/eh_host_mcu_transport/src/eh_host_bus_sdio.c"
    main = root / "launcher/main/main.c"

    replace_once(driver, "static _Atomic uint32_t ortho_tx_diag[10];", """static _Atomic uint32_t ortho_tx_diag[10];

/* Independent counters: successful stream bytes, frames, failures, alloc
 * failures, prep/lock/credit/write us, credit failures, write retry errors,
 * internal/external send buffers, RX ring waits/us/drops, RX read errors.
 * Timing is wall time, not CPU utilization. No per-frame log or allocation. */
static _Atomic uint32_t ortho_diag03[16];

void portall_ortho_diag03_snapshot(uint32_t out[16])
{
    for (unsigned i = 0; i < 16; ++i)
        out[i] = atomic_load(&ortho_diag03[i]);
}
""")

    # Restrict edits to the non-aggregating writer, never alter other code
    # sharing a lock, cleanup or credit-check pattern.
    src = driver.read_text()
    start = src.index("static void sdio_write_streaming_iter(void)\n{")
    end = src.index("\nstatic void sdio_write_task(void *pvParameters)\n{", start)
    stream = src[start:end]

    def change(old, new):
        nonlocal stream
        if stream.count(old) != 1:
            raise RuntimeError(f"Unexpected Test 03 streaming anchor: {old}")
        stream = stream.replace(old, new, 1)

    change("\tuint8_t flag = 0;\n", """\tuint8_t flag = 0;
    bool sent = false;
    int64_t prep_start, lock_start, credit_start, write_start;
""")
    change("\tlen = buf_handle.payload_len;\n\tflag = buf_handle.flags;", """    prep_start = esp_timer_get_time();
\tlen = buf_handle.payload_len;
\tflag = buf_handle.flags;""")
    change("\t\tif (!sendbuf) {\n", """\t\tif (!sendbuf) {
            atomic_fetch_add(&ortho_diag03[3], 1);
""")
    change("\t\t/* Zerocopy path doesn't touch the pool", """        atomic_fetch_add(&ortho_diag03[esp_ptr_internal(sendbuf) ? 10 : 11], 1);
\t\t/* Zerocopy path doesn't touch the pool""")
    change("\t\tSDIO_DRV_LOCK();\n\n\t\tret = sdio_is_write_buffer_available(buf_needed);", """        atomic_fetch_add(&ortho_diag03[4], (uint32_t)(esp_timer_get_time() - prep_start));
        lock_start = esp_timer_get_time();
\t\tSDIO_DRV_LOCK();
        atomic_fetch_add(&ortho_diag03[5], (uint32_t)(esp_timer_get_time() - lock_start));
        credit_start = esp_timer_get_time();

\t\tret = sdio_is_write_buffer_available(buf_needed);
        atomic_fetch_add(&ortho_diag03[6], (uint32_t)(esp_timer_get_time() - credit_start));""")
    change("\t\tif (ret != BUFFER_AVAILABLE) {\n", """\t\tif (ret != BUFFER_AVAILABLE) {
            atomic_fetch_add(&ortho_diag03[8], 1);
""")
    change("\t\tlen_to_send = 0;\n\t\tretries = 0;\n\t\tdo {", """\t\tlen_to_send = 0;
\t\tretries = 0;
        write_start = esp_timer_get_time();
\t\tdo {""")
    change("\t\t\tif (ret) {\n", """\t\t\tif (ret) {
                atomic_fetch_add(&ortho_diag03[9], 1);
""")
    change('\t\t\t\t\tSDIO_DRV_UNLOCK();\n\t\t\t\t\tsdio_link_failed("Unrecoverable host sdio state");', """\t\t\t\t\tSDIO_DRV_UNLOCK();
                    atomic_fetch_add(&ortho_diag03[7], (uint32_t)(esp_timer_get_time() - write_start));
\t\t\t\t\tsdio_link_failed("Unrecoverable host sdio state");""")
    change("\t\t} while (data_left);\n\n\t\tsdio_tx_buf_count", """\t\t} while (data_left);

        atomic_fetch_add(&ortho_diag03[7], (uint32_t)(esp_timer_get_time() - write_start));
        atomic_fetch_add(&ortho_diag03[0], (uint32_t)len + sizeof(struct esp_payload_header));
        atomic_fetch_add(&ortho_diag03[1], 1);
        sent = true;
\t\tsdio_tx_buf_count""")
    change("done:\n\t\tif (len && !buf_handle.payload_zcopy)", """done:
        if (!sent)
            atomic_fetch_add(&ortho_diag03[2], 1);
\t\tif (len && !buf_handle.payload_zcopy)""")
    driver.write_text(src[:start] + stream + src[end:])

    # The RX reader has separate single-slot and multi-slot branches.
    # This profile uses three slots; instrument both without changing waits.
    src = driver.read_text()
    old = "            slot_wait++;"
    if src.count(old) != 2:
        raise RuntimeError("Unexpected RX slot wait anchors")
    src = src.replace(old, old + "\n            atomic_fetch_add(&ortho_diag03[12], 1);")
    old = "            portall_p4_time(&slot_us, &slot_max, start);"
    if src.count(old) != 2:
        raise RuntimeError("Unexpected RX slot duration anchors")
    src = src.replace(old, old + "\n            atomic_fetch_add(&ortho_diag03[13], (uint32_t)(esp_timer_get_time() - start));")
    driver.write_text(src)
    replace_once(driver, "\t\t\tdrops++;\n", "\t\t\tdrops++;\n            atomic_fetch_add(&ortho_diag03[14], 1);\n")
    replace_once(driver, "\t\t\terrors++;\n", "\t\t\terrors++;\n            atomic_fetch_add(&ortho_diag03[15], 1);\n")

    replace_once(main, "extern void portall_ortho_tx_snapshot(uint32_t out[10]);",
                 "extern void portall_ortho_tx_snapshot(uint32_t out[10]);\nextern void portall_ortho_diag03_snapshot(uint32_t out[16]);")
    replace_once(main, "    portall_ortho_tx_snapshot(tx_prev);", """    portall_ortho_tx_snapshot(tx_prev);
    uint32_t prev03[16] = {0};
    portall_ortho_diag03_snapshot(prev03);
    ESP_LOGI("ortho_test03", "Test 03: TX02 allocator retained; aggregate and streaming counters active");
""")
    replace_once(main, "        memcpy(tx_prev, tx, sizeof(tx_prev));", """        uint32_t d03[16] = {0};
        portall_ortho_diag03_snapshot(d03);
        uint32_t delta[16];
        for (unsigned i = 0; i < 16; ++i)
            delta[i] = d03[i] - prev03[i];
        if (tx_batches || tx_fail || delta[1] || delta[2] || delta[12] || delta[14] || delta[15]) {
            ESP_LOGI("ortho_test03", "dt_ms=%lu aggr_B=%lu stream_B=%lu total_SDIO_tx=%.2f Mbit/s aggr_batches=%lu stream_frames=%lu scratch=%lu",
                     (unsigned long)(elapsed / 1000), (unsigned long)tx_bytes, (unsigned long)delta[0],
                     elapsed > 0 ? ((double)tx_bytes + (double)delta[0]) * 8.0 / (double)elapsed : 0.0,
                     (unsigned long)tx_batches, (unsigned long)delta[1], (unsigned long)tx[7]);
            ESP_LOGI("ortho_tx_stream", "fail=%lu alloc_fail=%lu prep_us=%lu lock_us=%lu credit_us=%lu write_us=%lu credit_fail=%lu write_retry_err=%lu internal_buf=%lu external_buf=%lu",
                     (unsigned long)delta[2], (unsigned long)delta[3], (unsigned long)delta[4],
                     (unsigned long)delta[5], (unsigned long)delta[6], (unsigned long)delta[7],
                     (unsigned long)delta[8], (unsigned long)delta[9], (unsigned long)delta[10], (unsigned long)delta[11]);
            ESP_LOGI("ortho_rx_pressure", "slot_wait=%lu slot_us=%lu slot_drop=%lu read_err=%lu total_slot_drop=%lu dma_free=%u dma_largest=%u",
                     (unsigned long)delta[12], (unsigned long)delta[13], (unsigned long)delta[14], (unsigned long)delta[15],
                     (unsigned long)d03[14], (unsigned)heap_caps_get_free_size(dma_caps),
                     (unsigned)heap_caps_get_largest_free_block(dma_caps));
        }
        memcpy(prev03, d03, sizeof(prev03));
        memcpy(tx_prev, tx, sizeof(tx_prev));""")
