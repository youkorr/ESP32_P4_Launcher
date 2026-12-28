/* The NVIDIA SHIELD controller's report (lx_shield.h), key by key.
 *
 * I="-Itests/host/msc_stubs -Icomponents/papp_abi/include -Icomponents/lx_input -Icomponents/lx_input/include"
 * gcc -std=gnu17 -Wall -Wextra -Werror $I components/lx_input/lx_pad_decode.c components/lx_input/lx_hid_parse.c \
 *     tests/host/shield_pad_test.c -o /tmp/shield && /tmp/shield
 */
#include "lx_shield.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    static const struct { int at; uint8_t v; uint32_t b; } keys[] = {
        { 3, 0x01, PAPP_BTN_A },      { 3, 0x02, PAPP_BTN_B },     { 3, 0x04, PAPP_BTN_X },     { 3, 0x08, PAPP_BTN_Y },
        { 3, 0x10, PAPP_BTN_L1 },     { 3, 0x20, PAPP_BTN_R1 },    { 3, 0x40, PAPP_BTN_L3 },    { 3, 0x80, PAPP_BTN_R3 },
        { 4, 0x01, PAPP_BTN_START },  { 17, 0x01, PAPP_BTN_MISC }, { 17, 0x02, PAPP_BTN_SELECT }, { 17, 0x04, PAPP_BTN_HOME },
        { 17, 0x38, 0 },              /* volume up, down, play / pause */
        { 2, 0, PAPP_BTN_UP },        { 2, 2, PAPP_BTN_RIGHT },    { 2, 4, PAPP_BTN_DOWN },     { 2, 6, PAPP_BTN_LEFT },
        { 2, 3, PAPP_BTN_DOWN | PAPP_BTN_RIGHT },
        { 20, 0x80, PAPP_BTN_L2 },    { 22, 0x80, PAPP_BTN_R2 },   { 20, 0x7F, 0 },
    };
    const uint8_t rest[23] = { 1, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0x80, 0, 0x80, 0, 0x80, 0, 0x80 };
    uint8_t p[23];
    lx_pad_state_t s;

    assert(lx_shield_id(0x0955, 0x7214) && !lx_shield_id(0x0955, 0x7210) && !lx_shield_id(0x054C, 0x7214));
    assert(lx_shield_decode(rest, 23, &s) && !s.b && !s.lx && !s.ly && !s.rx && !s.ry && !s.lt && !s.rt);
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        memcpy(p, rest, 23);
        p[keys[i].at] = keys[i].v;
        assert(lx_shield_decode(p, 23, &s) && s.b == keys[i].b);
    }
    memcpy(p, rest, 23);                        /* sticks: 0 = left / up, 65535 = right / down */
    p[10] = 0; p[11] = p[12] = 0xFF; p[14] = 0x7F; p[15] = 1;
    assert(lx_shield_decode(p, 23, &s) && s.lx == -32768 && s.ly == 32767 && s.rx == -256 && s.ry == 1);
    for (size_t n = 0; n < 23; n++) assert(!lx_shield_decode(rest, n, &s));
    for (int id = 0; id < 256; id++) { p[0] = (uint8_t)id; assert(lx_shield_decode(p, 23, &s) == (id == 1)); }
    puts("shield_pad_test: ok");
    return 0;
}
