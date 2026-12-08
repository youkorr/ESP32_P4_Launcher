#!/usr/bin/env python3
"""Fail CI if Kconfig silently discarded the intended settings."""
import sys
from pathlib import Path

profile, revision, config = sys.argv[1:]
enabled = not profile.startswith("reference")
v6 = profile.startswith("ortho-v6")
clock_khz = 40000 if profile.endswith("-40") else 20000
slots = 3 if v6 else 2
affinity = 2 if v6 else int(enabled)
lines = set(Path(config).read_text().splitlines())
expected = [
    "CONFIG_ESPTOOLPY_FLASHSIZE_32MB=y",
    "CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y" if revision == "pre-v3" else "CONFIG_ESP32P4_REV_MIN_300=y",
    "CONFIG_IDF_TARGET=\"esp32p4\"",
    "CONFIG_ESP_HOSTED_HOST_TRANSPORT_BUS_SDIO=y",
    "CONFIG_ESP_HOSTED_HOST_SDIO_SLOT=1",
    "CONFIG_ESP_HOSTED_HOST_SDIO_BUS_WIDTH=4",
    f"CONFIG_ESP_HOSTED_HOST_SDIO_CLK_KHZ={clock_khz}",
    "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK=18",
    "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD=19",
    "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D0=14",
    "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D1=15",
    "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D2=16",
    "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D3=17",
    "CONFIG_ESP_HOSTED_HOST_RESET_GPIO=54",
    "CONFIG_ESP_HOSTED_HOST_SDIO_RX_STREAMING_MODE=y",
    f"CONFIG_ESP_HOSTED_HOST_SDIO_RX_STAGING_SLOTS={slots}",
    "CONFIG_ESP_HOSTED_HOST_FEAT_BT_READY=y",
    "CONFIG_PORTALL_P4_RX_ENGINE=y" if enabled else "# CONFIG_PORTALL_P4_RX_ENGINE is not set",
    f"CONFIG_PORTALL_P4_SDIO_AFFINITY={affinity}",
    f"CONFIG_PORTALL_P4_RX_SRAM={int(enabled)}",
    "CONFIG_ORTHO_RX_DIAGNOSTICS=y",
    "CONFIG_ORTHO_TX_ACK_BATCH=y" if v6 else "# CONFIG_ORTHO_TX_ACK_BATCH is not set",
    f"CONFIG_ORTHO_SDIO_RX_CHAIN={4 if v6 else 0}",
]
if v6:
    expected.append("CONFIG_ORTHO_SDIO_RX_LAZY_CLEAR=y")
if not v6 and "CONFIG_ORTHO_SDIO_RX_LAZY_CLEAR=y" in lines:
    raise SystemExit("Unexpected lazy-clear in control profile")
missing = [x for x in expected if x not in lines]
if missing:
    raise SystemExit("Unexpected sdkconfig:\n" + "\n".join(missing))
print("Verified SDIO pins, reset GPIO and engine configuration:", profile)
