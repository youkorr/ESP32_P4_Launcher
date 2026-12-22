/* NVIDIA P2920 (Thunderstrike). Shared USB and Bluetooth HID input.
 * Field positions follow SDL HIDAPI Shield V104. Report ID included.
 * Do not interpret companion/audio/host-command reports as neutral states. */
#pragma once
#include "lx_input_priv.h"
#include "papp_abi.h"

static inline bool lx_shield_id(uint16_t vid, uint16_t pid)
{
    return vid == 0x0955 && pid == 0x7214;
}

static inline uint16_t lx_shield_word(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static inline bool lx_shield_decode(const uint8_t *p, size_t n, lx_pad_state_t *s)
{
    if (!p || !s || n < 23 || p[0] != 0x01) return false;
    const uint32_t buttons[8] = {
        PAPP_BTN_A, PAPP_BTN_B, PAPP_BTN_X, PAPP_BTN_Y,
        PAPP_BTN_L1, PAPP_BTN_R1, PAPP_BTN_L3, PAPP_BTN_R3
    };
    uint32_t b = lx_pad_hat(p[2]);
    for (unsigned i = 0; i < 8; ++i)
        if (p[3] & (1u << i)) b |= buttons[i];
    if (p[4] & 1) b |= PAPP_BTN_START;
    if (p[17] & 2) b |= PAPP_BTN_SELECT;
    /* Keep the extra button accessible without unexpectedly closing a PAPP. */
    if (p[17] & 1) b |= PAPP_BTN_MISC;
    if (p[17] & 4) b |= PAPP_BTN_HOME;
    s->lx = (int)lx_shield_word(p+9) - 32768;
    s->ly = (int)lx_shield_word(p+11) - 32768;
    s->rx = (int)lx_shield_word(p+13) - 32768;
    s->ry = (int)lx_shield_word(p+15) - 32768;
    s->lt = lx_shield_word(p+19);
    s->rt = lx_shield_word(p+21);
    if (s->lt >= 32768) b |= PAPP_BTN_L2;
    if (s->rt >= 32768) b |= PAPP_BTN_R2;
    s->b = b;
    return true;
}
