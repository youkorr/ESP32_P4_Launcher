#!/usr/bin/env python3
"""Prepare a disposable Tab5 build with the same pinned driver in both variants."""
import argparse
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
HOSTED = ROOT / "espressif__esp_hosted"
REV = "696e5b9f62ef0acc851f42d7d782afbccc50943b"

def replace_once(path, old, new):
    text = path.read_text()
    if text.count(old) != 1:
        raise RuntimeError(f"Unexpected source in {path}: {old}")
    path.write_text(text.replace(old, new, 1))

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("profile", choices=["reference", "ortho"])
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
    # Tab5 has an active-high reset inverter, unlike the default CP EN wiring.
    # This checkout is used solely for Tab5; identical correction in both profiles.
    replace_once(HOSTED / "port/os/idf/src/eh_host_port_power.c",
        """    /* CP reset is its EN pin: LOW asserts reset, HIGH runs it. */
    gpio_set_level(pin, EH_GPIO_HIGH);
    vTaskDelay(pdMS_TO_TICKS(EH_HOST_PORT_RESET_BASELINE_MS));
    gpio_set_level(pin, EH_GPIO_LOW);
    vTaskDelay(pdMS_TO_TICKS(EH_HOST_PORT_RESET_PULSE_MS));
    gpio_set_level(pin, EH_GPIO_HIGH);""",
        """    /* Tab5: HIGH asserts reset, LOW runs it. */
    gpio_set_level(pin, EH_GPIO_LOW);
    vTaskDelay(pdMS_TO_TICKS(EH_HOST_PORT_RESET_BASELINE_MS));
    gpio_set_level(pin, EH_GPIO_HIGH);
    vTaskDelay(pdMS_TO_TICKS(EH_HOST_PORT_RESET_PULSE_MS));
    gpio_set_level(pin, EH_GPIO_LOW);""")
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
        "# Tab5 reset polarity patched identically in both profiles")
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
    enabled = profile == "ortho"
    with board.open("a") as out:
        out.write("\n# Experimental Hosted 3.1 / Tab5 comparison\n")
        out.write("CONFIG_ESP_HOSTED_SDIO_SLOT_1=y\n")
        out.write("CONFIG_ESP_HOSTED_HOST_SDIO_BUS_WIDTH_4=y\n")
        out.write("CONFIG_ESP_HOSTED_HOST_SDIO_CLK_KHZ=40000\n")
        out.write("CONFIG_ESP_HOSTED_HOST_SDIO_RX_STREAMING_MODE=y\n")
        out.write("CONFIG_ESP_HOSTED_HOST_SDIO_RX_STAGING_SLOTS=2\n")
        out.write("CONFIG_PORTALL_P4_RX_ENGINE=y\n" if enabled else "# CONFIG_PORTALL_P4_RX_ENGINE is not set\n")
        out.write(f"CONFIG_PORTALL_P4_SDIO_AFFINITY={int(enabled)}\n")
        out.write(f"CONFIG_PORTALL_P4_RX_SRAM={int(enabled)}\n")
        out.write("# CONFIG_ORTHO_RX_DIAGNOSTICS is not set\n")
    print(f"Prepared {profile}: Hosted revision {actual}, Tab5 reset active high")

if __name__ == "__main__":
    main()
