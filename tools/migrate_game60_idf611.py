#!/usr/bin/env python3
"""Port the BT6 launcher to the IDF 6.1 API, keeping the BT6 network settings."""
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
def replace_once(path, old, new):
    source = path.read_text()
    if source.count(old) != 1:
        raise RuntimeError(f"Unexpected source in {path}: {old}")
    path.write_text(source.replace(old, new, 1))

def apply():
    # USB host moved into managed components. Keep the IDF client library
    # for linkage of dormant Launcher services; never install it on Waveshare.
    (ROOT / "components/usb").rename(ROOT / "legacy_usb_idf55")
    input_manifest = ROOT / "components/lx_input/idf_component.yml"
    replace_once(input_manifest, '  espressif/usb_host_hid: "1.2.1"',
        '  espressif/usb_host_hid: "1.2.1"\n  espressif/usb: "1.6.1"')
    for component in ("lx_input", "lx_loader", "lx_usbd"):
        cmake = ROOT / f"components/{component}/CMakeLists.txt"
        replace_once(cmake, " usb ", " espressif__usb ")
    input_cmake = ROOT / "components/lx_input/CMakeLists.txt"
    source = input_cmake.read_text()
    marker = "# USB host BNA workaround"
    if source.count(marker) != 1:
        raise RuntimeError("Unexpected USB wrapper CMake configuration")
    input_cmake.write_text(source[:source.index(marker)])
    # CherryUSB owns HS exclusively. Do not compile the private IDF5 HAL
    # workarounds, or even offer a second host startup on this experiment.
    (ROOT / "components/lx_input/lx_input_usb.c").write_text(
        '#include "esp_err.h"\n'
        'esp_err_t lx_input_usb_start(void) { return ESP_ERR_NOT_SUPPORTED; }\n')
    service = ROOT / "components/lx_loader/lx_svc_usbh.c"
    source = service.read_text()
    start = source.index("static int usbh_claim_endpoint(")
    end = source.index("static int usbh_release(", start)
    service.write_text(source[:start] + source[end:])
    replace_once(service, "PAPP_IF_USBH, PAPP_IF_USBH_VER, sizeof(papp_if_usbh_t)",
        "PAPP_IF_USBH, 1, offsetof(papp_if_usbh_t, claim_endpoint)")
    replace_once(service, ".claim_endpoint = usbh_claim_endpoint,", ".claim_endpoint = NULL,")
    replace_once(service, '#include "usb/usb_host.h"', '#include <stddef.h>\n#include "usb/usb_host.h"')
    # The Waveshare CherryUSB experiment already explicitly disables IDF
    # USB storage in app_main. Do not build its dormant MSC stack: 1.3.1
    # requires diskio_bdl.h, which is not exposed by this IDF 6.1.1 build.
    # Preserve the Launcher ABI and report unsupported, not a fake mount.
    # The SD card and Bluetooth HID/audio paths are unaffected.
    disk = ROOT / "components/lx_usbdisk"
    replace_once(disk / "idf_component.yml",
        '  espressif/usb_host_msc: "1.3.1"\n', "")
    replace_once(disk / "CMakeLists.txt",
        "    PRIV_REQUIRES usb fatfs vfs esp_timer", "    PRIV_REQUIRES esp_common")
    (disk / "lx_usbdisk.c").write_text(r'''#include "lx_usbdisk.h"
#include <string.h>

esp_err_t lx_usbdisk_start(void) { return ESP_ERR_NOT_SUPPORTED; }
void lx_usbdisk_info(lx_usbdisk_info_t *out)
{
    if (out) memset(out, 0, sizeof(*out));
}
uint32_t lx_usbdisk_generation(void) { return 0; }
esp_err_t lx_usbdisk_eject(void) { return ESP_ERR_NOT_SUPPORTED; }
bool lx_usbdisk_is_path(const char *path)
{
    size_t n = strlen(LX_USBDISK_PATH);
    return path && !strncmp(path, LX_USBDISK_PATH, n) &&
           (path[n] == 0 || path[n] == '/');
}
''')
    print("IDF 6.1: inactive USB MSC excluded; CherryUSB remains sole HS host")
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

    print("IDF 6.1 migration: managed USB, PSA, IP101; CherryUSB remains sole HS owner")
