/* Test build only: what each step of the C6 RX profile costs in internal RAM. Every 10 s one line:
 * internal RAM free now, the least it has ever been since boot, the largest block, internal DMA RAM
 * (what SDIO and the RX staging slots take), and PSRAM. */
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifndef LX_MEM_STEP
#define LX_MEM_STEP "?"
#endif

static void probe(void *arg)
{
    (void)arg;
    for (;;) {
        ESP_LOGI("mem", "step %s: internal free %u KiB (lowest %u, largest block %u), internal DMA free %u KiB, "
                 "PSRAM free %u KiB", LX_MEM_STEP,
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                 (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}

void mem_probe_start(void)
{
    xTaskCreatePinnedToCore(probe, "mem_probe", 3072, NULL, 1, NULL, 0);
}
