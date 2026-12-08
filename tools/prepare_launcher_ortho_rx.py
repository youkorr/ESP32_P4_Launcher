#!/usr/bin/env python3
"""Prepare a disposable Tab5 build with the same pinned driver in both variants."""
import argparse
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
HOSTED = ROOT / "espressif__esp_hosted"
REV = "a6589d3ae5d36affa0c9eb171c0c752a031c8dbd"

def replace_once(path, old, new):
    text = path.read_text()
    if text.count(old) != 1:
        raise RuntimeError(f"Unexpected source in {path}: {old}")
    path.write_text(text.replace(old, new, 1))

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("profile", choices=["reference", "ortho", "ortho-v6", "ortho-v6-hp-40"])
    profile = parser.parse_args().profile
    if HOSTED.exists():
        raise SystemExit("Use a fresh checkout for each profile")
    subprocess.run(["git", "init", str(HOSTED)], check=True)
    subprocess.run(["git", "-C", str(HOSTED), "fetch", "--depth=1", "https://github.com/youkorr/esp-hosted-mcu.git", REV], check=True)
    subprocess.run(["git", "-C", str(HOSTED), "checkout", "--detach", "FETCH_HEAD"], check=True)
    actual = subprocess.check_output(["git", "-C", str(HOSTED), "rev-parse", "HEAD"], text=True).strip()
    if actual != REV:
        raise RuntimeError("Driver revision mismatch")
    subprocess.run(["git", "-C", str(HOSTED), "submodule", "update", "--init", "--recursive"], check=True)
    # Runtime diagnosis: the previous active-high pulse parked GPIO15 low
    # and failed at SDIO OCR, before the Hosted handshake. Test the original
    # Hosted 3.1 active-low pulse (park high) with a longer reset interval.
    # This is an A/B diagnostic hypothesis, not a confirmed Tab5 polarity.
    replace_once(HOSTED / "port/os/idf/src/eh_host_port_power.c",
        "#define EH_HOST_PORT_RESET_PULSE_MS        10",
        "#define EH_HOST_PORT_RESET_PULSE_MS        50")
    manifest = ROOT / "boards/m5stack_tab5/board/idf_component.yml"
    replace_once(manifest, '  espressif/esp_hosted: "2.12.13"',
        '  espressif/esp_hosted:\n    version: "*"\n    override_path: "../../../espressif__esp_hosted"')
    common = ROOT / "launcher/sdkconfig.defaults"
    replace_once(common, "CONFIG_ESP_HOSTED_SDIO_HOST_INTERFACE=y",
        "CONFIG_ESP_HOSTED_HOST_TRANSPORT_BUS_SDIO=y")
    replace_once(common, "CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y",
        "# CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM removed for Hosted 3.x")
    board = ROOT / "boards/m5stack_tab5/sdkconfig.board"
    for old, new in [
        ("CONFIG_ESP_HOSTED_SDIO_PIN_", "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_"),
        ("CONFIG_ESP_HOSTED_SDIO_GPIO_RESET_SLAVE", "CONFIG_ESP_HOSTED_HOST_RESET_GPIO"),
        ("CONFIG_ESP_HOSTED_SDIO_TX_Q_SIZE", "CONFIG_ESP_HOSTED_HOST_SDIO_TX_Q_SIZE"),
        ("CONFIG_ESP_HOSTED_SDIO_RX_Q_SIZE", "CONFIG_ESP_HOSTED_HOST_SDIO_RX_Q_SIZE"),
    ]:
        board.write_text(board.read_text().replace(old,new))
    replace_once(board, "CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_HIGH=y",
        "# Tab5 diagnostic: Hosted 3.1 default reset pulse, parked high")
    replace_once(board, "CONFIG_ESP_HOSTED_ENABLE_BT_BLUEDROID=y",
        "CONFIG_ESP_HOSTED_HOST_FEAT_BT=y")
    replace_once(board, "CONFIG_ESP_HOSTED_BLUEDROID_HCI_VHCI=y",
        "# Hosted 3.x uses its HCI byte pipe instead of legacy VHCI")
    # Network-only diagnostic: the vendored 5.5 camera stack overrides native
    # IDF 6 drivers and uses removed private HAL/DMA APIs. Exclude it from both
    # disposable profiles until the camera pipeline is ported separately.
    # lx_svc_cam.c already supplies unsupported-camera weak BSP functions.
    extra = ROOT / "boards/m5stack_tab5/extra_components.txt"
    for component in ("lx_camdrv", "espressif__esp_cam_sensor",
                      "espressif__esp_video", "esp_driver_cam", "espressif__esp_h264"):
        replace_once(extra, f"drivers/{component}\n", "")
    board_cmake = ROOT / "boards/m5stack_tab5/board/CMakeLists.txt"
    replace_once(board_cmake, ' "board_camera.c"', "")
    replace_once(board_cmake, " esp_timer lx_camdrv", " esp_timer")
    for option in ("CONFIG_CAMERA_SC202CS", "CONFIG_CAMERA_SC202CS_MIPI_RAW8_1280X720_30FPS",
                   "CONFIG_CAMERA_SC202CS_DEFAULT_IPA_JSON_CONFIGURATION_FILE",
                   "CONFIG_ESP_VIDEO_ENABLE_ISP_PIPELINE_CONTROLLER"):
        replace_once(board, f"{option}=y", f"# {option} omitted for network-only test")
    print("Network-only Tab5 profiles: camera capture and recording unavailable")
    # IDF 6.1 splits DPI input (framebuffer) and output (panel) formats.
    # Preserve RGB565 on both sides and retain both framebuffers/timings.
    display = ROOT / "boards/m5stack_tab5/board/board_display.c"
    raw = display.read_bytes()
    old = b".pixel_format = LCD_COLOR_PIXEL_FORMAT_RGB565,"
    new = (b".in_color_format = LCD_COLOR_FMT_RGB565,\n"
           b"        .out_color_format = LCD_COLOR_FMT_RGB565,")
    if raw.count(old) != 2:
        raise RuntimeError("Unexpected Tab5 DPI configuration")
    display.write_bytes(raw.replace(old, new))
    # The user's working ESPHome ILI9881C configuration requests 60 MHz.
    # IDF 6.1 had rounded the Launcher's 75 MHz to 80 MHz at runtime.
    raw = display.read_bytes()
    old_clock = b".dpi_clock_freq_mhz = 75,"
    if raw.count(old_clock) != 1:
        raise RuntimeError("Unexpected original ILI9881C clock")
    raw = raw.replace(old_clock, b".dpi_clock_freq_mhz = 60,")
    display.write_bytes(raw)
    # Test the physical DSI link independently of PPA / PSRAM scanout,
    # then restore normal scanout. Log the result for DevLink bootlog.
    replace_once(display, "    bsp_display_show(0);\n    bsp_display_backlight(100);",
        """    ESP_RETURN_ON_ERROR(bsp_display_show(0), TAG, "initial scanout");
    bsp_display_backlight(100);
    if (type == BOARD_PANEL_ILI9881C) {
        esp_err_t pattern = esp_lcd_dpi_panel_set_pattern(s_panel, MIPI_DSI_PATTERN_BAR_VERTICAL);
        ESP_LOGI(TAG, "ILI9881C diagnostic: hardware color bars: %s", esp_err_to_name(pattern));
        if (pattern == ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(1500));
            ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_set_pattern(s_panel, MIPI_DSI_PATTERN_NONE),
                                TAG, "restore framebuffer scanout");
        }
    }""")
    # IDF 6 moves USB host to the component registry. The old project-local
    # IDF 5.5.6 override shadows the already resolved managed component.
    # Preserve the source in the checkout but move it out of EXTRA_COMPONENT_DIRS.
    (ROOT / "components/usb").rename(ROOT / "legacy_usb_idf55")
    input_manifest = ROOT / "components/lx_input/idf_component.yml"
    replace_once(input_manifest, '  espressif/usb_host_hid: "1.2.1"',
        '  espressif/usb_host_hid: "1.2.1"\n  espressif/usb: "1.6.1"')
    for component in ("lx_input", "lx_loader", "lx_usbd"):
        cmake = ROOT / f"components/{component}/CMakeLists.txt"
        replace_once(cmake, " usb ", " espressif__usb ")
    # Drop IDF 5.5 private HCD/HAL link wrappers in the diagnostic builds.
    input_cmake = ROOT / "components/lx_input/CMakeLists.txt"
    source = input_cmake.read_text()
    marker = "# USB host BNA workaround"
    if source.count(marker) != 1:
        raise RuntimeError("Unexpected USB wrapper CMake configuration")
    input_cmake.write_text(source[:source.index(marker)])
    input_c = ROOT / "components/lx_input/lx_input_usb.c"
    for header in ('hal/usb_dwc_hal.h', 'hal/usb_dwc_ll.h', 'soc/usb_utmi_struct.h'):
        replace_once(input_c, f'#include "{header}"\n', "")
    source = input_c.read_text()
    start = source.index("/* ── USB host BNA workaround")
    end = source.index("#define MAX_DEVS 8", start)
    input_c.write_text(source[:start] +
        "/* Legacy private HAL workaround disabled in IDF 6 diagnostic builds. */\n"
        "static volatile uint32_t s_bna_count;\n\n" + source[end:])
    # IDF 6.1 runtime rejected fsls_only (ESP_ERR_NOT_SUPPORTED).
    # Retain the original standard USB host configuration instead.
    # Upstream USB has whole-interface claims but not the Launcher's custom
    # selective endpoint API. Advertise ABI v1 rather than silently overclaiming.
    service = ROOT / "components/lx_loader/lx_svc_usbh.c"
    source = service.read_text()
    start = source.index("static int usbh_claim_endpoint(")
    end = source.index("static int usbh_release(", start)
    service.write_text(source[:start] + source[end:])
    replace_once(service, "PAPP_IF_USBH, PAPP_IF_USBH_VER, sizeof(papp_if_usbh_t)",
        "PAPP_IF_USBH, 1, offsetof(papp_if_usbh_t, claim_endpoint)")
    replace_once(service, ".claim_endpoint = usbh_claim_endpoint,", ".claim_endpoint = NULL,")
    replace_once(service, '#include "usb/usb_host.h"', '#include <stddef.h>\n#include "usb/usb_host.h"')
    doc = ROOT / "docs/ORTHO_RX_TAB5_EXPERIMENT.md"
    with doc.open("a") as out:
        out.write("\nIDF 6 diagnostic USB: managed espressif/usb 1.6.1 replaces the "
                  "vendored IDF 5.5 driver. Standard USB Host remains enabled; "
                  "selective endpoint claims and the legacy BNA workaround are "
                  "not available in these experimental builds. USB hardware "
                  "behavior is unvalidated. Both profiles use the same USB stack.\n")
    print("Network-only Tab5 profiles: managed USB 1.6.1, USBH ABI v1")
    # IDF 6.1 uses PSA-backed Mbed TLS: SSL no longer accepts a per-config
    # RNG callback. IDF initializes PSA Crypto at boot; verify it explicitly.
    # Preserve the existing certificate, hostname and ALPN policy.
    tls = ROOT / "components/lx_loader/lx_svc_net.c"
    replace_once(tls, '#if defined(MBEDTLS_PSA_CRYPTO_C)\n#include "psa/crypto.h"\n#endif',
        '#include "psa/crypto.h"')
    replace_once(tls, """static int rng(void *p, unsigned char *b, size_t n)
{
    esp_fill_random(b, n);
    return 0;
}

""", "")
    replace_once(tls, """#if defined(MBEDTLS_PSA_CRYPTO_C)
        psa_crypto_init();
#endif
""", "")
    replace_once(tls, """        int ret = mbedtls_ssl_config_defaults(&t->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                              MBEDTLS_SSL_PRESET_DEFAULT);
        mbedtls_ssl_conf_rng(&t->conf, rng, NULL);""",
        """        if (psa_crypto_init() != PSA_SUCCESS) {
            ESP_LOGE(TAG, "PSA Crypto initialization failed");
            r = PAPP_E_IO;
            goto fail;
        }
        int ret = mbedtls_ssl_config_defaults(&t->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                              MBEDTLS_SSL_PRESET_DEFAULT);""")
    # IDF 6 moved the flash internal header into esp_private; the existing
    # protection API retains its signature. Keep the migration logic intact.
    layout = ROOT / "components/lx_update/lx_layout.c"
    replace_once(layout, '#include "esp_flash_internal.h"',
        '#include "esp_private/esp_flash_internal.h"')
    # Mbed TLS 4 removed the legacy SHA-256 API. Use PSA's streaming hash
    # and fail closed on any crypto error, preserving size and digest checks.
    updater = ROOT / "components/lx_update/lx_update_net.c"
    replace_once(updater, '#include "mbedtls/sha256.h"', '#include "psa/crypto.h"')
    replace_once(updater, """    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    long got = 0;
    bool ok = buf && f && c && lx_http_open(c, s_why, sizeof(s_why)) == 200;""",
        """    psa_hash_operation_t sha = PSA_HASH_OPERATION_INIT;
    long got = 0;
    bool ok = psa_crypto_init() == PSA_SUCCESS &&
              psa_hash_setup(&sha, PSA_ALG_SHA_256) == PSA_SUCCESS &&
              buf && f && c && lx_http_open(c, s_why, sizeof(s_why)) == 200;""")
    replace_once(updater, """        mbedtls_sha256_update(&sha, buf, n);
        ok = fwrite(buf, 1, n, f) == (size_t)n;""",
        """        ok = psa_hash_update(&sha, buf, (size_t)n) == PSA_SUCCESS &&
             fwrite(buf, 1, n, f) == (size_t)n;""")
    replace_once(updater, """    uint8_t hash[32];
    mbedtls_sha256_finish(&sha, hash);
    mbedtls_sha256_free(&sha);""",
        """    uint8_t hash[32] = {0};
    size_t hash_len = 0;
    if (ok) {
        ok = psa_hash_finish(&sha, hash, sizeof(hash), &hash_len) == PSA_SUCCESS &&
             hash_len == sizeof(hash);
    }
    psa_hash_abort(&sha);""")
    # App Store uses the same legacy SHA API in both local file checks
    # and streaming downloads. Do not accept a file when hashing fails.
    store = ROOT / "components/lx_update/lx_appstore.c"
    replace_once(store, '#include "mbedtls/sha256.h"', '#include "psa/crypto.h"')
    replace_once(store, """    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    size_t n;
    while ((n = fread(buf, 1, CHUNK, f)) > 0) mbedtls_sha256_update(&ctx, buf, n);   /* aligned: no sector-at-a-time reads */
    fclose(f);
    free(buf);
    mbedtls_sha256_finish(&ctx, hash);
    mbedtls_sha256_free(&ctx);""",
        """    psa_hash_operation_t ctx = PSA_HASH_OPERATION_INIT;
    bool ok = psa_crypto_init() == PSA_SUCCESS &&
              psa_hash_setup(&ctx, PSA_ALG_SHA_256) == PSA_SUCCESS;
    size_t n, hash_len = 0;
    while (ok && (n = fread(buf, 1, CHUNK, f)) > 0)
        ok = psa_hash_update(&ctx, buf, n) == PSA_SUCCESS;
    if (ferror(f)) ok = false;
    fclose(f);
    free(buf);
    if (ok) ok = psa_hash_finish(&ctx, hash, sizeof(hash), &hash_len) == PSA_SUCCESS &&
                 hash_len == sizeof(hash);
    psa_hash_abort(&ctx);
    if (!ok) return;""")
    replace_once(store, """    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    long got = 0;
    int status = buf && f && c ? lx_http_open(c, s_why, sizeof(s_why)) : -1;
    bool ok = status == 200;""",
        """    psa_hash_operation_t ctx = PSA_HASH_OPERATION_INIT;
    bool hash_ok = psa_crypto_init() == PSA_SUCCESS &&
                   psa_hash_setup(&ctx, PSA_ALG_SHA_256) == PSA_SUCCESS;
    long got = 0;
    int status = hash_ok && buf && f && c ? lx_http_open(c, s_why, sizeof(s_why)) : -1;
    bool ok = status == 200;
    if (!hash_ok) snprintf(s_why, sizeof(s_why), "SHA-256 setup failed");""")
    replace_once(store, "        mbedtls_sha256_update(&ctx, buf, n);",
        """        if (psa_hash_update(&ctx, buf, (size_t)n) != PSA_SUCCESS) {
            ok = false;
            snprintf(s_why, sizeof(s_why), "SHA-256 update failed");
            break;
        }""")
    replace_once(store, """    uint8_t hash[32];
    mbedtls_sha256_finish(&ctx, hash);
    mbedtls_sha256_free(&ctx);""",
        """    uint8_t hash[32] = {0};
    size_t hash_len = 0;
    if (ok && (psa_hash_finish(&ctx, hash, sizeof(hash), &hash_len) != PSA_SUCCESS ||
               hash_len != sizeof(hash))) {
        ok = false;
        snprintf(s_why, sizeof(s_why), "SHA-256 finish failed");
    }
    psa_hash_abort(&ctx);""")
    # IP101 was split out of esp_eth in IDF 6; use Espressif's managed PHY.
    eth = ROOT / "components/eth_ip101"
    (eth / "idf_component.yml").write_text('dependencies:\n  espressif/ip101: "1.1.0"\n')
    replace_once(eth / "eth_ip101.c", '#include "esp_eth.h"',
        '#include "esp_eth.h"\n#include "esp_eth_phy_ip101.h"')
    with doc.open("a") as out:
        out.write("\\nRuntime diagnostic revision: original ILI9881C requests 60 MHz; "
                  "hardware color bars for 1.5 s before normal scanout. "
                  "USB host uses default speed negotiation. C6 reset tests "
                  "default Hosted 3.1 polarity (park high), 50 ms pulse, "
                  "rather than the previous unsuccessful park-low pulse. "
                  "All three changes require hardware verification. No C6 firmware update.\\n".replace("\\n", "\n"))
    # Enable the driver's existing counters in both A/B profiles. A direct
    # symbol reference verifies the selected driver at link time.
    main_c = ROOT / "launcher/main/main.c"
    replace_once(main_c, "void app_main(void)\n", "/* Transport counters exported by the pinned ESP-Hosted driver.\n * The strong reference also makes the link fail if that driver was not selected.\n * A separate low-priority sampler reports even after the transport becomes idle. */\nextern void portall_ortho_rx_snapshot(uint32_t out[8]);\nextern void portall_ortho_rx_reads(uint32_t out[2]);\n\nstatic void ortho_diag_task(void *arg)\n{\n    (void)arg;\n    uint32_t previous[8] = {0};\n    portall_ortho_rx_snapshot(previous);\n    uint32_t previous_reads[2] = {0};\n    portall_ortho_rx_reads(previous_reads);\n    int64_t previous_us = esp_timer_get_time();\n    const uint32_t dma_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT;\n    ESP_LOGI(\"ortho_diag\", \"engine=%lu sram_profile=%lu affinity=%d slots=%d clock_khz=%d\",\n             (unsigned long)previous[0], (unsigned long)previous[7],\n             CONFIG_PORTALL_P4_SDIO_AFFINITY, CONFIG_ESP_HOSTED_HOST_SDIO_RX_STAGING_SLOTS,\n             CONFIG_ESP_HOSTED_HOST_SDIO_CLK_KHZ);\n    for (;;) {\n        vTaskDelay(pdMS_TO_TICKS(2000));\n        uint32_t v[8] = {0};\n        portall_ortho_rx_snapshot(v);\n        uint32_t reads[2] = {0};\n        portall_ortho_rx_reads(reads);\n        int64_t now = esp_timer_get_time();\n        int64_t elapsed = now - previous_us;\n        uint32_t wire = v[4] - previous[4];\n        uint32_t direct = v[1] - previous[1];\n        uint32_t direct_bytes = v[3] - previous[3];\n        uint32_t fallback = v[2] - previous[2];\n        if (wire || direct || fallback || v[5] != previous[5] || v[6] != previous[6]) {\n            ESP_LOGI(\"ortho_diag\", \"engine=%lu dt_ms=%lu direct_pkts=%lu direct_B=%lu fallback=%lu wire_B=%lu reads=%lu chained=%lu SDIO_rx=%.2f Mbit/s ready_mask=0x%02lx sram_mask=0x%02lx dma_free=%u dma_largest=%u total_direct=%lu total_fallback=%lu\",\n                     (unsigned long)v[0], (unsigned long)(elapsed / 1000),\n                     (unsigned long)direct, (unsigned long)direct_bytes,\n                     (unsigned long)fallback, (unsigned long)wire,\n                     (unsigned long)(reads[0] - previous_reads[0]),\n                     (unsigned long)(reads[1] - previous_reads[1]),\n                     elapsed > 0 ? (double)wire * 8.0 / (double)elapsed : 0.0,\n                     (unsigned long)v[5], (unsigned long)v[6],\n                     (unsigned)heap_caps_get_free_size(dma_caps),\n                     (unsigned)heap_caps_get_largest_free_block(dma_caps),\n                     (unsigned long)v[1], (unsigned long)v[2]);\n        }\n        memcpy(previous, v, sizeof(previous));\n        memcpy(previous_reads, reads, sizeof(previous_reads));\n        previous_us = now;\n    }\n}\n\nvoid app_main(void)\n")
    replace_once(main_c, "    ESP_LOGI(TAG, \"ready\");", "    ESP_LOGI(TAG, \"ready\");\n    if (xTaskCreate(ortho_diag_task, \"ortho_diag\", 4096, NULL, 1, NULL) != pdPASS)\n        ESP_LOGE(TAG, \"Ortho diagnostic sampler could not start\");")
    enabled = not profile.startswith("reference")
    v6 = profile.startswith("ortho-v6")
    clock_khz = 40000
    slots = 3 if v6 else 2
    affinity = 2 if v6 else int(enabled)
    with board.open("a") as out:
        out.write("\n# Experimental Hosted 3.1 / Tab5 comparison\n")
        out.write("CONFIG_ESP_HOSTED_SDIO_SLOT_1=y\n")
        out.write("CONFIG_ESP_HOSTED_HOST_SDIO_BUS_WIDTH_4=y\n")
        out.write(f"CONFIG_ESP_HOSTED_HOST_SDIO_CLK_KHZ={clock_khz}\n")
        out.write("CONFIG_ESP_HOSTED_HOST_SDIO_RX_STREAMING_MODE=y\n")
        out.write(f"CONFIG_ESP_HOSTED_HOST_SDIO_RX_STAGING_SLOTS={slots}\n")
        out.write("CONFIG_PORTALL_P4_RX_ENGINE=y\n" if enabled else "# CONFIG_PORTALL_P4_RX_ENGINE is not set\n")
        out.write(f"CONFIG_PORTALL_P4_SDIO_AFFINITY={affinity}\n")
        out.write(f"CONFIG_PORTALL_P4_RX_SRAM={int(enabled)}\n")
        out.write("CONFIG_ORTHO_RX_DIAGNOSTICS=y\n")
        out.write("CONFIG_ORTHO_TX_ACK_BATCH=y\n" if v6 else "# CONFIG_ORTHO_TX_ACK_BATCH is not set\n")
        out.write(f"CONFIG_ORTHO_SDIO_RX_CHAIN={4 if v6 else 0}\n")
        if v6:
            out.write("CONFIG_ORTHO_SDIO_RX_LAZY_CLEAR=y\n")
    if profile == "ortho-v6-hp-40":
        # Select PERF explicitly in place of SIZE, then append the ESPHome-inspired
        # network settings in the board fragment, which is loaded after common defaults.
        replace_once(common, "CONFIG_COMPILER_OPTIMIZATION_SIZE=y", "# CONFIG_COMPILER_OPTIMIZATION_SIZE is not set")
        with board.open("a") as out:
            out.write("\n" + (ROOT / "tools/ortho_waveshare_hp.defaults").read_text())
        net = ROOT / "components/lx_net/lx_net.c"
        replace_once(net, "    s_started = true;\n", """    esp_err_t hp_ps = esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_LOGI(TAG, "Ortho HP Wi-Fi power save disable: %s", esp_err_to_name(hp_ps));
    s_started = true;
""")
    if profile == "ortho-v6-hp-40":
        from ortho_waveshare_tx02 import apply
        apply(ROOT, HOSTED)
        from ortho_waveshare_tx03 import apply as apply_test03
        apply_test03(ROOT, HOSTED)
        from ortho_waveshare_tx04 import apply as apply_test04
        apply_test04(ROOT, HOSTED)
    print(f"Prepared {profile}: Hosted revision {actual}, Tab5 diagnostic reset parked high")

if __name__ == "__main__":
    main()
