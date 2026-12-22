/* Shared state between the board's driver files. Not part of the BSP contract. */
#pragma once

#include "bsp.h"
#include "driver/i2c_master.h"

i2c_master_bus_handle_t board_i2c_bus(void);
void board_set_cap(uint32_t cap);

/* YUV 4:2:2 panel test (test build) */
enum { PANEL_SWITCH_PATTERN, PANEL_SWITCH_RESTART, PANEL_SWITCH_RESET };
typedef struct { uint16_t fps10, missed, fifo; } board_panel_health_t;
esp_err_t board_panel_switch(bool yuv, int order, int how);    /* order: lcd_yuv422_pack_order_t. Backlight left off */
void board_panel_order(int order);
void board_panel_measure(board_panel_health_t *m);
bool board_yuv_test_begin(bool *yuv, int *mhz);         /* is there a test at this start, and how the panel starts */
void board_yuv_test(void);
