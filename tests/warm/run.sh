#!/bin/sh
# Native tests for the warm night tint: the gamma tables and what reaches the
# panel (src/WarmGamma.h), where the sources switch it (main.cpp, Gfx.cpp), and
# its setting. The settings test builds Settings.cpp against the stand-in core
# headers of the fuzz target and needs ArduinoJson (as tests/sun/run.sh does).
set -eu
cd "$(dirname "$0")/../.."
c++ -std=c++11 -Wall -Wextra -Werror -g -Isrc tests/warm/test_warm.cpp -o /tmp/smalltv-warm-tests
/tmp/smalltv-warm-tests
c++ -std=c++11 -Wall -Wextra -Werror -g tests/warm/test_wiring.cpp -o /tmp/smalltv-warm-wiring
/tmp/smalltv-warm-wiring
JSON_INCLUDE=${THEME_JSON_INCLUDE:-.pio/libdeps/smalltv_esp32_8mb/ArduinoJson/src}
c++ -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g \
  -DSMALLTV_ESP8266 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 \
  -Itests/fuzz/shim -Isrc -Isrc/features/theme -I"$JSON_INCLUDE" \
  tests/warm/test_settings.cpp src/Settings.cpp -lm -o /tmp/smalltv-warm-settings-tests
/tmp/smalltv-warm-settings-tests
echo "warm suite done"
