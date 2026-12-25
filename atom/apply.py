"""Adds atom.c to a checkout of github.com/giltal/ESP32_BT_Dongle: python apply.py CHECKOUT"""
import pathlib, shutil, sys

here, main = pathlib.Path(__file__).parent, pathlib.Path(sys.argv[1]) / 'main'


def sub(name, *pairs):
    text = (main / name).read_text()
    for old, new in pairs:
        assert text.count(old) == 1, (name, old)
        text = text.replace(old, new)
    (main / name).write_text(text)


for f in ('atom.c', 'atom.h'):
    shutil.copy(here / f, main / f)
sub('CMakeLists.txt', ('"h4_bridge.c"', '"h4_bridge.c" "atom.c"'),
    ('esp_driver_uart', 'esp_driver_uart esp_driver_gpio esp_driver_rmt'))
sub('dongle_main.c', ('#include "h4_bridge.h"\n', '#include "h4_bridge.h"\n#include "atom.h"\n'),
    ('    esp_bt_controller_config_t cfg', '    atom_start();\n\n    esp_bt_controller_config_t cfg'),
    ('    h4_bridge_start();', '    atom_power();\n    h4_bridge_start();'))
