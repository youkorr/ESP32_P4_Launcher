/*
 * NVIDIA SHIELD controller of 2017 (P2920, 0955:7214), the same report over USB and Bluetooth.
 *
 * Its descriptor has nine buttons on the Button page, numbered the Android way (X is 4, L1 is 7, START 12), and
 * Home and Back on the Consumer page (AC Home 0x223, AC Back 0x224), which lx_hid_parse does not read for pads:
 * without this it has no HOME, so no menu over an app, and a mixed-up button order.
 *
 * Positions as in SDL's HIDAPI driver (state packet of firmware 1.04), report id included.
 */
#pragma once
#include "lx_input_priv.h"
#include "papp_abi.h"

static inline bool lx_shield_id(uint16_t vid, uint16_t pid)
{
    return vid == 0x0955 && pid == 0x7214;
}

static inline uint16_t lx_shield_word(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

/* [1][?][hat][A B X Y L1 R1 L3 R3][START]....[LX LY RX RY, 16 bits each][NVIDIA Back Home ...][?][LT RT, 16 bits] */
static inline bool lx_shield_decode(const uint8_t *p, size_t n, lx_pad_state_t *s)
{
    static const uint32_t buttons[8] = {
        PAPP_BTN_A, PAPP_BTN_B, PAPP_BTN_X, PAPP_BTN_Y, PAPP_BTN_L1, PAPP_BTN_R1, PAPP_BTN_L3, PAPP_BTN_R3,
    };
    if (n < 23 || p[0] != 0x01) return false;
    uint32_t b = lx_pad_hat(p[2]);
    for (int i = 0; i < 8; i++) if (p[3] & (1u << i)) b |= buttons[i];
    if (p[4] & 0x01) b |= PAPP_BTN_START;
    if (p[17] & 0x01) b |= PAPP_BTN_MISC;       /* the NVIDIA button */
    if (p[17] & 0x02) b |= PAPP_BTN_SELECT;
    if (p[17] & 0x04) b |= PAPP_BTN_HOME;
    s->lx = (int16_t)(lx_shield_word(p + 9) - 32768);
    s->ly = (int16_t)(lx_shield_word(p + 11) - 32768);
    s->rx = (int16_t)(lx_shield_word(p + 13) - 32768);
    s->ry = (int16_t)(lx_shield_word(p + 15) - 32768);
    s->lt = lx_shield_word(p + 19);
    s->rt = lx_shield_word(p + 21);
    if (s->lt >= 32768) b |= PAPP_BTN_L2;
    if (s->rt >= 32768) b |= PAPP_BTN_R2;
    s->b = b;
    return true;
}
