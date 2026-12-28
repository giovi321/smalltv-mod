#!/bin/sh
# Native tests for the carousel (src/Carousel.h): which page is shown and when
# it moves on, over stand-in modes and a clock the test sets. Built as
# tests/mode/run.sh is (stand-in core headers of the fuzz target; needs
# ArduinoJson).
set -eu
cd "$(dirname "$0")/../.."
JSON_INCLUDE=${THEME_JSON_INCLUDE:-.pio/libdeps/smalltv_esp32_8mb/ArduinoJson/src}
c++ -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g \
  -DSMALLTV_ESP8266 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 \
  -Itests/fuzz/shim -Isrc -Isrc/features/theme -I"$JSON_INCLUDE" \
  tests/carousel/test_carousel.cpp src/Settings.cpp -lm -o /tmp/smalltv-carousel-tests
/tmp/smalltv-carousel-tests
echo "carousel tests: all passed"
