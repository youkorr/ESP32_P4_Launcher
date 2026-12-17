"""Host regression for the real HID attach path, mocking ESP logging and input slots."""
import pathlib, subprocess, tempfile
root = pathlib.Path(__file__).resolve().parents[1]
src = root / 'components/lx_input'
c = (src / 'lx_input_hidpad.c').read_text()
shield = (src / 'lx_shield.h').read_text()
code = r'''
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
typedef struct {
    int player, kind, layout, raw, pkind, ext, ext_gen;
    uint16_t vid, pid;
    bool has_layout;
    struct { bool pro; } wii;
} lx_hidpad_t;
static char logline[256];
#define ESP_LOGI(tag,...) snprintf(logline,sizeof logline,__VA_ARGS__)
#define hid_layout_parse(...) true
#define hid_state_init(...) ((void)0)
#define lx_pad_kind(...) 1
#define PAPP_PAD_GAMEPAD 1
#define PAPP_PAD_WIIMOTE 2
#define lx_input_pad_attach_kind(...) 0
#define lx_input_pad_ext(...) (-1)
#define lx_input_pad_ext_gen(...) 0
'''
code += shield[shield.index('static inline bool lx_shield_id'):shield.index('static inline uint16_t')]
code += c[c.index('enum { K_HID'):c.index('struct lx_hidpad {')]
start = c.index('lx_hidpad_t *lx_input_hidpad_open(')
code += c[start:c.index('\n}',start)+2]
code += r'''
int main(void) {
    const unsigned ids[][2]={{0x955,0x7214},{0x54c,0},{0x57e,0x2009},{0x57e,0x306},{1,2},{1,2}};
    const char *labels[]={"NVIDIA SHIELD P2920","Sony","Switch Pro","Wii","unknown format","HID descriptor"};
    uint8_t mock=1;
    for(int i=0;i<6000;i++){
        int n=i%6;
        lx_hidpad_t *h=lx_input_hidpad_open("pad",ids[n][0],ids[n][1],n==5?&mock:NULL,1);
        assert(h && strstr(logline,labels[n]));
        free(h);
    }
    puts("6000 mock attachments passed");
}
'''
with tempfile.TemporaryDirectory() as d:
    exe = d + '/check'
    subprocess.run(['gcc','-x','c','-std=c11','-O1','-no-pie','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-o',exe,'-'],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
