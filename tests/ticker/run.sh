#!/bin/sh
# The ticker's price block on the heap (issue #204) and the cash.ch fetch.
# test_heap.cpp and test_cash.cpp compile the firmware's own StockClient.cpp
# (and TickerMode.cpp) against stand-in core
# headers (tests/ticker/shim, tests/fuzz/shim), 32-bit so sizeof(StockData) is
# the device's. Needs a 32-bit C++ toolchain (Linux multilib) and the pinned
# ArduinoJson of a PlatformIO build (JSON_INCLUDE selects another copy).
# The checks on the sources and the page are a node script, run beside this
# one: node tests/ticker/test_wiring.js
set -eu
cd "$(dirname "$0")/../.."
JSON_INCLUDE=${JSON_INCLUDE:-.pio/libdeps/smalltv_esp32_8mb/ArduinoJson/src}
[ -d "$JSON_INCLUDE" ] || JSON_INCLUDE=.pio/libdeps/smalltv/ArduinoJson/src
bin=$(mktemp /tmp/smalltv-ticker-tests.XXXXXX)
trap 'rm -f "$bin"' EXIT
for test in test_heap test_cash; do
c++ -m32 -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g \
  -DSMALLTV_ESP8266 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 \
  -DARDUINOJSON_ENABLE_ARDUINO_STREAM=1 -DARDUINOJSON_ENABLE_ARDUINO_PRINT=0 \
  -Itests/ticker/shim -Itests/fuzz/shim -Isrc -Isrc/features/ticker -I"$JSON_INCLUDE" \
  "tests/ticker/$test.cpp" src/Settings.cpp -lm -o "$bin"
"$bin"
done
echo "ticker tests: all passed"
