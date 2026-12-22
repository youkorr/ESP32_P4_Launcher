/* Shared state between the board's driver files. Not part of the BSP contract. */
#pragma once

#include "bsp.h"
#include "driver/i2c_master.h"

i2c_master_bus_handle_t board_i2c_bus(void);
void board_set_cap(uint32_t cap);

/* YUV 4:2:2 panel test (test build) */
esp_err_t board_panel_switch(bool yuv, int order);      /* order: lcd_yuv422_pack_order_t. Leaves the backlight off */
int board_yuv_test_stage(void);                         /* this start's part: 1 (the panel starts in YUV), 2, or 0 for none */
void board_yuv_test(int stage);
