#!/bin/sh
# Host tests for the calendar screen's iCalendar reader
# (src/features/calendar/IcsParser.cpp), with ASan/UBSan:
#   - test_ics.cpp: chunking, folding, text, zones, recurrence, overrides, garbage
#   - test_cal_settings.cpp: the settings slice (secret address) and the
#     webhook contract (CalClient.cpp), with ArduinoJson
#   - test_cal_fetch.cpp: the download against a scripted server (cut feeds,
#     a download dropped when the screen is left)
#   - test_rtl.cpp: Hebrew titles (letters kept, right-to-left order, glyphs)
#   - diff_rrule.py: random recurring events against a python-dateutil
#     reference (skipped when python3 or dateutil is missing)
set -eu
cd "$(dirname "$0")/../.."
OUT=${TMPDIR:-/tmp}/smalltv-calendar-tests
c++ -std=c++11 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
  -Itests/calendar/shim -Isrc -Isrc/features/calendar \
  tests/calendar/test_ics.cpp src/features/calendar/IcsParser.cpp src/Utf8Font.cpp -o "$OUT"
TZ=Europe/Paris "$OUT"
c++ -std=c++11 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
  -Itests/calendar/shim -Isrc -Isrc/features/calendar \
  tests/calendar/test_rtl.cpp src/features/calendar/CalRtl.cpp src/features/calendar/IcsParser.cpp src/Utf8Font.cpp -o "$OUT-rtl"
"$OUT-rtl"
JSON_INCLUDE=${THEME_JSON_INCLUDE:-.pio/libdeps/smalltv_lean/ArduinoJson/src}
c++ -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g -O0 -fsanitize=address,undefined -fno-sanitize-recover=all \
  -DSMALLTV_ESP8266 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 \
  -Itests/calendar/shim -Itests/fuzz/shim -Isrc -Isrc/features/calendar -Isrc/features/theme -I"$JSON_INCLUDE" \
  tests/calendar/test_cal_settings.cpp src/Settings.cpp src/features/calendar/CalClient.cpp \
  src/features/calendar/IcsParser.cpp src/features/calendar/CalText.cpp src/Utf8Font.cpp -lm -o "$OUT-settings"
"$OUT-settings"
# The webhook without the ArduinoJson filter, as the ESP32 boards build it.
c++ -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g -O0 -fsanitize=address,undefined -fno-sanitize-recover=all \
  -DSMALLTV_ESP8266 -DCAL_WEBHOOK_FILTER=0 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 \
  -Itests/calendar/shim -Itests/fuzz/shim -Isrc -Isrc/features/calendar -Isrc/features/theme -I"$JSON_INCLUDE" \
  tests/calendar/test_cal_settings.cpp src/Settings.cpp src/features/calendar/CalClient.cpp \
  src/features/calendar/IcsParser.cpp src/features/calendar/CalText.cpp src/Utf8Font.cpp -lm -o "$OUT-settings-nofilter"
"$OUT-settings-nofilter"
# The download (CalClient.cpp's device side) against a scripted server:
# ARDUINO for CalClient.cpp only, with the stand-ins of tests/calendar/device.
DEV_FLAGS="-std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g -O0 -fsanitize=address,undefined -fno-sanitize-recover=all \
  -DSMALLTV_ESP8266 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 \
  -Itests/calendar/shim -Itests/fuzz/shim -Isrc -Isrc/features/calendar -Isrc/features/theme -I$JSON_INCLUDE"
c++ -Itests/calendar/device $DEV_FLAGS -DARDUINO -DARDUINOJSON_ENABLE_ARDUINO_STREAM=0 -DARDUINOJSON_ENABLE_ARDUINO_PRINT=0 \
  -DARDUINOJSON_ENABLE_PROGMEM=0 \
  -c src/features/calendar/CalClient.cpp -o "$OUT-fetch-client.o"
c++ $DEV_FLAGS -Itests/calendar tests/calendar/test_cal_fetch.cpp src/Settings.cpp "$OUT-fetch-client.o" \
  src/features/calendar/IcsParser.cpp src/Utf8Font.cpp -lm -o "$OUT-fetch"
"$OUT-fetch"
if python3 -c 'import dateutil' 2>/dev/null; then
  python3 tests/calendar/diff_rrule.py "$OUT" --cases "${CAL_DIFF_CASES:-400}"
else
  echo "diff_rrule: skipped (python3-dateutil not installed)"
fi

# The ESP8266 starts SNTP only for what needs the clock (Clock.cpp,
# clockReapply): the calendar must be one of them, or it waits for the clock
# forever when night mode and the sun are off (found on a device).
if grep -q "calendarInUse" src/Clock.cpp &&
   grep -E "!themeOnScreen && !calendarInUse" src/Clock.cpp >/dev/null; then
  echo "clock wiring: the calendar starts SNTP"
else
  echo "FAIL clock wiring: clockReapply does not start SNTP for the calendar"; exit 1
fi
