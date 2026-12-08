#!/usr/bin/env python3
"""Fail CI if Kconfig silently discarded the intended settings."""
import sys
from pathlib import Path

profile, config = sys.argv[1:]
enabled = profile == "ortho"
lines = set(Path(config).read_text().splitlines())
expected = [
    "CONFIG_IDF_TARGET=\"esp32p4\"",
    "CONFIG_ESP_HOSTED_HOST_TRANSPORT_BUS_SDIO=y",
    "CONFIG_ESP_HOSTED_HOST_SDIO_SLOT=1",
    "CONFIG_ESP_HOSTED_HOST_SDIO_BUS_WIDTH=4",
    "CONFIG_ESP_HOSTED_HOST_SDIO_CLK_KHZ=40000",
    "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK=12",
    "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD=13",
    "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D0=11",
    "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D1=10",
    "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D2=9",
    "CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D3=8",
    "CONFIG_ESP_HOSTED_HOST_RESET_GPIO=15",
    "CONFIG_ESP_HOSTED_HOST_SDIO_RX_STREAMING_MODE=y",
    "CONFIG_ESP_HOSTED_HOST_SDIO_RX_STAGING_SLOTS=2",
    "CONFIG_ESP_HOSTED_HOST_FEAT_BT_READY=y",
    "CONFIG_PORTALL_P4_RX_ENGINE=y" if enabled else "# CONFIG_PORTALL_P4_RX_ENGINE is not set",
    f"CONFIG_PORTALL_P4_SDIO_AFFINITY={int(enabled)}",
    f"CONFIG_PORTALL_P4_RX_SRAM={int(enabled)}",
    "CONFIG_ORTHO_RX_DIAGNOSTICS=y",
]
missing = [x for x in expected if x not in lines]
if missing:
    raise SystemExit("Unexpected sdkconfig:\n" + "\n".join(missing))
print("Verified SDIO pins, reset GPIO and engine configuration:", profile)
