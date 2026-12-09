// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef void (*ortho_hci_emit_t)(const uint8_t *,uint16_t);
void ortho_ledger_reset(void);
void ortho_ledger_sent(const uint8_t *,uint16_t,uint32_t);
void ortho_ledger_received(const uint8_t *,uint16_t);
unsigned ortho_ledger_lost(ortho_hci_emit_t);
#ifdef __cplusplus
}
#endif
