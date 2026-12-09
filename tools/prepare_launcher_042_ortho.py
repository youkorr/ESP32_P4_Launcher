#!/usr/bin/env python3
"""Overlay Ortho V6 onto official 0.42.0 in a fresh IDF 6.1.1 checkout."""
import argparse
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
HOSTED = ROOT / "espressif__esp_hosted"
REV = "a6589d3ae5d36affa0c9eb171c0c752a031c8dbd"

def replace_once(path, old, new):
    source = path.read_text()
    if source.count(old) != 1:
        raise RuntimeError(f"Unexpected source in {path}: {old}")
    path.write_text(source.replace(old, new, 1))

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("board", choices=["m5stack_tab5", "waveshare_p4_7b"])
    args = parser.parse_args()
    tab = args.board == "m5stack_tab5"
    if HOSTED.exists():
        raise SystemExit("Use a fresh checkout")
    subprocess.run(["git", "init", str(HOSTED)], check=True)
    subprocess.run(["git", "-C", str(HOSTED), "fetch", "--depth=1", "https://github.com/youkorr/esp-hosted-mcu.git", REV], check=True)
    subprocess.run(["git", "-C", str(HOSTED), "checkout", "--detach", "FETCH_HEAD"], check=True)
    if subprocess.check_output(["git", "-C", str(HOSTED), "rev-parse", "HEAD"], text=True).strip() != REV:
        raise RuntimeError("Driver revision mismatch")
    subprocess.run(["git", "-C", str(HOSTED), "submodule", "update", "--init", "--recursive"], check=True)
    board_dir = ROOT / "boards" / args.board
    manifest = board_dir / "board/idf_component.yml"
    replace_once(manifest, '  espressif/esp_hosted: "2.12.13"',
        '  espressif/esp_hosted:\n    version: "*"\n    override_path: "../../../espressif__esp_hosted"')
    common = ROOT / "launcher/sdkconfig.defaults"
    replace_once(common, "CONFIG_ESP_HOSTED_SDIO_HOST_INTERFACE=y",
        "CONFIG_ESP_HOSTED_HOST_TRANSPORT_BUS_SDIO=y")
    replace_once(common, "CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y",
        "# CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM removed for Hosted 3.x")
    board = board_dir / "sdkconfig.board"
    for old, new in [
        ("CONFIG_ESP_HOSTED_SDIO_PIN_", "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_"),
        ("CONFIG_ESP_HOSTED_SDIO_GPIO_RESET_SLAVE", "CONFIG_ESP_HOSTED_HOST_RESET_GPIO"),
        ("CONFIG_ESP_HOSTED_SDIO_TX_Q_SIZE", "CONFIG_ESP_HOSTED_HOST_SDIO_TX_Q_SIZE"),
        ("CONFIG_ESP_HOSTED_SDIO_RX_Q_SIZE", "CONFIG_ESP_HOSTED_HOST_SDIO_RX_Q_SIZE"),
    ]:
        board.write_text(board.read_text().replace(old,new))
    if tab:
        # Match the most recent Ortho Tab5 experiment; physical reset still needs checking.
        replace_once(board, "CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_HIGH=y",
            "# Hosted 3.1 diagnostic reset: parked high")
        replace_once(HOSTED / "port/os/idf/src/eh_host_port_power.c",
            "#define EH_HOST_PORT_RESET_PULSE_MS        10",
            "#define EH_HOST_PORT_RESET_PULSE_MS        50")
    replace_once(board, "CONFIG_ESP_HOSTED_ENABLE_BT_BLUEDROID=y",
        "CONFIG_ESP_HOSTED_HOST_FEAT_BT=y")
    replace_once(board, "CONFIG_ESP_HOSTED_BLUEDROID_HCI_VHCI=y",
        "# Hosted 3.x HCI byte pipe")
    with board.open("a") as out:
        if not tab:
            out.write("\nCONFIG_ESP32P4_SELECTS_REV_LESS_V3=y\nCONFIG_ESP32P4_REV_MIN_1=y\n")
        out.write("""
CONFIG_ESP_HOSTED_SDIO_SLOT_1=y
CONFIG_ESP_HOSTED_HOST_SDIO_BUS_WIDTH_4=y
CONFIG_ESP_HOSTED_HOST_SDIO_CLK_KHZ=40000
CONFIG_ESP_HOSTED_HOST_SDIO_RX_STREAMING_MODE=y
CONFIG_ESP_HOSTED_HOST_SDIO_RX_STAGING_SLOTS=3
CONFIG_PORTALL_P4_RX_ENGINE=y
CONFIG_PORTALL_P4_SDIO_AFFINITY=2
CONFIG_PORTALL_P4_RX_SRAM=1
CONFIG_ORTHO_RX_DIAGNOSTICS=y
CONFIG_ORTHO_TX_ACK_BATCH=y
CONFIG_ORTHO_SDIO_RX_CHAIN=4
CONFIG_ORTHO_SDIO_RX_LAZY_CLEAR=y
""")
        out.write((ROOT / "tools/ortho_launcher_042.defaults").read_text())
    if not tab:
        with (ROOT / "components/lx_loader/idf_component.yml").open("a") as out:
            out.write('  cherry-embedded/cherryusb: "1.6.1"\n')
        with board.open("a") as out:
            out.write("\nCONFIG_CHERRYUSB=y\nCONFIG_CHERRYUSB_HOST=y\nCONFIG_CHERRYUSB_HOST_DWC2_ESP=y\n# CONFIG_CHERRYUSB_HOST_BLUETOOTH is not set\n")
    if not tab:
        from migrate_game60_idf611 import apply as migrate_idf611
        migrate_idf611()
        # IDF 6 removed the built-in json component. Preserve the cJSON API.
        update = ROOT / "components/lx_update"
        replace_once(update / "CMakeLists.txt", "esp-tls mbedtls json)", "esp-tls mbedtls espressif__cjson)")
        (update / "idf_component.yml").write_text('dependencies:\n  espressif/cjson: "1.7.19"\n')
        launcher_main = ROOT / "launcher/main"
        replace_once(launcher_main / "CMakeLists.txt", "fatfs vfs json lwip", "fatfs vfs espressif__cjson lwip")
        replace_once(launcher_main / "idf_component.yml", '  lvgl/lvgl: "9.2.2"\n',
            '  lvgl/lvgl: "9.2.2"\n  espressif/cjson: "1.7.19"\n')
        # Check all project component definitions, not only the first one
        # reported by CMake. Comments and the legacy USB tree are excluded.
        import re
        roots = (ROOT / "components", ROOT / "launcher/main", board_dir)
        stale_json = []
        for root in roots:
            for cmake in root.rglob("CMakeLists.txt"):
                code = "\n".join(line.split("#", 1)[0] for line in cmake.read_text().splitlines())
                for match in re.finditer(r"\b(?:PRIV_REQUIRES|REQUIRES)\s+([^)]*)", code):
                    if re.search(r'(?<![\w/.-])json(?![\w/.-])', match.group(1)):
                        stale_json.append(str(cmake.relative_to(ROOT)))
                        break
        if stale_json:
            raise RuntimeError("Legacy json dependency still present: " + ", ".join(sorted(set(stale_json))))
        print("IDF 6.1 cJSON dependency verified in lx_update and launcher/main")

        # BT9: one HCI policy variable at a time. Keep the original BT7
        # continuous audio behavior for a meaningful active-audio comparison.
        speaker = ROOT / "components/lx_loader/lx_bt_speaker.c"
        source = speaker.read_text()
        if source.count("#if CONFIG_CHERRYUSB_HOST\n") != 9:
            raise RuntimeError("Unexpected BT8 idle guards")
        speaker.write_text(source.replace("#if CONFIG_CHERRYUSB_HOST\n", "#if 0 /* BT9: BT8 idle experiment disabled */\n"))

        # Match Portall's default link policy: do not clear the sniff bit.
        # Keep the existing role and credit workarounds: upstream documents
        # controller resets when they are removed, particularly on CSR.
        cherry = ROOT / "components/lx_loader/lx_bt_cherry.c"
        replace_once(cherry, """    if (type == H4_CMD && len >= 6 && data[2] == 0x08) {
        if (data[1] == 0x0F) data[4] &= ~0x04;                  /* Write Default Link Policy Settings */
        else if (data[1] == 0x0D && len >= 8) data[6] &= ~0x04; /* Write Link Policy Settings (handle, policy) */
    }""", """    /* BT9: leave Bluedroid's link policy unchanged, as Portall does. */""")
        replace_once(cherry, '    ESP_LOGI(TAG,"CherryUSB 1.6.1 HS host exclusive, init=%d",e);',
            '    ESP_LOGI(TAG,"BT11: native sniff; continuous A2DP; selectable AFH and HCI policies; CherryUSB 1.6.1 HS init=%d",e);')
        # BT10: isolate the manually forced AFH map. Default to the controller's
        # native policy as in Portall. Restore BT9 policy via an SD marker + reboot.
        bt = ROOT / "components/lx_loader/lx_bt.c"
        replace_once(bt, "static int  s_afh_chan = -1;", "static bool s_bt10_force_afh;\nstatic int  s_afh_chan = -1;")
        replace_once(bt, "    if (!s_running || !s_classic) return;\n    int ch = lx_net_channel();", "    if (!s_running || !s_classic || !s_bt10_force_afh) return;\n    int ch = lx_net_channel();")
        replace_once(bt, "        s_afh_chan = -1;\n        afh_apply();", "        FILE *afh_flag = fopen(\"/sd/config/ortho_bt_force_afh.txt\", \"r\");\n        s_bt10_force_afh = afh_flag != NULL;\n        if (afh_flag) fclose(afh_flag);\n        s_afh_chan = s_bt10_force_afh ? -1 : 0;\n        ESP_LOGI(TAG, \"BT10 AFH: %s\", s_bt10_force_afh ? \"Launcher forced map\" : \"native controller classification\");\n        afh_apply();")
        replace_once(cherry, "static unsigned errors;", "static unsigned errors;\n/* BT10 diagnostics: independent interval counters, no changes to HCI flow. */\nstatic uint32_t diag_tx_pkts, diag_tx_bytes, diag_tx_us, diag_tx_fail;\nstatic uint32_t diag_rx_evt_bytes, diag_rx_acl_bytes;")
        replace_once(cherry, "            err=usbh_submit_urb(&out_urb);\n            if(err>=0){s_sent++;if(len>=3)out_count((data[1]|data[2]<<8)&0xfff,1);}", "            int64_t started = esp_timer_get_time();\n            err=usbh_submit_urb(&out_urb);\n            __atomic_add_fetch(&diag_tx_us, (uint32_t)(esp_timer_get_time()-started), __ATOMIC_RELAXED);\n            if(err>=0){\n                __atomic_add_fetch(&diag_tx_pkts, 1, __ATOMIC_RELAXED);\n                __atomic_add_fetch(&diag_tx_bytes, (uint32_t)(len-1), __ATOMIC_RELAXED);\n                s_sent++;if(len>=3)out_count((data[1]|data[2]<<8)&0xfff,1);\n            } else __atomic_add_fetch(&diag_tx_fail, 1, __ATOMIC_RELAXED);")
        replace_once(cherry, "            if(event)evt_feed(buf,urb->actual_length);\n            else acl_feed(buf,urb->actual_length);", "            if(event){\n                __atomic_add_fetch(&diag_rx_evt_bytes, (uint32_t)urb->actual_length, __ATOMIC_RELAXED);\n                evt_feed(buf,urb->actual_length);\n            } else {\n                __atomic_add_fetch(&diag_rx_acl_bytes, (uint32_t)urb->actual_length, __ATOMIC_RELAXED);\n                acl_feed(buf,urb->actual_length);\n            }")
        replace_once(cherry, "    arrival_t pending={0};bool have=false,notified=false;\n    for(;;){", "    arrival_t pending={0};bool have=false,notified=false;\n    int64_t diag_at=esp_timer_get_time();\n    for(;;){\n        int64_t now=esp_timer_get_time();\n        if(now-diag_at>=3000000){\n            uint32_t dt=(uint32_t)((now-diag_at)/1000);\n            diag_at=now;\n            uint32_t tx=__atomic_exchange_n(&diag_tx_pkts,0,__ATOMIC_RELAXED);\n            uint32_t bytes=__atomic_exchange_n(&diag_tx_bytes,0,__ATOMIC_RELAXED);\n            uint32_t busy=__atomic_exchange_n(&diag_tx_us,0,__ATOMIC_RELAXED);\n            uint32_t fail=__atomic_exchange_n(&diag_tx_fail,0,__ATOMIC_RELAXED);\n            uint32_t evt=__atomic_exchange_n(&diag_rx_evt_bytes,0,__ATOMIC_RELAXED);\n            uint32_t rx=__atomic_exchange_n(&diag_rx_acl_bytes,0,__ATOMIC_RELAXED);\n            if(s_streaming) ESP_LOGI(TAG,\n                \"BT10 HCI dt_ms=%lu acl_tx=%lu acl_tx_B=%lu tx_wait_us=%lu tx_fail=%lu evt_rx_B=%lu acl_rx_B=%lu dma_free=%u dma_largest=%u\",\n                (unsigned long)dt,(unsigned long)tx,(unsigned long)bytes,(unsigned long)busy,(unsigned long)fail,\n                (unsigned long)evt,(unsigned long)rx,\n                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA),\n                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA));\n        }")
        # BT11: adapt Portall's native controller policy and consumer-owned
        # A2DP high-water regulation. Keep legacy feature compatibility,
        # pairing, HID callbacks, and existing Portall HCI ledger.
        replace_once(board, "CONFIG_BT_BLE_50_FEATURES_SUPPORTED=n", "CONFIG_BT_BLE_50_FEATURES_SUPPORTED=y")
        replace_once(cherry, "static uint8_t s_le_share;", "static uint8_t s_le_share;\nstatic bool s_bt11_legacy;")
        replace_once(cherry, "    s_opening=true;s_streaming=true;s_why=\"\";", "    FILE *compat = fopen(\"/sd/config/ortho_bt_legacy_hci.txt\", \"r\");\n    s_bt11_legacy = compat != NULL;\n    if (compat) fclose(compat);\n    ESP_LOGI(TAG,\"BT11 HCI policy: %s\",s_bt11_legacy ? \"legacy role/ACL credits\" : \"native Portall-style role/ACL credits\");\n    s_opening=true;s_streaming=true;s_why=\"\";")
        replace_once(cherry, "else if(probe_ok(0x2002,NULL,0,1000,7)&&!s_pev[9])s_le_share=LE_SHARE;", "else if(probe_ok(0x2002,NULL,0,1000,7)){\n            ESP_LOGI(TAG,\"BT11 controller LE buffers: count=%u len=%u\",(unsigned)s_pev[9],(unsigned)(s_pev[7]|(s_pev[8]<<8)));\n            if(s_bt11_legacy&&!s_pev[9])s_le_share=LE_SHARE;\n        }")
        replace_once(cherry, "    if (type == H4_CMD && len >= 11 && data[1] == 0x09 && data[2] == 0x04 && data[10] != 0x00)", "    if (s_bt11_legacy && type == H4_CMD && len >= 11 && data[1] == 0x09 && data[2] == 0x04 && data[10] != 0x00)")
        replace_once(speaker, "#define FILL_MS    60", "#define FILL_MS    100")
        replace_once(speaker, "static uint32_t s_dropped, s_short;", "static uint32_t s_dropped, s_short, s_catchup;")
        replace_once(speaker, "            if (head - tail < s_lim) {", "            if (head - tail < s_cap) {")
        replace_once(speaker, "    int i = 0;\n    for (; i < frames && tail != head; i++, tail++) {\n        const int16_t *f = s_ring + (tail % s_cap) * 2;\n        out[i * 2] = f[0];\n        out[i * 2 + 1] = f[1];\n    }", "    /* Portall policy: only the consumer advances the tail. Preserve the\n     * allocated headroom for scheduling jitter, catch up in whole frames,\n     * and copy contiguous blocks rather than one frame at a time. */\n    if (!s_ring || !s_cap) {\n        memset(buf, 0, (size_t)len);\n        return len;\n    }\n    uint32_t used = head - tail;\n    if (used > s_lim) {\n        uint32_t skip = used - s_lim;\n        tail += skip;\n        s_catchup += skip;\n        used -= skip;\n    }\n    uint32_t take = used < (uint32_t)frames ? used : (uint32_t)frames;\n    uint32_t pos = tail % s_cap;\n    uint32_t first = take < s_cap - pos ? take : s_cap - pos;\n    memcpy(out, s_ring + pos * 2, first * 4);\n    if (take > first) memcpy(out + first * 2, s_ring, (take - first) * 4);\n    tail += take;\n    int i = (int)take;")
        replace_once(speaker, "    s_dropped = s_short = 0;", "    s_dropped = s_short = s_catchup = 0;")
        replace_once(speaker, "    ESP_LOGI(TAG, \"audio back on the board (%lu frames dropped, %lu short reads)\",\n             (unsigned long)s_dropped, (unsigned long)s_short);", "    ESP_LOGI(TAG, \"audio back on the board (%lu frames dropped, %lu short reads, %lu catchup frames)\",\n             (unsigned long)s_dropped, (unsigned long)s_short, (unsigned long)s_catchup);")
    # Preserve network and graphics, except for necessary IDF API migration.
    net = ROOT / "components/lx_net/lx_net.c"
    replace_once(net, "    s_started = true;\n", """    esp_err_t hp_ps = esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_LOGI(TAG, "Ortho HP Wi-Fi power save disable: %s", esp_err_to_name(hp_ps));
    s_started = true;
""")
    main_c = ROOT / "launcher/main/main.c"
    replace_once(main_c, "void app_main(void)\n", "/* Transport counters exported by the pinned ESP-Hosted driver.\n * The strong reference also makes the link fail if that driver was not selected.\n * A separate low-priority sampler reports even after the transport becomes idle. */\nextern void portall_ortho_rx_snapshot(uint32_t out[8]);\nextern void portall_ortho_rx_reads(uint32_t out[2]);\n\nstatic void ortho_diag_task(void *arg)\n{\n    (void)arg;\n    uint32_t previous[8] = {0};\n    portall_ortho_rx_snapshot(previous);\n    uint32_t previous_reads[2] = {0};\n    portall_ortho_rx_reads(previous_reads);\n    int64_t previous_us = esp_timer_get_time();\n    const uint32_t dma_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT;\n    ESP_LOGI(\"ortho_diag\", \"engine=%lu sram_profile=%lu affinity=%d slots=%d clock_khz=%d\",\n             (unsigned long)previous[0], (unsigned long)previous[7],\n             CONFIG_PORTALL_P4_SDIO_AFFINITY, CONFIG_ESP_HOSTED_HOST_SDIO_RX_STAGING_SLOTS,\n             CONFIG_ESP_HOSTED_HOST_SDIO_CLK_KHZ);\n    for (;;) {\n        vTaskDelay(pdMS_TO_TICKS(2000));\n        uint32_t v[8] = {0};\n        portall_ortho_rx_snapshot(v);\n        uint32_t reads[2] = {0};\n        portall_ortho_rx_reads(reads);\n        int64_t now = esp_timer_get_time();\n        int64_t elapsed = now - previous_us;\n        uint32_t wire = v[4] - previous[4];\n        uint32_t direct = v[1] - previous[1];\n        uint32_t direct_bytes = v[3] - previous[3];\n        uint32_t fallback = v[2] - previous[2];\n        if (wire || direct || fallback || v[5] != previous[5] || v[6] != previous[6]) {\n            ESP_LOGI(\"ortho_diag\", \"engine=%lu dt_ms=%lu direct_pkts=%lu direct_B=%lu fallback=%lu wire_B=%lu reads=%lu chained=%lu SDIO_rx=%.2f Mbit/s ready_mask=0x%02lx sram_mask=0x%02lx dma_free=%u dma_largest=%u total_direct=%lu total_fallback=%lu\",\n                     (unsigned long)v[0], (unsigned long)(elapsed / 1000),\n                     (unsigned long)direct, (unsigned long)direct_bytes,\n                     (unsigned long)fallback, (unsigned long)wire,\n                     (unsigned long)(reads[0] - previous_reads[0]),\n                     (unsigned long)(reads[1] - previous_reads[1]),\n                     elapsed > 0 ? (double)wire * 8.0 / (double)elapsed : 0.0,\n                     (unsigned long)v[5], (unsigned long)v[6],\n                     (unsigned)heap_caps_get_free_size(dma_caps),\n                     (unsigned)heap_caps_get_largest_free_block(dma_caps),\n                     (unsigned long)v[1], (unsigned long)v[2]);\n        }\n        memcpy(previous, v, sizeof(previous));\n        memcpy(previous_reads, reads, sizeof(previous_reads));\n        previous_us = now;\n    }\n}\n\nvoid app_main(void)\n")
    replace_once(main_c, "    ESP_LOGI(TAG, \"ready\");", "    ESP_LOGI(TAG, \"ready\");\n    if (xTaskCreate(ortho_diag_task, \"ortho_diag\", 4096, NULL, 3, NULL) != pdPASS)\n        ESP_LOGE(TAG, \"Ortho diagnostic sampler could not start\");")

    from ortho_waveshare_tx02 import apply as tx02
    from ortho_waveshare_tx03 import apply as tx03
    from ortho_waveshare_tx04 import apply as tx04
    tx02(ROOT, HOSTED)
    tx03(ROOT, HOSTED)
    tx04(ROOT, HOSTED)
    # Isolate test firmware from official P4/C6 updates (including USB/SD).
    version = ROOT / "components/lx_common/include/lx_common.h"
    replace_once(version, '#define LX_LAUNCHER_VERSION  "0.42.0"',
        '#define LX_LAUNCHER_VERSION  "0.42.0-ortho-game60-bt11-idf611"')
    upd = ROOT / "components/lx_update/lx_update.c"
    replace_once(upd, "bool lx_update_available(char *version, size_t len)\n{",
        "bool lx_update_available(char *version, size_t len)\n{\n    return false;")
    replace_once(upd, "esp_err_t lx_update_install(void (*progress)(int percent))\n{",
        'esp_err_t lx_update_install(void (*progress)(int percent))\n{\n    ESP_LOGW(TAG, "Ortho test: firmware install disabled");\n    return ESP_ERR_NOT_SUPPORTED;')
    online = ROOT / "components/lx_update/lx_update_net.c"
    for fn in ("lx_update_online_check", "lx_update_online_download", "lx_update_online_download_c6"):
        replace_once(online, f"void {fn}(void)\n{{",
            f'void {fn}(void)\n{{\n    s_c6_version[0] = 0;\n    fail("Ortho test: firmware updates disabled; use USB flash.");\n    return;')
    c6 = ROOT / "components/lx_net/lx_c6.c"
    replace_once(c6, "void lx_c6_update(const char *path)\n{",
        'void lx_c6_update(const char *path)\n{\n    snprintf(s_error, sizeof(s_error), "Ortho test: C6 firmware update disabled");\n    s_percent = -1;\n    return;')
    home = ROOT / "launcher/main/home.c"
    replace_once(home, "static void upd_bg_tick(void)\n{",
        "static void upd_bg_tick(void)\n{\n    return;")
    replace_once(home, "static void on_upd_check(lv_event_t *ev)\n{",
        'static void on_upd_check(lv_event_t *ev)\n{\n    upd_message("Ortho experimental firmware", "Firmware updates locked. Use the matching USB build; App Store remains available.");\n    return;')
    replace_once(main_c, "    lx_devlink_early_init();",
        '    lx_devlink_early_init();\n    ESP_LOGI(TAG, "Launcher 0.42.0 Ortho V6 HP04; reset_reason=%d IDF=%s", (int)esp_reset_reason(), esp_get_idf_version());')
    print("Prepared official 0.42.0 + Ortho V6 HP04 for", args.board)

if __name__ == "__main__":
    main()
