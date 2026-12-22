/* Shared state between the board's driver files. Not part of the BSP contract. */
#pragma once

#include "bsp.h"
#include "driver/i2c_master.h"

i2c_master_bus_handle_t board_i2c_bus(void);
void board_set_cap(uint32_t cap);

/* YUV 4:2:2 panel test (test build). order: lcd_yuv422_pack_order_t. Both leave the backlight off. */
esp_err_t board_panel_renew(bool yuv, int order);       /* delete the DPI panel and make a new one: new frame buffers */
esp_err_t board_panel_switch(bool yuv, int order);      /* same panel and frame buffers, formats changed in the blanking */
void board_yuv_test(void);
