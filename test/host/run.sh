#!/bin/sh
# Host test of the button library: button.c and button_obj.cpp compiled
# unchanged against a simulation of the ESP-IDF / FreeRTOS pieces they use.
# Usage: ./run.sh [path to the library's button/ directory]
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
B=$(cd "${1:-$HERE/../../button}" && pwd)
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
cd "$HERE"
status=0
for target in default ESP8266; do
    DEF=""
    [ "$target" = ESP8266 ] && DEF="-DCONFIG_IDF_TARGET_ESP8266"
    CF="-O0 -g -Wall -Wno-unused-variable -DCONFIG_IO_GLITCH_FILTER_TIME_MS=50 $DEF -I$HERE/include -I$HERE -I$B/include"
    echo "================ build: $target ================"
    gcc $CF "$B/button.c" sim.c test_button.c -o "$OUT/test_button"
    gcc $CF -c "$B/button.c" -o "$OUT/button.o"
    gcc $CF -c sim.c -o "$OUT/sim.o"
    g++ -O0 -Wall $DEF -I"$HERE/include" -I"$HERE" -I"$B/include" "$B/button_obj.cpp" test_cpp.cpp "$OUT/button.o" "$OUT/sim.o" -o "$OUT/test_cpp"
    "$OUT/test_button" 2>/dev/null || status=1
    echo
    "$OUT/test_cpp" 2>/dev/null || status=1
    echo
done
exit $status
