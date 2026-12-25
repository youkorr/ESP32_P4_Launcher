"""The ATOM Lite's dongle program, from a checkout of github.com/giltal/ESP32_BT_Dongle: python apply.py CHECKOUT
numbered.patch: packets to the host numbered and checked, sent again on request (protocol 2)
atom.c: low transmit power, the button, the light"""
import pathlib, shutil, subprocess, sys

here = pathlib.Path(__file__).resolve().parent
top = pathlib.Path(sys.argv[1])
main = top / 'main'


def sub(name, *pairs):
    text = (main / name).read_text()
    for old, new in pairs:
        assert text.count(old) == 1, (name, old)
        text = text.replace(old, new)
    (main / name).write_text(text)


subprocess.run(['git', '-C', str(top), 'apply', str(here / 'numbered.patch')], check=True)
sub('../CMakeLists.txt', ('set(PROJECT_VER "1.0.0")', 'set(PROJECT_VER "1.1.0")'))
for f in ('atom.c', 'atom.h'):
    shutil.copy(here / f, main / f)
sub('CMakeLists.txt', ('"h4_bridge.c"', '"h4_bridge.c" "atom.c"'),
    ('esp_driver_uart', 'esp_driver_uart esp_driver_gpio esp_driver_rmt'))
sub('dongle_main.c', ('#include "h4_bridge.h"\n', '#include "h4_bridge.h"\n#include "atom.h"\n'),
    ('    esp_bt_controller_config_t cfg', '    atom_start();\n\n    esp_bt_controller_config_t cfg'),
    ('    h4_bridge_start();', '    atom_power();\n    h4_bridge_start();'))
