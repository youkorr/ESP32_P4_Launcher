"""Test only: the C6 RX profile in steps, each step adding to the one before.
python tools/sram_steps.py N  appends steps 1..N to boards/waveshare_p4_7b/sdkconfig.board
python tools/sram_steps.py N --check <sdkconfig>  says whether every line of steps 1..N took"""
import sys
STEPS = [
    ("0-stock", []),
    ("1-tcp-window", ["CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y", "CONFIG_LWIP_WND_SCALE=y", "CONFIG_LWIP_TCP_RCV_SCALE=3", "CONFIG_LWIP_TCP_WND_DEFAULT=512000",
                      "CONFIG_LWIP_TCP_SND_BUF_DEFAULT=65534", "CONFIG_LWIP_TCP_SACK_OUT=y",
                      "CONFIG_LWIP_TCPIP_RECVMBOX_SIZE=512", "CONFIG_LWIP_TCP_RECVMBOX_SIZE=512"]),
    ("2-c6-buffers", ["CONFIG_WIFI_RMT_STATIC_RX_BUFFER_NUM=16", "CONFIG_WIFI_RMT_DYNAMIC_RX_BUFFER_NUM=64",
                      "CONFIG_WIFI_RMT_STATIC_TX_BUFFER_NUM=32", "CONFIG_WIFI_RMT_AMPDU_TX_ENABLED=y",
                      "CONFIG_WIFI_RMT_TX_BA_WIN=32", "CONFIG_WIFI_RMT_AMPDU_RX_ENABLED=y",
                      "CONFIG_WIFI_RMT_RX_BA_WIN=64"]),
    ("3-streaming", ["CONFIG_ESP_HOSTED_HOST_SDIO_RX_STREAMING_MODE=y", "CONFIG_ESP_HOSTED_HOST_SDIO_RX_STAGING_SLOTS=3"]),
    ("4-rx-engine", ["CONFIG_PORTALL_P4_RX_ENGINE=y"]),
    ("5-rx-sram", ["CONFIG_PORTALL_P4_RX_SRAM=1"]),
    ("6-affinity", ["CONFIG_PORTALL_P4_SDIO_AFFINITY=2"]),
    ("7-rx-chain", ["CONFIG_ORTHO_SDIO_RX_CHAIN=4", "CONFIG_ORTHO_SDIO_RX_LAZY_CLEAR=y"]),
    ("8-ack-batch", ["CONFIG_ORTHO_TX_ACK_BATCH=y"]),
]
# The two builds asked for in the end: Gil's step 1 of PR 141 as he merged it, and the whole profile
NAMED = {"gil-step1": 2, "full-profile": 8}
arg = sys.argv[1]
n = NAMED[arg] if arg in NAMED else int(arg)
if arg == "gil-step1":   # Gil left this out: it does nothing while TX buffers are dynamic
    STEPS[2] = (STEPS[2][0], [l for l in STEPS[2][1] if "STATIC_TX_BUFFER_NUM" not in l])
lines = [l for _, ls in STEPS[1:n + 1] for l in ls]
if "--check" in sys.argv:
    have = set(open(sys.argv[sys.argv.index("--check") + 1]).read().split("\n"))
    bad = [l for l in lines if l not in have]
    for l in lines:
        print(("ok      " if l in have else "MISSING ") + l)
    sys.exit(1 if bad else 0)
if "--name" in sys.argv:
    print(arg if arg in NAMED else STEPS[n][0]); sys.exit(0)
with open("boards/waveshare_p4_7b/sdkconfig.board", "a") as f:
    f.write("\n# test: C6 RX profile up to step %s\n" % STEPS[n][0] + "".join(l + "\n" for l in lines))
