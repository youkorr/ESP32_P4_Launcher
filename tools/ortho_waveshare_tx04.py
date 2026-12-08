"""Test 04: let RX use SDIO during legacy TX credit backoff.

Retain Test 03 diagnostics, credit policy, successful-write lock ownership,
retry limits, buffer configuration and negotiated aggregate path.
"""
from pathlib import Path
from ortho_waveshare_tx02 import replace_once


def apply(root: Path, hosted: Path):
    driver = hosted / "host/mcu/eh_host_mcu_transport/src/eh_host_bus_sdio.c"
    main = root / "launcher/main/main.c"

    source = driver.read_text()
    start = source.index("static int sdio_is_write_buffer_available(uint32_t buf_needed)\n{")
    end = source.index("\n/* Non-blocking credit probe", start)
    credit = source[start:end]
    old = "\t\t\t\teh_host_port_task_delay_us(interval_us);"
    new = """                /* The single TX worker owns the credit cache. The caller
                 * holds the bus lock; release only for backoff, never for a
                 * register access or the credited write. RX can drain now.
                 * Reacquire on every path before returning to the caller. */
                SDIO_DRV_UNLOCK();
                eh_host_port_task_delay_us(interval_us);
                SDIO_DRV_LOCK();"""
    if credit.count(old) != 1:
        raise RuntimeError("Unexpected Test 04 legacy credit backoff anchor")
    # Only the legacy writer calls this blocking helper, with the lock held.
    if source.count("sdio_is_write_buffer_available(buf_needed)") != 1:
        raise RuntimeError("Unexpected legacy credit caller")
    driver.write_text(source[:start] + credit.replace(old, new, 1) + source[end:])
    replace_once(main,
        '    ESP_LOGI("ortho_test03", "Test 03: TX02 allocator retained; aggregate and streaming counters active");',
        '    ESP_LOGI("ortho_test03", "Test 03: TX02 allocator retained; aggregate and streaming counters active");\n'
        '    ESP_LOGI("ortho_test04", "Test 04: legacy TX credit backoff releases SDIO lock; existing credit_us includes unlocked wait");')
