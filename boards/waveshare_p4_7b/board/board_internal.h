/* Shared state between the board's driver files. Not part of the BSP contract. */
#pragma once

#include "bsp.h"
#include "driver/i2c_master.h"

i2c_master_bus_handle_t board_i2c_bus(void);
void board_set_cap(uint32_t cap);

/* YUV 4:2:2 panel test (test build) */
enum { PANEL_SWITCH_FULL, PANEL_SWITCH_PANEL, PANEL_SWITCH_DRAIN };
esp_err_t board_panel_switch(bool yuv, int how, int *left);     /* left: 64-bit words still in the bridge */
void board_panel_order(int order);                              /* lcd_yuv422_pack_order_t */
int board_panel_rate(int ms);
bool board_yuv_test_begin(void);                                /* is there a test at this start */
void board_yuv_test(void);
