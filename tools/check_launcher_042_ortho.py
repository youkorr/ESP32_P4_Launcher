#!/usr/bin/env python3
import sys
from pathlib import Path
board, path = sys.argv[1:]
lines = set(Path(path).read_text().splitlines())
tab = board == "m5stack_tab5"
pins = (12,13,11,10,9,8,15) if tab else (18,19,14,15,16,17,54)
expected = [
    'CONFIG_IDF_TARGET="esp32p4"',
    'CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y',
    'CONFIG_ESP_HOSTED_HOST_TRANSPORT_BUS_SDIO=y',
    'CONFIG_ESP_HOSTED_HOST_SDIO_SLOT=1',
    'CONFIG_ESP_HOSTED_HOST_SDIO_BUS_WIDTH=4',
    'CONFIG_ESP_HOSTED_HOST_SDIO_CLK_KHZ=40000',
    'CONFIG_ESP_HOSTED_HOST_SDIO_RX_STREAMING_MODE=y',
    'CONFIG_ESP_HOSTED_HOST_SDIO_RX_STAGING_SLOTS=3',
    'CONFIG_ESP_HOSTED_HOST_FEAT_BT_READY=y',
    'CONFIG_PORTALL_P4_RX_ENGINE=y',
    'CONFIG_PORTALL_P4_SDIO_AFFINITY=2',
    'CONFIG_PORTALL_P4_RX_SRAM=1',
    'CONFIG_ORTHO_RX_DIAGNOSTICS=y',
    'CONFIG_ORTHO_TX_ACK_BATCH=y',
    'CONFIG_ORTHO_SDIO_RX_CHAIN=4',
    'CONFIG_ORTHO_SDIO_RX_LAZY_CLEAR=y',
    'CONFIG_COMPILER_OPTIMIZATION_SIZE=y',
    'CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y' if tab else 'CONFIG_ESPTOOLPY_FLASHSIZE_32MB=y',
]
for k,v in zip(("CLK","CMD","D0","D1","D2","D3"),pins):
    expected.append(f"CONFIG_ESP_HOSTED_HOST_SDIO_PIN_{k}={v}")
expected.append(f"CONFIG_ESP_HOSTED_HOST_RESET_GPIO={pins[-1]}")
missing = [x for x in expected if x not in lines]
if missing:
    raise SystemExit("Unexpected core configuration:\n" + "\n".join(missing))
for line in Path(__file__).with_name("ortho_launcher_042.defaults").read_text().splitlines():
    if line.startswith("CONFIG_"):
        key = line.split("=", 1)[0]
    elif line.startswith("# CONFIG_") and line.endswith(" is not set"):
        key = line.split()[1]
    else:
        continue
    actual = next((x for x in lines if x.startswith(key+"=") or x=="# "+key+" is not set"), "<not exposed>")
    print(f"Requested: {line}; effective: {actual}" + (" [DIFFERENT]" if actual != line else ""))
if "CONFIG_ESP_HOSTED_DFLT_TASK_FROM_SPIRAM=y" in lines:
    raise SystemExit("Unexpected external transport stacks")
print("Verified Ortho V6 engine and hardware settings", board)
