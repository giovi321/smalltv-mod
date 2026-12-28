#!/bin/sh
# The theme data fetch on the ESP8266: builds the real ThemeDataClient.cpp
# against the model of the ESP8266 core in tests/theme/netshim and runs
# tests/theme/test_data_client.cpp. 32-bit with double alignment, as the device.
# C++17: the test builds its cases with default member values.
# ArduinoJson comes from THEME_JSON_INCLUDE (set by run.sh), else from the
# first libdeps directory. Exit 1 = a check failed.
set -eu
cd "$(dirname "$0")/../.."
JSON_INCLUDE=${THEME_JSON_INCLUDE:-$(ls -d .pio/libdeps/*/ArduinoJson/src 2>/dev/null | head -n 1)}
if [ -z "$JSON_INCLUDE" ]; then
  # An empty -I would make the compiler take the next file name as its include directory.
  echo "run_data_client.sh: ArduinoJson was not found. Set THEME_JSON_INCLUDE to its src directory," >&2
  echo "  or run 'pio pkg install' first, which puts it in .pio/libdeps/<env>/ArduinoJson/src." >&2
  exit 2
fi
bin=$(mktemp /tmp/smalltv-data-client.XXXXXX)
trap 'rm -f "$bin"' EXIT
c++ -m32 -malign-double -std=c++17 -Wall -Wextra -Werror -Wno-unused-parameter -g \
  -DSMALLTV_ESP8266 -DSMALLTV_FAMILY_ESP8266 -DWITH_RAIN=0 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=0 \
  -Itests/theme/netshim -Isrc -Isrc/features/theme -I"$JSON_INCLUDE" \
  tests/theme/test_data_client.cpp src/features/theme/ThemeDataClient.cpp src/features/theme/ThemeEngine.cpp \
  -o "$bin"
"$bin"
