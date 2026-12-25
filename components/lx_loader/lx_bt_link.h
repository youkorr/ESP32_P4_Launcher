/* The ESP32 dongle's serial line, numbered and checked (dongle protocol 2): lx_bt_link.c */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    void (*packet)(uint8_t *p, int len);        /* a whole H4 packet, in order, each one once */
    bool (*resend)(uint8_t from);               /* asks the dongle for its packets again; false: not now */
    void (*boot)(int reason);                   /* the dongle has (re)started: esp_reset_reason() */
} lx_bt_link_cb_t;

typedef struct { uint32_t gaps, damaged; } lx_bt_link_count_t;     /* losses made good; frames that failed the check */

void lx_bt_link_start(uint8_t epoch, const lx_bt_link_cb_t *cb, int64_t now);  /* before the dongle is told that epoch (1..255) */
void lx_bt_link_feed(const uint8_t *p, int n, int64_t now);
const char *lx_bt_link_trouble(int64_t now);    /* why the line is to be given up, or NULL */
void lx_bt_link_count(lx_bt_link_count_t *o);
