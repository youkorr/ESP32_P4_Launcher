// SPDX-License-Identifier: MIT
// Adapter to the original Portall ledger. No callback under its lock.
#include "ortho_hci_ledger.h"
#include "hci_ledger.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_attr.h"
#include <cstring>
using esphome::portall_bt::HciLedger;
static HciLedger ledger;
static SemaphoreHandle_t lock;
static StaticSemaphore_t lock_mem;
struct Event { uint16_t len; uint8_t data[258]; };
static EXT_RAM_BSS_ATTR Event loss[32];
static unsigned count;
static void collect(const uint8_t *p,uint16_t n,void *arg){
    (void)arg;
    if(count<32 && n<=sizeof(loss[0].data)){
        loss[count].len=n;
        memcpy(loss[count++].data,p,n);
    }
}
extern "C" void ortho_ledger_reset(void){
    if(!lock)lock=xSemaphoreCreateMutexStatic(&lock_mem);
    if(!lock)return;
    xSemaphoreTake(lock,portMAX_DELAY);
    ledger=HciLedger{};
    xSemaphoreGive(lock);
}
extern "C" void ortho_ledger_sent(const uint8_t *p,uint16_t n,uint32_t ms){
    if(!lock)return;
    xSemaphoreTake(lock,portMAX_DELAY);
    ledger.note_sent(p,n,ms);
    xSemaphoreGive(lock);
}
extern "C" void ortho_ledger_received(const uint8_t *p,uint16_t n){
    if(!lock)return;
    xSemaphoreTake(lock,portMAX_DELAY);
    ledger.note_received(p,n);
    xSemaphoreGive(lock);
}
// Only the USB client task calls lost(); bounded static outbox, no allocation
// on the failure path. The sender is gated before this call.
extern "C" unsigned ortho_ledger_lost(ortho_hci_emit_t emit){
    if(!lock||!emit)return 0;
    xSemaphoreTake(lock,portMAX_DELAY);
    count=0;
    ledger.lost(collect,nullptr);
    xSemaphoreGive(lock);
    unsigned n=count;
    for(unsigned i=0;i<n;i++)emit(loss[i].data,loss[i].len);
    return n;
}
