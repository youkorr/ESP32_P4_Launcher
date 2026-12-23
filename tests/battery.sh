#!/bin/bash
# Whether a battery is fitted, from the readings (boards/m5stack_tab5/board/board_battery.h)
set -eu
cd "$(dirname "$0")/.."
out=$(mktemp)
${CC:-cc} -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -Iboards/m5stack_tab5/board tests/battery.c -o "$out"
"$out"
