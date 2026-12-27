#!/bin/sh
# Native tests of the notification items on the heap (src/features/notify/NotifyMode.cpp):
# one block while a notification is shown or queued, none when idle, a result of its
# own when the allocation fails.
#  1. test_notify_heap.cpp: the real NotifyMode.cpp and NotifyAnims.cpp on the host,
#     built with AddressSanitizer, so a read of the items after they were given back
#     stops the test. Needs ArduinoJson (from the firmware build's libdeps, as for the
#     other tests), because Mode.h includes Settings.h.
#  2. test_wiring.cpp: what the first cannot reach (the 503 in the web handler, the
#     one allocation after validation, the release where a run ends), a check on the
#     sources.
# Both run even if the first fails; the exit status is non-zero if either did.
set -u
cd "$(dirname "$0")/../.."
JSON_INCLUDE=${THEME_JSON_INCLUDE:-.pio/libdeps/smalltv_esp32_8mb/ArduinoJson/src}
# A machine that built only some environments has ArduinoJson under another name.
if [ ! -d "$JSON_INCLUDE" ]; then
  for d in .pio/libdeps/*/ArduinoJson/src; do [ -d "$d" ] && JSON_INCLUDE=$d && break; done
fi
rc=0
# Own temp files, as tests/ticker/run.sh has: a fixed path in /tmp breaks when
# another user or a second run holds it.
heapbin=$(mktemp /tmp/smalltv-notify-heap.XXXXXX)
wiringbin=$(mktemp /tmp/smalltv-notify-wiring.XXXXXX)
trap 'rm -f "$heapbin" "$wiringbin"' EXIT
c++ -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -g -fsanitize=address,undefined \
  -fno-sanitize-recover=all -fno-omit-frame-pointer \
  -DSMALLTV_ESP8266 -DSMALLTV_FAMILY_ESP8266 -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 \
  -include tests/notify/shim/host_notify.h \
  -Itests/notify/shim -Itests/fuzz/shim -Isrc -Isrc/features/notify -I"$JSON_INCLUDE" \
  tests/notify/test_notify_heap.cpp src/features/notify/NotifyMode.cpp src/features/notify/NotifyAnims.cpp src/features/notify/NotifyPack.cpp \
  -lm -o "$heapbin" || rc=1
"$heapbin" || rc=1
c++ -std=c++11 -Wall -Wextra -Werror -g tests/notify/test_wiring.cpp -o "$wiringbin" || rc=1
"$wiringbin" || rc=1
echo "notify suite done: exit=$rc"
exit $rc
